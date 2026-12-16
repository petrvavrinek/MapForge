#include "Graph/MapForgeEdGraph.h"

#include "EdGraph/EdGraphPin.h"
#include "EdGraphNode_Comment.h"
#include "Graph/MapForgeEdGraphNode.h"
#include "Graph/MapForgeEdGraphSchema.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "Nodes/MapForgeNodes_Cache.h"
#include "Nodes/MapForgeNodes_Subgraph.h"
#include "Nodes/MapForgeNodes_Values.h"

namespace UE::MapForge::Editor::Private
{
	/** (FromNode, FromPin, ToNode, ToPin). */
	using FLinkKey = TTuple<FGuid, FName, FGuid, FName>;

	FLinkKey MakeKey(const FMapForgeGraphLink& Link)
	{
		return FLinkKey(Link.FromNode, Link.FromPin, Link.ToNode, Link.ToPin);
	}

	FMapForgeGraphComment MakeComment(const UEdGraphNode_Comment& Node)
	{
		FMapForgeGraphComment Comment;
		Comment.Id = Node.NodeGuid;
		Comment.Text = Node.NodeComment;
		Comment.Position = FIntPoint(Node.NodePosX, Node.NodePosY);
		Comment.Size = FIntPoint(Node.NodeWidth, Node.NodeHeight);
		Comment.Color = Node.CommentColor;
		Comment.FontSize = Node.FontSize;
		return Comment;
	}

	const FEdGraphPinType* FindDeclaredType(const UEdGraphNode& Node, FName PinName)
	{
		for (const UEdGraphPin* Pin : Node.Pins)
		{
			if (Pin->PinName == PinName)
			{
				return &Pin->PinType;
			}
		}
		return nullptr;
	}
}

void UMapForgeEdGraph::Init(UMapForgeGraph* InRuntimeGraph)
{
	RuntimeGraph = InRuntimeGraph;
	Schema = UMapForgeEdGraphSchema::StaticClass();
	RebuildFromRuntime();
}

UMapForgeEdGraphNode* UMapForgeEdGraph::CreateMirrorNode(UMapForgeNode* RuntimeNode, bool bSelectNewNode)
{
	UMapForgeEdGraphNode* Node = nullptr;
	if (RuntimeNode->IsA<UMapForgeNode_Reroute>())
	{
		FGraphNodeCreator<UMapForgeEdGraphNode_Reroute> Creator(*this);
		Node = Creator.CreateNode(bSelectNewNode);
		Node->RuntimeNode = RuntimeNode;
		Creator.Finalize();
	}
	else
	{
		FGraphNodeCreator<UMapForgeEdGraphNode> Creator(*this);
		Node = Creator.CreateNode(bSelectNewNode);
		Node->RuntimeNode = RuntimeNode;
		Creator.Finalize();
	}
	const FIntPoint Position = RuntimeNode->GetEditorPosition();
	Node->NodePosX = Position.X;
	Node->NodePosY = Position.Y;
	return Node;
}

void UMapForgeEdGraph::RebuildFromRuntime()
{
	using namespace UE::MapForge::Editor::Private;

	TGuardValue<bool> Guard(bIsRebuilding, true);

	for (UEdGraphNode* Node : TArray<UEdGraphNode*>(Nodes))
	{
		Node->BreakAllNodeLinks();
		RemoveNode(Node);
	}

	if (!RuntimeGraph)
	{
		NotifyGraphChanged();
		return;
	}

	// Nodes. Empty entries (possible in the details panel) have nothing to show.
	for (UMapForgeNode* RuntimeNode : RuntimeGraph->Nodes)
	{
		if (RuntimeNode)
		{
			CreateMirrorNode(RuntimeNode, /*bSelectNewNode*/ false);
		}
	}
	AutoLayoutIfNeeded();

	/**
	 * Links, in runtime order (that order is the delivery order of multi inputs).
	 * Pins that the node no longer declares become orphaned pins so the link stays visible and can be broken.
	 */
	for (const FMapForgeGraphLink& Link : RuntimeGraph->Links)
	{
		UMapForgeEdGraphNode* From = FindNodeByGuid(Link.FromNode);
		UMapForgeEdGraphNode* To = FindNodeByGuid(Link.ToNode);
		if (!From || !To)
		{
			continue; // Dangling link: the compiler reports it; the mirror cannot draw it.
		}

		UEdGraphPin* OutPin = From->FindPin(Link.FromPin, EGPD_Output);
		UEdGraphPin* InPin = To->FindPin(Link.ToPin, EGPD_Input);
		if (!OutPin && !InPin)
		{
			continue;
		}
		if (!OutPin)
		{
			OutPin = From->CreateOrphanPin(EGPD_Output, Link.FromPin, InPin->PinType);
		}
		if (!InPin)
		{
			InPin = To->CreateOrphanPin(EGPD_Input, Link.ToPin, OutPin->PinType);
		}
		if (!OutPin->LinkedTo.Contains(InPin))
		{
			OutPin->MakeLinkTo(InPin);
		}
	}

#if WITH_EDITORONLY_DATA
	for (const FMapForgeGraphComment& Comment : RuntimeGraph->Comments)
	{
		UEdGraphNode_Comment* Node = NewObject<UEdGraphNode_Comment>(this, NAME_None, RF_Transactional);
		Node->NodeGuid = Comment.Id.IsValid() ? Comment.Id : FGuid::NewGuid();
		Node->NodeComment = Comment.Text;
		Node->NodePosX = Comment.Position.X;
		Node->NodePosY = Comment.Position.Y;
		Node->NodeWidth = Comment.Size.X;
		Node->NodeHeight = Comment.Size.Y;
		Node->CommentColor = Comment.Color;
		Node->FontSize = Comment.FontSize;
		AddNode(Node, /*bFromUI*/ false, /*bSelectNewNode*/ false);
	}
#endif

	NotifyGraphChanged();
}

