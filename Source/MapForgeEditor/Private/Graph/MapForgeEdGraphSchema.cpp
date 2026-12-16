#include "Graph/MapForgeEdGraphSchema.h"

#include "AssetRegistry/AssetData.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "Editor/MapForgeGraphEditor.h"
#include "Framework/Commands/GenericCommands.h"
#include "GraphEditorActions.h"
#include "Graph/MapForgeEdGraph.h"
#include "Graph/MapForgeEdGraphNode.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "Nodes/MapForgeNodes_Cache.h"
#include "Nodes/MapForgeNodes_Subgraph.h"
#include "Nodes/MapForgeNodes_Values.h"
#include "ScopedTransaction.h"
#include "ToolMenu.h"
#include "ToolMenuSection.h"
#include "UObject/UObjectIterator.h"
#include "Variables/MapForgeVariableEditing.h"

#define LOCTEXT_NAMESPACE "MapForgeEdGraphSchema"

const FName UMapForgeEdGraphSchema::PC_MapForgeData(TEXT("MapForgeData"));
const FName UMapForgeEdGraphSchema::PC_MapForgeValue(TEXT("MapForgeValue"));

namespace UE::MapForge::Editor::Private
{
	FText DataTypeText(EMapForgeDataType Type)
	{
		return StaticEnum<EMapForgeDataType>()->GetDisplayNameTextByValue(int64(Type));
	}

	/** Palette node classes, sorted by category then name (stable menu order). */
	TArray<UClass*> GetPaletteClasses()
	{
		TArray<UClass*> Classes;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (UMapForgeNode::IsPaletteClass(*It))
			{
				Classes.Add(*It);
			}
		}
		Classes.Sort([](const UClass& A, const UClass& B)
		{
			const UMapForgeNode* CDOA = CastChecked<UMapForgeNode>(A.GetDefaultObject());
			const UMapForgeNode* CDOB = CastChecked<UMapForgeNode>(B.GetDefaultObject());
			const int32 Category = CDOA->GetNodeCategory().CompareTo(CDOB->GetNodeCategory());
			return Category != 0 ? Category < 0 : CDOA->GetNodeDisplayName().CompareTo(CDOB->GetNodeDisplayName()) < 0;
		});
		return Classes;
	}

	/** True if a node of this class (as its CDO declares it) has a pin FromPin can link to. */
	bool HasCompatiblePin(const UMapForgeNode& CDO, const UEdGraphPin& FromPin)
	{
		FMapForgePinDeclarations Pins;
		CDO.DeclarePins(Pins);
		const EMapForgeDataType Type = UMapForgeEdGraphSchema::GetPinDataType(FromPin);
		const TArray<FMapForgePinDesc>& Candidates = FromPin.Direction == EGPD_Output ? Pins.Inputs : Pins.Outputs;
		if (Type != EMapForgeDataType::Value)
		{
			return Candidates.ContainsByPredicate([Type](const FMapForgePinDesc& P) { return P.Type == Type; });
		}
		const FMapForgeValueType ValueType = UMapForgeEdGraphSchema::GetPinValueType(FromPin.PinType);
		return Candidates.ContainsByPredicate([&](const FMapForgePinDesc& P)
		{
			return P.IsValue() && (FromPin.Direction == EGPD_Output ? P.ValueType.CanAssignFrom(ValueType) : ValueType.CanAssignFrom(P.ValueType));
		});
	}
}

// Actions

