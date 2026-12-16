#include "Graph/MapForgeEdGraphNode.h"

#include "EdGraph/EdGraphPin.h"
#include "Graph/MapForgeEdGraph.h"
#include "Graph/MapForgeEdGraphSchema.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "Graph/SMapForgeGraphNode.h"
#include "SGraphNodeKnot.h"

#define LOCTEXT_NAMESPACE "MapForgeEdGraphNode"

UMapForgeEdGraphNode::UMapForgeEdGraphNode()
{
	bCanRenameNode = true;
}

UMapForgeEdGraph* UMapForgeEdGraphNode::GetMapForgeGraph() const
{
	return Cast<UMapForgeEdGraph>(GetGraph());
}

UEdGraphPin* UMapForgeEdGraphNode::CreateMapForgePin(EEdGraphPinDirection Direction, const FMapForgePinDesc& Desc)
{
	if (Desc.IsValue())
	{
		UEdGraphPin* ValuePin = CreatePin(Direction, UMapForgeEdGraphSchema::MakeValuePinType(Desc.ValueType), Desc.Name);
		const FString TypeName = Desc.ValueType.ToString();
		if (Direction == EGPD_Input)
		{
			ValuePin->PinFriendlyName = FText::FromString(UE::MapForge::DescribeSetting(*RuntimeNode, Desc.Setting));
			ValuePin->PinToolTip = FString::Printf(TEXT("%s value. Not linked: %s"), *TypeName, *DescribeOwnValue(Desc.Setting));
		}
		else
		{
			// The title or subtitle already says what comes out.
			ValuePin->PinFriendlyName = FText::FromString(TypeName);
			ValuePin->PinToolTip = FString::Printf(TEXT("%s value"), *TypeName);
		}
		return ValuePin;
	}

	UEdGraphPin* Pin = CreatePin(Direction, UMapForgeEdGraphSchema::MakePinType(Desc.Type, Desc.bMulti), Desc.Name);
	FString Tooltip = UE::MapForge::DataTypeToString(Desc.Type);
	if (Direction == EGPD_Input)
	{
		if (Desc.bMulti) { Tooltip += TEXT(", accepts several links (delivered in link order)"); }
		Tooltip += Desc.bOptional ? TEXT(", optional") : TEXT(", required");
	}
	Pin->PinToolTip = Tooltip;
	return Pin;
}

FString UMapForgeEdGraphNode::DescribeOwnValue(const FMapForgeSettingPath& Setting) const
{
	const FMapForgeValueRef Value = UE::MapForge::GetSettingValue(*RuntimeNode, Setting);
	return Value.Property ? Value.ToString() : FString(TEXT("the variable's default"));
}

UEdGraphPin* UMapForgeEdGraphNode::CreateOrphanPin(EEdGraphPinDirection Direction, FName PinName, const FEdGraphPinType& Type)
{
	UEdGraphPin* Pin = CreatePin(Direction, Type, PinName);
	Pin->bOrphanedPin = true;
	Pin->PinToolTip = TEXT("This pin no longer exists on the node. Break the link or restore the pin.");
	return Pin;
}

void UMapForgeEdGraphNode::AllocateDefaultPins()
{
	if (!RuntimeNode)
	{
		return;
	}
	FMapForgePinDeclarations Declarations;
	RuntimeNode->GetAllPins(Declarations);
	for (const FMapForgePinDesc& Desc : Declarations.Inputs)
	{
		CreateMapForgePin(EGPD_Input, Desc);
	}
	for (const FMapForgePinDesc& Desc : Declarations.Outputs)
	{
		CreateMapForgePin(EGPD_Output, Desc);
	}
}

bool UMapForgeEdGraphNode::GetCanRenameNode() const
{
	// Cached values are identified by their cache name (details panel), not a node name.
	return bCanRenameNode && (!RuntimeNode || UMapForgeEdGraph::UsesNodeName(*RuntimeNode));
}

FText UMapForgeEdGraphNode::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	if (!RuntimeNode)
	{
		return LOCTEXT("MissingNode", "Missing node (class deleted?)");
	}

	const FText ClassName = RuntimeNode->GetNodeDisplayName();
	const FText Subtitle = RuntimeNode->GetNodeSubtitle();
	const bool bNamed = !RuntimeNode->GetNodeName().IsNone();
	const FText Main = bNamed ? FText::FromName(RuntimeNode->GetNodeName()) : ClassName;

	if (TitleType == ENodeTitleType::EditableTitle)
	{
		return bNamed ? Main : FText::GetEmpty();
	}
	if (TitleType != ENodeTitleType::FullTitle)
	{
		return Main;
	}

	// SNodeTitle draws every line after the first as a subtitle.
	FText Lines = Main;
	if (bNamed)
	{
		Lines = FText::Format(LOCTEXT("TitleWithClass", "{0}\n{1}"), Lines, ClassName);
	}
	if (!Subtitle.IsEmpty())
	{
		Lines = FText::Format(LOCTEXT("TitleWithSubtitle", "{0}\n{1}"), Lines, Subtitle);
	}
	return Lines;
}