void UMapForgeEdGraph::AutoLayoutIfNeeded()
{
	const TArray<UMapForgeEdGraphNode*> MapForgeNodes = GetMapForgeNodes();
	if (MapForgeNodes.Num() < 2)
	{
		return;
	}
	for (const UMapForgeEdGraphNode* Node : MapForgeNodes)
	{
		if (Node->RuntimeNode->GetEditorPosition() != FIntPoint::ZeroValue)
		{
			return;
		}
	}

	// Column = longest link path from a source; rows in graph order. Deterministic, cycles tolerated.
	TMap<FGuid, int32> Depth;
	for (const UMapForgeEdGraphNode* Node : MapForgeNodes)
	{
		Depth.Add(Node->RuntimeNode->GetNodeGuid(), 0);
	}
	for (int32 Pass = 0; Pass < MapForgeNodes.Num(); ++Pass)
	{
		bool bChanged = false;
		for (const FMapForgeGraphLink& Link : RuntimeGraph->Links)
		{
			const int32* FromDepth = Depth.Find(Link.FromNode);
			int32* ToDepth = Depth.Find(Link.ToNode);
			if (FromDepth && ToDepth && *ToDepth < *FromDepth + 1)
			{
				*ToDepth = *FromDepth + 1;
				bChanged = true;
			}
		}
		if (!bChanged)
		{
			break;
		}
	}

	constexpr int32 ColumnWidth = 420;
	constexpr int32 RowGap = 60;
	TMap<int32, int32> NextY;
	for (UMapForgeEdGraphNode* Node : MapForgeNodes)
	{
		const int32 Column = Depth.FindChecked(Node->RuntimeNode->GetNodeGuid());
		int32& Y = NextY.FindOrAdd(Column);
		int32 NumInputs = 0;
		int32 NumOutputs = 0;
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			(Pin->Direction == EGPD_Input ? NumInputs : NumOutputs)++;
		}
		Node->NodePosX = Column * ColumnWidth;
		Node->NodePosY = Y;
		// Editor-only data written without Modify: opening the editor must not dirty the asset.
		Node->RuntimeNode->SetEditorPosition(FIntPoint(Node->NodePosX, Node->NodePosY));
		Y += 90 + 26 * FMath::Max(NumInputs, NumOutputs) + RowGap;
	}
}