UEdGraphNode* FMapForgeSchemaAction_NewNode::PerformAction(UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2f& Location, bool bSelectNewNode)
{
	UMapForgeEdGraph* Graph = Cast<UMapForgeEdGraph>(ParentGraph);
	if (!Graph || !NodeClass)
	{
		return nullptr;
	}

	const FScopedTransaction Transaction(LOCTEXT("AddNode", "Add MapForge Node"));
	UMapForgeEdGraphNode* Node = Graph->CreateMapForgeNode(NodeClass.Get(), Location, bSelectNewNode);
	if (!Node)
	{
		return nullptr;
	}

	if (UMapForgeNode_Subgraph* Subgraph = Cast<UMapForgeNode_Subgraph>(Node->RuntimeNode))
	{
		if (SubgraphAsset)
		{
			Subgraph->Graph = SubgraphAsset;
			Node->Pins.Reset();
			Node->AllocateDefaultPins();
		}
	}
	else if (UMapForgeNode_Reroute* Reroute = Cast<UMapForgeNode_Reroute>(Node->RuntimeNode))
	{
		// A reroute takes the type of the pin it was dragged from.
		Reroute->Type = FromPin ? UMapForgeEdGraphSchema::GetPinDataType(*FromPin) : EMapForgeDataType::None;
		Node->Pins.Reset();
		Node->AllocateDefaultPins();
	}
	else if (UMapForgeNode_SaveCached* Save = Cast<UMapForgeNode_SaveCached>(Node->RuntimeNode))
	{
		// Dragged from an output: cache that output, named after it.
		FString Base = TEXT("Cache");
		if (FromPin && FromPin->Direction == EGPD_Output)
		{
			Save->Type = UMapForgeEdGraphSchema::GetPinDataType(*FromPin);
			const UMapForgeEdGraphNode* Source = Cast<UMapForgeEdGraphNode>(FromPin->GetOwningNode());
			const FName SourceName = Source && Source->RuntimeNode ? Source->RuntimeNode->GetNodeName() : NAME_None;
			Base = SourceName.IsNone() ? FromPin->PinName.ToString() : FString::Printf(TEXT("%s_%s"), *SourceName.ToString(), *FromPin->PinName.ToString());
		}
		Save->CacheName = Graph->MakeUniqueCacheName(Base, Save);
		Node->Pins.Reset();
		Node->AllocateDefaultPins();
	}
	else if (UMapForgeNode_UseCached* Use = Cast<UMapForgeNode_UseCached>(Node->RuntimeNode))
	{
		Use->CacheName = CacheName;
		const UMapForgeNode_SaveCached* Source = Graph->FindSaveCached(CacheName);
		Use->Type = Source ? Source->Type : EMapForgeDataType::None;
		Node->Pins.Reset();
		Node->AllocateDefaultPins();
	}

	else if (UMapForgeNode_GetVariable* Get = Cast<UMapForgeNode_GetVariable>(Node->RuntimeNode))
	{
		Get->Variable = Variable;
		Node->Pins.Reset();
		Node->AllocateDefaultPins();
	}

	Node->AutowireNewNode(FromPin);
	return Node;
}

void FMapForgeSchemaAction_NewNode::AddReferencedObjects(FReferenceCollector& Collector)
{
	FEdGraphSchemaAction::AddReferencedObjects(Collector);
	Collector.AddReferencedObject(NodeClass);
	Collector.AddReferencedObject(SubgraphAsset);
}

UEdGraphNode* FMapForgeSchemaAction_NewComment::PerformAction(UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2f& Location, bool bSelectNewNode)
{
	UEdGraphNode_Comment* Template = NewObject<UEdGraphNode_Comment>();
	FVector2f SpawnLocation = Location;

	FSlateRect Bounds;
	const TSharedPtr<FMapForgeGraphEditor> Editor = FMapForgeGraphEditor::FindEditorForGraph(ParentGraph);
	if (Editor && Editor->GetBoundsForSelectedNodes(Bounds, 50.f))
	{
		Template->SetBounds(Bounds);
		SpawnLocation = FVector2f(Template->NodePosX, Template->NodePosY);
	}

	const FScopedTransaction Transaction(LOCTEXT("AddComment", "Add Comment"));
	return FEdGraphSchemaAction_NewNode::SpawnNodeFromTemplate<UEdGraphNode_Comment>(ParentGraph, Template, SpawnLocation, bSelectNewNode);
}

// Pin types

FEdGraphPinType UMapForgeEdGraphSchema::MakePinType(EMapForgeDataType Type, bool bMulti)
{
	FEdGraphPinType PinType;
	PinType.PinCategory = PC_MapForgeData;
	PinType.PinSubCategory = FName(*UE::MapForge::DataTypeToString(Type));
	// Multi inputs draw as array pins.
	PinType.ContainerType = bMulti ? EPinContainerType::Array : EPinContainerType::None;
	return PinType;
}

