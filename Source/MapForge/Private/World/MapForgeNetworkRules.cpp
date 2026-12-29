#include "World/MapForgeNetworkRules.h"

#include "Graph/MapForgeGraph.h"
#include "MapForgeMapType.h"
#include "Math/RandomStream.h"

namespace UE::MapForge::NetworkRulesPrivate
{
	/** Gives the network its own random numbers, away from those of the maps and side areas. */
	const FName StreamName = TEXT("<network>");
	const FName SpecialStreamName = TEXT("<special maps>");

	bool CanPick(const FMapForgeSideAreaChoice& Choice)
	{
		return Choice.MapType && Choice.Weight > 0.f;
	}

	/** Weighted pick of an entry that is not in Used. INDEX_NONE when there is none. */
	int32 Pick(const TArray<FMapForgeSideAreaChoice>& Pool, const TArray<int32>& Used, FRandomStream& Random)
	{
		float Total = 0.f;
		for (int32 I = 0; I < Pool.Num(); ++I)
		{
			Total += CanPick(Pool[I]) && !Used.Contains(I) ? Pool[I].Weight : 0.f;
		}
		float Value = Random.FRand() * Total;
		int32 Picked = INDEX_NONE;
		for (int32 I = 0; I < Pool.Num(); ++I)
		{
			if (!CanPick(Pool[I]) || Used.Contains(I))
			{
				continue;
			}
			Picked = I;
			if (Value < Pool[I].Weight)
			{
				break;
			}
			Value -= Pool[I].Weight;
		}
		return Picked;
	}

	/** How many maps get something at a complexity. */
	int32 GetCount(const int32 Min, const int32 Max, const float Complexity)
	{
		return FMath::FloorToInt32(FMath::Lerp(double(Min), double(FMath::Max(Max, Min)), FMath::Clamp(double(Complexity), 0.0, 1.0)));
	}
}

int32 UMapForgeNetworkRules_Layered::GetNumLayers(const float Complexity) const
{
	const int32 Low = FMath::Max(MinLayers, 0);
	return FMath::RoundToInt32(FMath::Lerp(double(Low), double(FMath::Max(MaxLayers, Low)), FMath::Clamp(double(Complexity), 0.0, 1.0)));
}