bool UMapForgeEdGraph::SyncToRuntime()
{
	using namespace UE::MapForge::Editor::Private;

	if (!RuntimeGraph)
	{
		return false;
	}

	bool bChanged = false;
	bool bGraphModified = false;
	auto ModifyGraph = [this, &bGraphModified, &bChanged]()
	{
		if (!bGraphModified)
		{
			RuntimeGraph->Modify();
			bGraphModified = true;
		}
		bChanged = true;
	};

	const TArray<UMapForgeEdGraphNode*> MapForgeNodes = GetMapForgeNodes();
	TSet<const UMapForgeNode*> Mirrored;
	TSet<FGuid> MirroredGuids;
	for (const UMapForgeEdGraphNode* Node : MapForgeNodes)
	{
		Mirrored.Add(Node->RuntimeNode);
		MirroredGuids.Add(Node->RuntimeNode->GetNodeGuid());
	}

	// 1. Nodes deleted in the editor.
	for (int32 Index = RuntimeGraph->Nodes.Num() - 1; Index >= 0; --Index)
	{
		const UMapForgeNode* Node = RuntimeGraph->Nodes[Index];
		if (Node && !Mirrored.Contains(Node))
		{
			ModifyGraph();
			RuntimeGraph->Nodes.RemoveAt(Index);
		}
	}

	// 2. Nodes created or pasted in the editor (appended in mirror order).
	for (UMapForgeEdGraphNode* Node : MapForgeNodes)
	{
		UMapForgeNode* RuntimeNode = Node->RuntimeNode;
		if (!RuntimeGraph->Nodes.Contains(RuntimeNode))
		{
			if (RuntimeNode->GetOuter() != RuntimeGraph)
			{
				RuntimeNode->Rename(nullptr, RuntimeGraph, REN_DontCreateRedirectors | REN_DoNotDirty);
			}
			RuntimeNode->SetFlags(RF_Transactional);
			ModifyGraph();
			RuntimeGraph->Nodes.Add(RuntimeNode);
		}
	}

	// 3. Positions.
	for (UMapForgeEdGraphNode* Node : MapForgeNodes)
	{
		const FIntPoint Position(Node->NodePosX, Node->NodePosY);
		if (Node->RuntimeNode->GetEditorPosition() != Position)
		{
			Node->RuntimeNode->Modify();
			Node->RuntimeNode->SetEditorPosition(Position);
			bChanged = true;
		}
	}

	/**
	 * 4. Links. Links between mirrored nodes follow the mirror; untouched links keep their order (multi-input order).
	 *    Links to a node that no longer exists (deleted in the editor, possibly in an earlier session) are dropped.
	 *    Links without a node GUID yet (being typed in the details panel) are left alone.
	 */
	TArray<FLinkKey> Desired;
	TSet<FLinkKey> DesiredSet;
	for (const UMapForgeEdGraphNode* Node : MapForgeNodes)
	{
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			if (Pin->Direction != EGPD_Input)
			{
				continue;
			}
			for (const UEdGraphPin* Linked : Pin->LinkedTo)
			{
				const UMapForgeEdGraphNode* From = Linked ? Cast<UMapForgeEdGraphNode>(Linked->GetOwningNode()) : nullptr;
				if (From && From->RuntimeNode)
				{
					const FLinkKey Key(From->RuntimeNode->GetNodeGuid(), Linked->PinName, Node->RuntimeNode->GetNodeGuid(), Pin->PinName);
					if (!DesiredSet.Contains(Key))
					{
						DesiredSet.Add(Key);
						Desired.Add(Key);
					}
				}
			}
		}
	}

	TArray<FMapForgeGraphLink> NewLinks;
	TSet<FLinkKey> Present;
	bool bLinksChanged = false;
	if (RuntimeGraph->RemoveDanglingLinks() > 0)
	{
		bGraphModified = true; // RemoveDanglingLinks called Modify.
		bChanged = true;
	}
	for (const FMapForgeGraphLink& Link : RuntimeGraph->Links)
	{
		const bool bManaged = MirroredGuids.Contains(Link.FromNode) && MirroredGuids.Contains(Link.ToNode);
		const FLinkKey Key = MakeKey(Link);
		if (!bManaged || DesiredSet.Contains(Key))
		{
			NewLinks.Add(Link);
			Present.Add(Key);
		}
		else
		{
			bLinksChanged = true;
		}
	}
	for (const FLinkKey& Key : Desired)
	{
		if (!Present.Contains(Key))
		{
			FMapForgeGraphLink& Link = NewLinks.AddDefaulted_GetRef();
			Link.FromNode = Key.Get<0>();
			Link.FromPin = Key.Get<1>();
			Link.ToNode = Key.Get<2>();
			Link.ToPin = Key.Get<3>();
			bLinksChanged = true;
		}
	}

#if WITH_EDITORONLY_DATA
	// Keep the editor-only node names of links (a details-panel editing aid) in step with renames.
	for (FMapForgeGraphLink& Link : NewLinks)
	{
		const UMapForgeEdGraphNode* From = FindNodeByGuid(Link.FromNode);
		const UMapForgeEdGraphNode* To = FindNodeByGuid(Link.ToNode);
		if (From && From->RuntimeNode->GetNodeName() != Link.FromNodeName)
		{
			Link.FromNodeName = From->RuntimeNode->GetNodeName();
			bLinksChanged = true;
		}
		if (To && To->RuntimeNode->GetNodeName() != Link.ToNodeName)
		{
			Link.ToNodeName = To->RuntimeNode->GetNodeName();
			bLinksChanged = true;
		}
	}
#endif

	if (bLinksChanged)
	{
		ModifyGraph();
		RuntimeGraph->Links = MoveTemp(NewLinks);
	}

	// 5. Comments.
#if WITH_EDITORONLY_DATA
	TArray<FMapForgeGraphComment> Comments;
	for (const UEdGraphNode* Node : Nodes)
	{
		if (const UEdGraphNode_Comment* Comment = Cast<UEdGraphNode_Comment>(Node))
		{
			Comments.Add(MakeComment(*Comment));
		}
	}
	if (Comments != RuntimeGraph->Comments)
	{
		ModifyGraph();
		RuntimeGraph->Comments = MoveTemp(Comments);
	}