FEdGraphPinType UMapForgeEdGraphSchema::MakeValuePinType(const FMapForgeValueType& Type)
{
	FEdGraphPinType PinType;
	PinType.PinCategory = PC_MapForgeValue;
	PinType.PinSubCategory = FName(*StaticEnum<EPropertyBagPropertyType>()->GetNameStringByValue(int64(Type.Type)));
	PinType.PinSubCategoryObject = const_cast<UObject*>(Type.TypeObject);
	return PinType;
}

FMapForgeValueType UMapForgeEdGraphSchema::GetPinValueType(const FEdGraphPinType& PinType)
{
	if (PinType.PinCategory != PC_MapForgeValue)
	{
		return FMapForgeValueType();
	}
	const int64 Value = StaticEnum<EPropertyBagPropertyType>()->GetValueByNameString(PinType.PinSubCategory.ToString());
	return Value == INDEX_NONE ? FMapForgeValueType() : FMapForgeValueType(EPropertyBagPropertyType(Value), PinType.PinSubCategoryObject.Get());
}

EMapForgeDataType UMapForgeEdGraphSchema::GetPinDataType(const UEdGraphPin& Pin)
{
	if (IsValuePin(Pin))
	{
		return EMapForgeDataType::Value;
	}
	const int64 Value = StaticEnum<EMapForgeDataType>()->GetValueByName(Pin.PinType.PinSubCategory);
	return Value == INDEX_NONE ? EMapForgeDataType::None : EMapForgeDataType(Value);
}

bool UMapForgeEdGraphSchema::IsMultiPin(const UEdGraphPin& Pin)
{
	return Pin.PinType.ContainerType == EPinContainerType::Array;
}

FLinearColor UMapForgeEdGraphSchema::GetDataTypeColor(EMapForgeDataType Type)
{
	switch (Type)
	{
	case EMapForgeDataType::Domain: return FLinearColor(0.95f, 0.30f, 0.15f);
	case EMapForgeDataType::Points: return FLinearColor(1.00f, 0.85f, 0.20f);
	case EMapForgeDataType::Regions: return FLinearColor(0.25f, 0.80f, 0.30f);
	case EMapForgeDataType::Graph: return FLinearColor(0.85f, 0.85f, 0.85f);
	case EMapForgeDataType::Paths: return FLinearColor(1.00f, 0.55f, 0.10f);
	case EMapForgeDataType::HeightField: return FLinearColor(0.60f, 0.40f, 0.20f);
	case EMapForgeDataType::Mask: return FLinearColor(0.70f, 0.35f, 0.95f);
	case EMapForgeDataType::POIs: return FLinearColor(1.00f, 0.35f, 0.65f);
	case EMapForgeDataType::Portals: return FLinearColor(0.20f, 0.95f, 0.90f);
	case EMapForgeDataType::Anchors: return FLinearColor(0.95f, 0.20f, 0.20f);
	case EMapForgeDataType::RoomGraph: return FLinearColor(0.35f, 0.50f, 1.00f);
	case EMapForgeDataType::Layout: return FLinearColor::White;
	default: return FLinearColor(0.3f, 0.3f, 0.3f);
	}
}

FLinearColor UMapForgeEdGraphSchema::GetPinTypeColor(const FEdGraphPinType& PinType) const
{
	if (PinType.PinCategory == PC_MapForgeValue)
	{
		return UE::MapForge::Editor::GetValueTypeColor(GetPinValueType(PinType));
	}
	const int64 Value = StaticEnum<EMapForgeDataType>()->GetValueByName(PinType.PinSubCategory);
	return GetDataTypeColor(Value == INDEX_NONE ? EMapForgeDataType::None : EMapForgeDataType(Value));
}

// Menus