FLinearColor UMapForgeEdGraphNode::GetNodeTitleColor() const
{
	return RuntimeNode ? RuntimeNode->GetNodeColor() : FLinearColor::Red;
}

FText UMapForgeEdGraphNode::GetTooltipText() const
{
	return RuntimeNode ? RuntimeNode->GetNodeTooltip() : FText::GetEmpty();
}

void UMapForgeEdGraphNode::OnRenameNode(const FString& NewName)
{
	if (!RuntimeNode)
	{
		return;
	}
	const FString Trimmed = NewName.TrimStartAndEnd();
	FName Name;
	if (!Trimmed.IsEmpty())
	{
		// Node names must stay unique: links typed in the details panel and scripts refer to them.
		const UMapForgeEdGraph* Graph = GetMapForgeGraph();
		Name = Graph ? Graph->MakeUniqueNodeName(Trimmed, RuntimeNode) : FName(*Trimmed);
	}
	if (Name != RuntimeNode->GetNodeName())
	{
		Modify();
		RuntimeNode->Modify();
		RuntimeNode->SetNodeName(Name);
	}
}

void UMapForgeEdGraphNode::AutowireNewNode(UEdGraphPin* FromPin)
{
	if (!FromPin)
	{
		return;
	}
	const UEdGraphSchema* Schema = GetSchema();
	for (UEdGraphPin* Pin : Pins)
	{
		if (Pin->Direction != FromPin->Direction && Schema->CanCreateConnection(FromPin, Pin).Response != CONNECT_RESPONSE_DISALLOW)
		{
			Schema->TryCreateConnection(FromPin, Pin);
			return;
		}
	}
}

void UMapForgeEdGraphNode::GetPinHoverText(const UEdGraphPin& Pin, FString& HoverTextOut) const
{
	HoverTextOut = FString::Printf(TEXT("%s\n%s"), Pin.PinFriendlyName.IsEmpty() ? *Pin.PinName.ToString() : *Pin.PinFriendlyName.ToString(), *Pin.PinToolTip);
}

TSharedPtr<SGraphNode> UMapForgeEdGraphNode::CreateVisualWidget()
{
	return SNew(SMapForgeGraphNode, this);
}

void UMapForgeEdGraphNode::PrepareForCopying()
{
	if (RuntimeNode)
	{
		// Temporarily own the runtime node so ExportNodesToText writes it out with this node.
		RuntimeNode->Rename(nullptr, this, REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional);
	}
}

void UMapForgeEdGraphNode::PostCopyNode()
{
	const UMapForgeEdGraph* Graph = GetMapForgeGraph();
	if (RuntimeNode && Graph && Graph->GetRuntimeGraph())
	{
		RuntimeNode->Rename(nullptr, Graph->GetRuntimeGraph(), REN_DontCreateRedirectors | REN_DoNotDirty | REN_NonTransactional);
	}
}

// Reroute

UMapForgeEdGraphNode_Reroute::UMapForgeEdGraphNode_Reroute()
{
	bCanRenameNode = false;
}

FText UMapForgeEdGraphNode_Reroute::GetNodeTitle(ENodeTitleType::Type TitleType) const
{
	return TitleType == ENodeTitleType::EditableTitle ? FText::GetEmpty() : LOCTEXT("RerouteTitle", "Reroute");
}

FText UMapForgeEdGraphNode_Reroute::GetTooltipText() const
{
	return LOCTEXT("RerouteTooltip", "Reroute node: passes its input through unchanged.");
}

bool UMapForgeEdGraphNode_Reroute::ShouldDrawNodeAsControlPointOnly(int32& OutInputPinIndex, int32& OutOutputPinIndex) const
{
	OutInputPinIndex = Pins.IndexOfByPredicate([](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Input; });
	OutOutputPinIndex = Pins.IndexOfByPredicate([](const UEdGraphPin* Pin) { return Pin->Direction == EGPD_Output; });
	return OutInputPinIndex != INDEX_NONE && OutOutputPinIndex != INDEX_NONE;
}

UEdGraphPin* UMapForgeEdGraphNode_Reroute::GetPassThroughPin(const UEdGraphPin* FromPin) const
{
	if (!FromPin)
	{
		return nullptr;
	}
	for (UEdGraphPin* Pin : Pins)
	{
		if (Pin->Direction != FromPin->Direction && !Pin->bOrphanedPin)
		{
			return Pin;
		}
	}
	return nullptr;
}

TSharedPtr<SGraphNode> UMapForgeEdGraphNode_Reroute::CreateVisualWidget()
{
	return SNew(SGraphNodeKnot, this);
}

#undef LOCTEXT_NAMESPACE