void UMapForgeNetworkRules_Layered::AddToNetwork(const int32 WorldSeed, const FMapForgeSessionOptions& Options, FMapForgeWorldNetwork& Network) const
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::NetworkRulesPrivate;

	const FMapForgeWorldNode* From = Network.FindNode(FromNode);
	const FMapForgeWorldNode* To = Network.FindNode(ToNode);
	if (!From || !To || From == To)
	{
		return;
	}
	const FVector2D FromPosition = From->EditorPosition;
	const FVector2D ToPosition = To->EditorPosition;
	const int32 NumLayers = Pool.ContainsByPredicate(CanPick) ? GetNumLayers(Options.Complexity) : 0;
	const int32 LowWidth = FMath::Max(MinWidth, 1);
	FRandomStream Random(MakeInstanceSeed(WorldSeed, StreamName));

	// The maps, layer by layer, with the authored ones at both ends.
	TArray<TArray<FName>> Layers = { { FromNode } };
	TArray<FName> Added;
	int32 Number = 0;
	for (int32 Layer = 0; Layer < NumLayers; ++Layer)
	{
		TArray<FName>& Ids = Layers.AddDefaulted_GetRef();
		TArray<int32> Used;
		const int32 Width = Random.RandRange(LowWidth, FMath::Max(MaxWidth, LowWidth));
		for (int32 Lane = 0; Lane < Width; ++Lane)
		{
			int32 Picked = Pick(Pool, Used, Random);
			if (Picked == INDEX_NONE)
			{
				Used.Reset();
				Picked = Pick(Pool, Used, Random);
			}
			Used.Add(Picked);
			const FMapForgeSideAreaChoice& Choice = Pool[Picked];
			const FName Name = Choice.Name.IsNone() ? Choice.MapType->GetFName() : Choice.Name;

			FMapForgeWorldNode Node;
			do
			{
				Node.Id = FName(*FString::Printf(TEXT("%s%d"), *Name.ToString(), ++Number));
			}
			while (Network.FindNode(Node.Id));
			Node.Name = Name;
			Node.MapType = Choice.MapType;
			Node.VariableOverrides = Choice.VariableOverrides;
			Node.EditorPosition = FMath::Lerp(FromPosition, ToPosition, double(Layer + 1) / double(NumLayers + 1)) + FVector2D(0.0, (Lane - (Width - 1) * 0.5) * 300.0);
			Ids.Add(Node.Id);
			Added.Add(Node.Id);
			Network.Nodes.Add(MoveTemp(Node));
		}
	}
	Layers.Add({ ToNode });

	// The links. Ways never cross, so they run side by side like the maps of a layer.
	TArray<TPair<FName, FName>> Links;
	for (int32 Layer = 0; Layer + 1 < Layers.Num(); ++Layer)
	{
		const TArray<FName>& Here = Layers[Layer];
		const TArray<FName>& Next = Layers[Layer + 1];
		const int32 Num = FMath::Max(Here.Num(), Next.Num());
		for (int32 K = 0; K < Num; ++K)
		{
			const FIntPoint Link(K * Here.Num() / Num, K * Next.Num() / Num);
			if (K > 0)
			{
				const FIntPoint Before((K - 1) * Here.Num() / Num, (K - 1) * Next.Num() / Num);
				if (Before.X != Link.X && Before.Y != Link.Y && Random.FRand() < CrossLinkChance)
				{
					const bool bUp = Random.FRand() < 0.5f;
					Links.Emplace(Here[bUp ? Link.X : Before.X], Next[bUp ? Before.Y : Link.Y]);
				}
			}
			Links.Emplace(Here[Link.X], Next[Link.Y]);
		}
	}

	auto SetExtraPortals = [&Network](const FName NodeId, const FName Slot, const int32 Count)
	{
		FMapForgeWorldNode* Node = Network.FindNode(NodeId);
		SetPortalSlotCount(Node->MapType, Slot, Count, Node->VariableOverrides);
	};
	TMap<FName, int32> NumExits;
	TMap<FName, int32> NumEntries;
	for (const TPair<FName, FName>& Link : Links)
	{
		++NumExits.FindOrAdd(Link.Key);
		++NumEntries.FindOrAdd(Link.Value);
	}
	for (const TPair<FName, int32>& Node : NumExits)
	{
		SetExtraPortals(Node.Key, ExtraExitSlot, Node.Value - 1);
	}
	for (const TPair<FName, int32>& Node : NumEntries)
	{
		SetExtraPortals(Node.Key, ExtraEntrySlot, Node.Value - 1);
	}

	TMap<FName, int32> UsedExits;
	TMap<FName, int32> UsedEntries;
	auto NextPortal = [&Network](const FName NodeId, const FName First, const FName ExtraSlot, const int32 Count, TMap<FName, int32>& Used)
	{
		const int32 Index = Used.FindOrAdd(NodeId)++;
		return Index == 0 ? First : MakeSidePortalKey(Network.FindNode(NodeId)->MapType, ExtraSlot, Index - 1, Count - 1);
	};
	for (const TPair<FName, FName>& Link : Links)
	{
		FMapForgeWorldLink& New = Network.Links.AddDefaulted_GetRef();
		New.FromNode = Link.Key;
		New.FromPortal = NextPortal(Link.Key, ExitPortal, ExtraExitSlot, NumExits[Link.Key], UsedExits);
		New.ToNode = Link.Value;
		New.ToPortal = NextPortal(Link.Value, EntryPortal, ExtraEntrySlot, NumEntries[Link.Value], UsedEntries);
	}

	// With random numbers of their own, so special maps change nothing else about a world.
	FRandomStream SpecialRandom(MakeInstanceSeed(WorldSeed, SpecialStreamName));
	TSet<FName> Special;
	auto CanBeSpecial = [&Links, &Special](const FName Id)
	{
		return !Special.Contains(Id) && !Links.ContainsByPredicate([&](const TPair<FName, FName>& Way)
		{
			return Way.Value == Id && !Links.ContainsByPredicate([&](const TPair<FName, FName>& Other)
			{
				return Other.Key == Way.Key && Other.Value != Id && !Special.Contains(Other.Value);
			});
		});
	};
	for (int32 Left = SpecialChanges.IsEmpty() ? 0 : GetCount(MinSpecialMaps, MaxSpecialMaps, Options.Complexity); Left > 0; --Left)
	{
		const TArray<FName> Candidates = Added.FilterByPredicate(CanBeSpecial);
		if (Candidates.IsEmpty())
		{
			break;
		}
		const FName Picked = Candidates[SpecialRandom.RandHelper(Candidates.Num())];
		Special.Add(Picked);
		Network.FindNode(Picked)->FinalChanges.Append(SpecialChanges);
	}

	for (int32 NumWithSides = SideAreas.IsEmpty() ? 0 : GetCount(MinSideAreaMaps, MaxSideAreaMaps, Options.Complexity); NumWithSides > 0 && !Added.IsEmpty(); --NumWithSides)
	{
		const int32 Picked = Random.RandHelper(Added.Num());
		FMapForgeSideAreaRules& Rules = Network.SideAreas.AddDefaulted_GetRef();
		Rules.Node = Added[Picked];
		Rules.Rules = SideAreas;
		Added.RemoveAt(Picked);
	}
}