void UMapForgeEdGraphSchema::AddNodeActions(FGraphActionListBuilderBase& Builder, const UEdGraphPin* FromPin) const
{
	using namespace UE::MapForge::Editor::Private;

	for (UClass* NodeClass : GetPaletteClasses())
	{
		const UMapForgeNode* CDO = GetDefault<UMapForgeNode>(NodeClass);
		if (FromPin)
		{
			// Save Cached takes any output's type; Use Cached gets one entry per cache (AddUseCachedActions).
			const bool bIsSaveCached = NodeClass->IsChildOf<UMapForgeNode_SaveCached>();
			const bool bCompatible = bIsSaveCached ? FromPin->Direction == EGPD_Output && !IsValuePin(*FromPin)
				: !NodeClass->IsChildOf<UMapForgeNode_UseCached>() && HasCompatiblePin(*CDO, *FromPin);
			if (!bCompatible)
			{
				continue;
			}
		}
		TSharedPtr<FMapForgeSchemaAction_NewNode> Action = MakeShared<FMapForgeSchemaAction_NewNode>(
			CDO->GetNodeCategory(), CDO->GetNodeDisplayName(), CDO->GetNodeTooltip(), 0);
		Action->NodeClass = NodeClass;
		Builder.AddAction(Action);
	}
}

void UMapForgeEdGraphSchema::AddUseCachedActions(FGraphContextMenuBuilder& Builder, const UEdGraphPin* FromPin) const
{
	const UMapForgeEdGraph* Graph = Cast<UMapForgeEdGraph>(Builder.CurrentGraph);
	if (!Graph || (FromPin && FromPin->Direction != EGPD_Input))
	{
		return;
	}
	const EMapForgeDataType WantedType = FromPin ? GetPinDataType(*FromPin) : EMapForgeDataType::None;

	TArray<const UMapForgeNode_SaveCached*> Caches;
	for (const UMapForgeEdGraphNode* Node : Graph->GetMapForgeNodes())
	{
		const UMapForgeNode_SaveCached* Save = Cast<UMapForgeNode_SaveCached>(Node->RuntimeNode);
		if (Save && !Save->CacheName.IsNone() && (!FromPin || Save->Type == WantedType))
		{
			Caches.Add(Save);
		}
	}
	Caches.Sort([](const UMapForgeNode_SaveCached& A, const UMapForgeNode_SaveCached& B) { return A.CacheName.LexicalLess(B.CacheName); });

	for (const UMapForgeNode_SaveCached* Save : Caches)
	{
		TSharedPtr<FMapForgeSchemaAction_NewNode> Action = MakeShared<FMapForgeSchemaAction_NewNode>(
			LOCTEXT("CachedValuesCategory", "Cached Values"),
			FText::Format(LOCTEXT("UseCachedEntry", "Use Cached '{0}'"), FText::FromName(Save->CacheName)),
			FText::Format(LOCTEXT("UseCachedEntryTooltip", "Outputs the {0} saved by Save Cached '{1}'."),
				UE::MapForge::Editor::Private::DataTypeText(Save->Type), FText::FromName(Save->CacheName)), 2);
		Action->NodeClass = UMapForgeNode_UseCached::StaticClass();
		Action->CacheName = Save->CacheName;
		Builder.AddAction(Action);
	}
}

TSharedRef<FEdGraphSchemaAction> UMapForgeEdGraphSchema::MakeGetVariableAction(const UMapForgeGraph& Graph, const FGuid& Variable)
{
	const FPropertyBagPropertyDesc* Desc = Graph.FindVariable(Variable);
	const FText Name = Desc ? FText::FromName(Desc->Name) : FText::GetEmpty();
	const FString ToolTip = Graph.GetVariableMetaData(Variable, TEXT("ToolTip"));
	const TSharedRef<FMapForgeSchemaAction_NewNode> Action = MakeShared<FMapForgeSchemaAction_NewNode>(
		LOCTEXT("VariablesCategory", "Variables"), FText::Format(LOCTEXT("GetVariableEntry", "Get {0}"), Name),
		ToolTip.IsEmpty() ? FText::Format(LOCTEXT("GetVariableTooltip", "The value of the variable {0}."), Name) : FText::FromString(ToolTip), 2);
	Action->NodeClass = UMapForgeNode_GetVariable::StaticClass();
	Action->Variable = Variable;
	return Action;
}

