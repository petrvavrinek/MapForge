#include "World/MapForgeWorldSelection.h"

#include "Graph/MapForgeNode.h"
#include "MapForgeMapType.h"

void UMapForgeWorldSelection::LoadNode(const UMapForgeWorldAsset& Asset, FName NodeId)
{
	Clear();
	const FMapForgeWorldNode* Found = Asset.FindNode(NodeId);
	if (!Found)
	{
		return;
	}
	Kind = EMapForgeWorldSelectionKind::Node;
	Node = *Found;
	LoadedNodeId = NodeId;
	if (const FMapForgeSideAreaRules* Rules = Asset.FindSideAreaRules(NodeId))
	{
		SideAreaRules = Rules->Rules;
	}
	RefreshInfo(Asset);
}

void UMapForgeWorldSelection::LoadLink(const UMapForgeWorldAsset& Asset, int32 InLinkIndex)
{
	Clear();
	if (!Asset.Links.IsValidIndex(InLinkIndex))
	{
		return;
	}
	Kind = EMapForgeWorldSelectionKind::Link;
	LinkIndex = InLinkIndex;
	Link = Asset.Links[InLinkIndex];
	RefreshInfo(Asset);
}

void UMapForgeWorldSelection::Clear()
{
	Kind = EMapForgeWorldSelectionKind::None;
	LinkIndex = INDEX_NONE;
	LoadedNodeId = NAME_None;
	Node = FMapForgeWorldNode();
	SideAreaRules.Reset();
	Link = FMapForgeWorldLink();
	PortalSlots.Reset();
	Problems.Reset();
}

void UMapForgeWorldSelection::RefreshInfo(const UMapForgeWorldAsset& Asset)
{
	PortalSlots.Reset();
	Problems.Reset();
	TArray<FMapForgeWorldIssue> Issues;
	Asset.Validate(Issues);

	if (Kind == EMapForgeWorldSelectionKind::Node)
	{
		if (Node.MapType)
		{
			TArray<FMapForgePortalSlotInfo> Slots;
			Node.MapType->GetPortalSlots(Slots);
			const TArray<FMapForgeParameter> Parameters = Node.MapType->GetEffectiveParameters(Node.ParameterOverrides);
			for (const FMapForgePortalSlotInfo& Slot : Slots)
			{
				const FString Count = Slot.CountParameter.IsNone() ? FString::FromInt(Slot.Count)
					: FString::Printf(TEXT("%d (from parameter %s)"), Slot.ResolveCount(Parameters), *Slot.CountParameter.ToString());
				PortalSlots.Add(FString::Printf(TEXT("%s x %s: %s  [%s]"), *Slot.Key.ToString(), *Count, *Slot.Placement, *Slot.SourceNodeTitle));
			}
			if (Slots.IsEmpty())
			{
				PortalSlots.Add(TEXT("No node of this Map Type's graph declares portal slots."));
			}
		}
		for (const FMapForgeWorldIssue& Issue : Issues)
		{
			if (Issue.Node == LoadedNodeId)
			{
				Problems.Add(FString::Printf(TEXT("%s: %s"), Issue.Severity == EMapForgeSeverity::Error ? TEXT("Error") : TEXT("Warning"), *Issue.Message));
			}
		}
	}
	else if (Kind == EMapForgeWorldSelectionKind::Link)
	{
		for (const FMapForgeWorldIssue& Issue : Issues)
		{
			if ((Issue.Node == Link.FromNode && Issue.Portal == Link.FromPortal) || (Issue.Node == Link.ToNode && Issue.Portal == Link.ToPortal))
			{
				Problems.Add(FString::Printf(TEXT("%s: %s"), Issue.Severity == EMapForgeSeverity::Error ? TEXT("Error") : TEXT("Warning"), *Issue.Message));
			}
		}
	}
}

bool UMapForgeWorldSelection::Apply(UMapForgeWorldAsset& Asset, FString& OutError)
{
	if (Kind == EMapForgeWorldSelectionKind::Link)
	{
		if (Asset.Links.IsValidIndex(LinkIndex))
		{
			Asset.Links[LinkIndex] = Link;
		}
		return true;
	}
	if (Kind != EMapForgeWorldSelectionKind::Node || !Asset.FindNode(LoadedNodeId))
	{
		return true;
	}

	bool bOk = true;
	if (Node.Id != LoadedNodeId)
	{
		if (Asset.RenameNode(LoadedNodeId, Node.Id))
		{
			LoadedNodeId = Node.Id;
		}
		else
		{
			OutError = FString::Printf(TEXT("Cannot rename '%s' to '%s': the id is empty or taken."), *LoadedNodeId.ToString(), *Node.Id.ToString());
			Node.Id = LoadedNodeId;
			bOk = false;
		}
	}
	if (FMapForgeWorldNode* Target = Asset.Nodes.FindByPredicate([this](const FMapForgeWorldNode& N) { return N.Id == LoadedNodeId; }))
	{
		*Target = Node;
	}

	FMapForgeSideAreaRules* Rules = Asset.FindSideAreaRules(LoadedNodeId);
	if (SideAreaRules.IsEmpty())
	{
		Asset.SideAreas.RemoveAll([this](const FMapForgeSideAreaRules& R) { return R.Node == LoadedNodeId; });
	}
	else
	{
		if (!Rules)
		{
			Rules = &Asset.SideAreas.AddDefaulted_GetRef();
			Rules->Node = LoadedNodeId;
		}
		Rules->Rules = SideAreaRules;
	}
	return bOk;
}