void UMapForgeNetworkRules_Layered::Validate(const UMapForgeWorldAsset& World, TArray<FMapForgeWorldIssue>& OutIssues) const
{
	auto Add = [&OutIssues](const EMapForgeSeverity Severity, FString Message)
	{
		OutIssues.Add({ Severity, NAME_None, NAME_None, TEXT("Network Rules: ") + MoveTemp(Message) });
	};
	for (const FName Node : { FromNode, ToNode })
	{
		if (!World.FindNode(Node))
		{
			Add(EMapForgeSeverity::Error, FString::Printf(TEXT("there is no node '%s'."), *Node.ToString()));
		}
	}
	if (FromNode == ToNode)
	{
		Add(EMapForgeSeverity::Error, TEXT("From Node and To Node are the same."));
	}
	if (MaxLayers > 0 && !Pool.ContainsByPredicate(UE::MapForge::NetworkRulesPrivate::CanPick))
	{
		Add(EMapForgeSeverity::Error, TEXT("the pool has no map to pick."));
	}
	for (const FMapForgeSessionVariable& Change : SpecialChanges)
	{
		for (const FMapForgeSideAreaChoice& Choice : Pool)
		{
			const UMapForgeGraph* Graph = Choice.MapType ? Choice.MapType->Graph.Get() : nullptr;
			const FPropertyBagPropertyDesc* Variable = Graph ? Graph->FindVariable(Change.Name) : nullptr;
			if (Graph && (!Variable || !Graph->IsVariableExposed(Variable->ID) || !FMapForgeValueType::FromVariable(*Variable).IsNumeric()))
			{
				Add(EMapForgeSeverity::Warning, FString::Printf(TEXT("the maps of '%s' have no exposed numeric variable '%s'; that special change does nothing for them."),
					*Choice.Name.ToString(), *Change.Name.ToString()));
			}
		}
	}
	if (MaxLayers < MinLayers || MaxWidth < MinWidth || MaxSideAreaMaps < MinSideAreaMaps || MaxSpecialMaps < MinSpecialMaps)
	{
		Add(EMapForgeSeverity::Warning, TEXT("a maximum is below its minimum."));
	}
}