void UMapForgeEdGraphSchema::AddVariableActions(FGraphContextMenuBuilder& Builder, const UEdGraphPin* FromPin) const
{
	const UMapForgeEdGraph* Graph = Cast<UMapForgeEdGraph>(Builder.CurrentGraph);
	const UMapForgeGraph* RuntimeGraph = Graph ? Graph->GetRuntimeGraph() : nullptr;
	if (!RuntimeGraph || (FromPin && (FromPin->Direction != EGPD_Input || !IsValuePin(*FromPin))))
	{
		return;
	}
	for (const FPropertyBagPropertyDesc& Variable : RuntimeGraph->GetVariables())
	{
		if (!FromPin || GetPinValueType(FromPin->PinType).CanAssignFrom(FMapForgeValueType::FromVariable(Variable)))
		{
			Builder.AddAction(MakeGetVariableAction(*RuntimeGraph, Variable.ID));
		}
	}
}

void UMapForgeEdGraphSchema::GetPaletteActions(FGraphActionMenuBuilder& ActionMenuBuilder) const
{
	AddNodeActions(ActionMenuBuilder, nullptr);
}

void UMapForgeEdGraphSchema::GetGraphContextActions(FGraphContextMenuBuilder& ContextMenuBuilder) const
{
	const UEdGraphPin* FromPin = ContextMenuBuilder.FromPin;
	AddNodeActions(ContextMenuBuilder, FromPin);
	AddUseCachedActions(ContextMenuBuilder, FromPin);
	AddVariableActions(ContextMenuBuilder, FromPin);

	if (FromPin)
	{
		if (IsValuePin(*FromPin))
		{
			return; // Only generated data goes through reroutes.
		}
		TSharedPtr<FMapForgeSchemaAction_NewNode> Reroute = MakeShared<FMapForgeSchemaAction_NewNode>(
			LOCTEXT("UtilityCategory", "Utility"), LOCTEXT("AddReroute", "Add Reroute Node"),
			LOCTEXT("AddRerouteTooltip", "Adds a reroute node to route this link."), 1);
		Reroute->NodeClass = UMapForgeNode_Reroute::StaticClass();
		ContextMenuBuilder.AddAction(Reroute);
	}
	else
	{
		const int32 NumSelected = GetNodeSelectionCount(ContextMenuBuilder.CurrentGraph);
		const FText Desc = NumSelected > 0 ? LOCTEXT("AddCommentSelection", "Add Comment to Selection") : LOCTEXT("AddComment", "Add Comment...");
		ContextMenuBuilder.AddAction(MakeShared<FMapForgeSchemaAction_NewComment>(FText::GetEmpty(), Desc,
			LOCTEXT("AddCommentTooltip", "Adds a comment box (around the selected nodes, if any)."), 1));
	}
}

void UMapForgeEdGraphSchema::GetContextMenuActions(UToolMenu* Menu, UGraphNodeContextMenuContext* Context) const
{
	if (Context && Context->Node && !Context->Pin)
	{
		FToolMenuSection& Section = Menu->AddSection(TEXT("MapForgeNodeActions"), LOCTEXT("NodeActions", "Node Actions"));
		Section.AddMenuEntry(FGenericCommands::Get().Delete);
		Section.AddMenuEntry(FGenericCommands::Get().Cut);
		Section.AddMenuEntry(FGenericCommands::Get().Copy);
		Section.AddMenuEntry(FGenericCommands::Get().Duplicate);
		Section.AddMenuEntry(FGenericCommands::Get().Rename);
		Section.AddMenuEntry(FGraphEditorCommands::Get().BreakNodeLinks);
	}
	Super::GetContextMenuActions(Menu, Context);
}

// Connections

bool UMapForgeEdGraphSchema::WouldCreateCycle(const UEdGraphPin* OutputPin, const UEdGraphPin* InputPin)
{
	// A cycle closes if the output's node is reachable downstream from the input's node.
	const UEdGraphNode* Target = OutputPin->GetOwningNode();
	TArray<const UEdGraphNode*> Stack = { InputPin->GetOwningNode() };
	TSet<const UEdGraphNode*> Visited;
	while (Stack.Num() > 0)
	{
		const UEdGraphNode* Node = Stack.Pop(EAllowShrinking::No);
		if (Node == Target)
		{
			return true;
		}
		bool bAlreadyVisited = false;
		Visited.Add(Node, &bAlreadyVisited);
		if (bAlreadyVisited)
		{
			continue;
		}
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin->Direction == EGPD_Output)
			{
				for (const UEdGraphPin* Linked : Pin->LinkedTo)
				{
					if (Linked)
					{
						Stack.Add(Linked->GetOwningNode());
					}
				}
			}
		}
	}
	return false;
}