#endif

	return bChanged;
}

UMapForgeEdGraphNode* UMapForgeEdGraph::CreateMapForgeNode(TSubclassOf<UMapForgeNode> NodeClass, const FVector2f& Location, bool bSelectNewNode)
{
	if (!RuntimeGraph || !NodeClass || NodeClass->HasAnyClassFlags(CLASS_Abstract))
	{
		return nullptr;
	}

	UMapForgeNode* RuntimeNode = NewObject<UMapForgeNode>(RuntimeGraph, NodeClass, NAME_None, RF_Transactional);
	if (UsesNodeName(*RuntimeNode))
	{
		RuntimeNode->SetNodeName(MakeUniqueNodeName(MakeBaseNodeName(*RuntimeNode), RuntimeNode));
	}
	RuntimeNode->SetEditorPosition(FIntPoint(FMath::RoundToInt32(Location.X), FMath::RoundToInt32(Location.Y)));

	Modify();
	return CreateMirrorNode(RuntimeNode, bSelectNewNode);
}

UMapForgeEdGraphNode* UMapForgeEdGraph::FindNodeByGuid(const FGuid& RuntimeGuid) const
{
	for (UEdGraphNode* Node : Nodes)
	{
		UMapForgeEdGraphNode* MapForgeNode = Cast<UMapForgeEdGraphNode>(Node);
		if (MapForgeNode && MapForgeNode->RuntimeNode && MapForgeNode->RuntimeNode->GetNodeGuid() == RuntimeGuid)
		{
			return MapForgeNode;
		}
	}
	return nullptr;
}

TArray<UMapForgeEdGraphNode*> UMapForgeEdGraph::GetMapForgeNodes() const
{
	TArray<UMapForgeEdGraphNode*> Out;
	for (UEdGraphNode* Node : Nodes)
	{
		UMapForgeEdGraphNode* MapForgeNode = Cast<UMapForgeEdGraphNode>(Node);
		if (MapForgeNode && MapForgeNode->RuntimeNode)
		{
			Out.Add(MapForgeNode);
		}
	}
	return Out;
}

FName UMapForgeEdGraph::MakeUniqueNodeName(const FString& Base, const UMapForgeNode* Ignore) const
{
	TSet<FName> Used;
	for (const UMapForgeEdGraphNode* Node : GetMapForgeNodes())
	{
		if (Node->RuntimeNode != Ignore)
		{
			Used.Add(Node->RuntimeNode->GetNodeName());
		}
	}

	FName Candidate(*Base);
	for (int32 Suffix = 1; Used.Contains(Candidate); ++Suffix)
	{
		Candidate = FName(*FString::Printf(TEXT("%s_%d"), *Base, Suffix));
	}
	return Candidate;
}

bool UMapForgeEdGraph::UsesNodeName(const UMapForgeNode& Node)
{
	return !Node.IsA<UMapForgeNode_Reroute>() && !Node.IsA<UMapForgeNode_SaveCached>() && !Node.IsA<UMapForgeNode_UseCached>()
		&& !Node.IsA<UMapForgeNode_GetVariable>();
}

FName UMapForgeEdGraph::MakeUniqueCacheName(const FString& Base, const UMapForgeNode* Ignore) const
{
	TSet<FName> Used;
	for (const UMapForgeEdGraphNode* Node : GetMapForgeNodes())
	{
		const UMapForgeNode_SaveCached* Save = Cast<UMapForgeNode_SaveCached>(Node->RuntimeNode);
		if (Save && Save != Ignore)
		{
			Used.Add(Save->CacheName);
		}
	}

	FName Candidate(*Base);
	for (int32 Suffix = 1; Used.Contains(Candidate); ++Suffix)
	{
		Candidate = FName(*FString::Printf(TEXT("%s_%d"), *Base, Suffix));
	}
	return Candidate;
}

const UMapForgeNode_SaveCached* UMapForgeEdGraph::FindSaveCached(FName CacheName) const
{
	for (const UMapForgeEdGraphNode* Node : GetMapForgeNodes())
	{
		const UMapForgeNode_SaveCached* Save = Cast<UMapForgeNode_SaveCached>(Node->RuntimeNode);
		if (Save && !CacheName.IsNone() && Save->CacheName == CacheName)
		{
			return Save;
		}
	}
	return nullptr;
}

FString UMapForgeEdGraph::MakeBaseNodeName(const UMapForgeNode& Node)
{
	FString Base;
	for (const TCHAR C : Node.GetNodeDisplayName().ToString())
	{
		if (FChar::IsAlnum(C))
		{
			Base.AppendChar(C);
		}
	}
	return Base.IsEmpty() ? FString(TEXT("Node")) : Base;
}