const FPinConnectionResponse UMapForgeEdGraphSchema::CanCreateConnection(const UEdGraphPin* A, const UEdGraphPin* B) const
{
	using namespace UE::MapForge::Editor::Private;

	if (!A || !B)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("NoPin", "Invalid pin."));
	}
	if (A->GetOwningNode() == B->GetOwningNode())
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("SameNode", "Both pins are on the same node."));
	}
	if (A->Direction == B->Direction)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, A->Direction == EGPD_Input
			? LOCTEXT("TwoInputs", "Both pins are inputs. Connect an output to an input.")
			: LOCTEXT("TwoOutputs", "Both pins are outputs. Connect an output to an input."));
	}

	const UEdGraphPin* Output = A->Direction == EGPD_Output ? A : B;
	const UEdGraphPin* Input = A->Direction == EGPD_Input ? A : B;
	if (Output->bOrphanedPin || Input->bOrphanedPin)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("Orphaned", "This pin no longer exists on its node."));
	}

	const EMapForgeDataType OutType = GetPinDataType(*Output);
	const EMapForgeDataType InType = GetPinDataType(*Input);
	if (OutType != InType)
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, FText::Format(
			LOCTEXT("TypeMismatch", "Type mismatch: a {0} output cannot feed a {1} input."), DataTypeText(OutType), DataTypeText(InType)));
	}
	if (OutType == EMapForgeDataType::Value)
	{
		const FMapForgeValueType From = GetPinValueType(Output->PinType);
		const FMapForgeValueType To = GetPinValueType(Input->PinType);
		if (!To.CanAssignFrom(From))
		{
			return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, FText::Format(LOCTEXT("ValueTypeMismatch", "Type mismatch: a {0} value cannot set a {1}."),
				FText::FromString(From.ToString()), FText::FromString(To.ToString())));
		}
	}
	if (Output->LinkedTo.Contains(Input))
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("AlreadyLinked", "These pins are already linked."));
	}
	if (WouldCreateCycle(Output, Input))
	{
		return FPinConnectionResponse(CONNECT_RESPONSE_DISALLOW, LOCTEXT("Cycle", "This link would create a cycle."));
	}

	if (!IsMultiPin(*Input) && Input->LinkedTo.Num() > 0)
	{
		return FPinConnectionResponse(Input == A ? CONNECT_RESPONSE_BREAK_OTHERS_A : CONNECT_RESPONSE_BREAK_OTHERS_B,
			LOCTEXT("ReplaceLink", "Replace the existing link (this input takes one link)."));
	}
	return FPinConnectionResponse(CONNECT_RESPONSE_MAKE, IsMultiPin(*Input)
		? LOCTEXT("AddLinkMulti", "Add link (this input takes several, in link order).")
		: FText::GetEmpty());
}

bool UMapForgeEdGraphSchema::TryCreateConnection(UEdGraphPin* A, UEdGraphPin* B) const
{
	const FScopedTransaction Transaction(LOCTEXT("CreateLink", "Link Pins"));
	return Super::TryCreateConnection(A, B);
}

void UMapForgeEdGraphSchema::BreakNodeLinks(UEdGraphNode& TargetNode) const
{
	const FScopedTransaction Transaction(LOCTEXT("BreakNodeLinks", "Break Node Links"));
	Super::BreakNodeLinks(TargetNode);
}

void UMapForgeEdGraphSchema::BreakPinLinks(UEdGraphPin& TargetPin, bool bSendsNodeNotifcation) const
{
	const FScopedTransaction Transaction(LOCTEXT("BreakPinLinks", "Break Pin Links"));
	Super::BreakPinLinks(TargetPin, bSendsNodeNotifcation);
}

void UMapForgeEdGraphSchema::BreakSinglePinLink(UEdGraphPin* SourcePin, UEdGraphPin* TargetPin) const
{
	const FScopedTransaction Transaction(LOCTEXT("BreakSinglePinLink", "Break Pin Link"));
	Super::BreakSinglePinLink(SourcePin, TargetPin);
}

void UMapForgeEdGraphSchema::OnPinConnectionDoubleCicked(UEdGraphPin* PinA, UEdGraphPin* PinB, const FVector2f& GraphPosition) const
{
	UMapForgeEdGraph* Graph = PinA ? Cast<UMapForgeEdGraph>(PinA->GetOwningNode()->GetGraph()) : nullptr;
	if (!Graph || !PinB || IsValuePin(*PinA))
	{
		return;
	}
	UEdGraphPin* Output = PinA->Direction == EGPD_Output ? PinA : PinB;
	UEdGraphPin* Input = PinA->Direction == EGPD_Input ? PinA : PinB;

	const FScopedTransaction Transaction(LOCTEXT("InsertReroute", "Insert Reroute Node"));
	UMapForgeEdGraphNode* Reroute = Graph->CreateMapForgeNode(UMapForgeNode_Reroute::StaticClass(), GraphPosition - FVector2f(8.f, 8.f), /*bSelectNewNode*/ false);
	if (!Reroute)
	{
		return;
	}
	CastChecked<UMapForgeNode_Reroute>(Reroute->RuntimeNode)->Type = GetPinDataType(*Output);
	Reroute->Pins.Reset();
	Reroute->AllocateDefaultPins();

	Output->Modify();
	Input->Modify();
	Output->BreakLinkTo(Input);
	Output->MakeLinkTo(Reroute->FindPinChecked(UMapForgeNode_Reroute::InputPinName, EGPD_Input));
	Reroute->FindPinChecked(UMapForgeNode_Reroute::OutputPinName, EGPD_Output)->MakeLinkTo(Input);
	Graph->NotifyGraphChanged();
}

// Comments and assets

TSharedPtr<FEdGraphSchemaAction> UMapForgeEdGraphSchema::GetCreateCommentAction() const
{
	return MakeShared<FMapForgeSchemaAction_NewComment>();
}

int32 UMapForgeEdGraphSchema::GetNodeSelectionCount(const UEdGraph* Graph) const
{
	const TSharedPtr<FMapForgeGraphEditor> Editor = FMapForgeGraphEditor::FindEditorForGraph(Graph);
	return Editor ? Editor->GetNumberOfSelectedNodes() : 0;
}

void UMapForgeEdGraphSchema::DroppedAssetsOnGraph(const TArray<FAssetData>& Assets, const FVector2f& GraphPosition, UEdGraph* Graph) const
{
	UMapForgeEdGraph* MapForgeGraph = Cast<UMapForgeEdGraph>(Graph);
	if (!MapForgeGraph)
	{
		return;
	}
	FVector2f Location = GraphPosition;
	for (const FAssetData& Asset : Assets)
	{
		UMapForgeGraph* Subgraph = Cast<UMapForgeGraph>(Asset.GetAsset());
		if (!Subgraph || Subgraph == MapForgeGraph->GetRuntimeGraph())
		{
			continue;
		}
		FMapForgeSchemaAction_NewNode Action;
		Action.NodeClass = UMapForgeNode_Subgraph::StaticClass();
		Action.SubgraphAsset = Subgraph;
		Action.PerformAction(Graph, nullptr, Location, true);
		Location.Y += 150.f;
	}
}

void UMapForgeEdGraphSchema::GetAssetsGraphHoverMessage(const TArray<FAssetData>& Assets, const UEdGraph* HoverGraph, FString& OutTooltipText, bool& OutOkIcon) const
{
	OutOkIcon = Assets.ContainsByPredicate([](const FAssetData& Asset) { return Asset.IsInstanceOf<UMapForgeGraph>(); });
	OutTooltipText = OutOkIcon
		? LOCTEXT("DropSubgraph", "Add a Subgraph node running this graph").ToString()
		: LOCTEXT("DropNotGraph", "Only MapForge generation graphs can be dropped here").ToString();
}

#undef LOCTEXT_NAMESPACE
