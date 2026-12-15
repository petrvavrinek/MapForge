#include "Nodes/MapForgeNodes_Topology.h"

#include "Algo/BinarySearch.h"
#include "Graph/MapForgeNodeContext.h"
#include "MapForgeGameplayTags.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"

namespace UE::MapForge::TopologyNodes
{
	/** The organic boundary, or the bounds rectangle. */
	TArray<FVector2D> GetOutline(const FMapForgeDomainData& Domain)
	{
		return Domain.Boundary.Num() >= 3 ? Domain.Boundary : Geometry::MakeBoxPolygon(Domain.Bounds);
	}

	/** Count from a graph parameter if one is named and exists, else a seeded roll in [Min, Max]. */
	int32 ResolveCount(FMapForgeNodeContext& Ctx, FName Parameter, int32 Min, int32 Max, FRandomStream& Random)
	{
		const int32 Lo = FMath::Max(Min, 0);
		const int32 Rolled = Random.RandRange(Lo, FMath::Max(Max, Lo)); // Always drawn: keeps the stream stable.
		if (!Parameter.IsNone())
		{
			const double Value = Ctx.GetParameter(Parameter, -1.0);
			if (Value >= 0.0)
			{
				return FMath::RoundToInt32(Value);
			}
			Ctx.Warning(FString::Printf(TEXT("Count parameter '%s' does not exist; using the count range."), *Parameter.ToString()));
		}
		return Rolled;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Place Portals

FMapForgePortalSlot::FMapForgePortalSlot()
{
	Kind = MapForgeTags::Portal_Edge;
}

UMapForgeNode_PlacePortals::UMapForgeNode_PlacePortals()
{
	FMapForgePortalSlot& Entry = Slots.AddDefaulted_GetRef();
	Entry.Key = TEXT("Entry");
	Entry.bFarFromOthers = false;

	FMapForgePortalSlot& Exit = Slots.AddDefaulted_GetRef();
	Exit.Key = TEXT("MainExit");
	Exit.TargetPortalKey = TEXT("Entry");

	FMapForgePortalSlot& Side = Slots.AddDefaulted_GetRef();
	Side.Key = TEXT("Side");
	Side.TargetPortalKey = TEXT("Entry");
}

void UMapForgeNode_PlacePortals::GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots) const
{
	for (const FMapForgePortalSlot& Slot : Slots)
	{
		FMapForgePortalSlotInfo& Info = OutSlots.AddDefaulted_GetRef();
		Info.Key = Slot.Key;
		Info.Count = FMath::Max(Slot.Count, 0);
		Info.CountParameter = Slot.CountParameter;
		Info.Kind = Slot.Kind;
		switch (Slot.Placement)
		{
		case EMapForgePortalPlacement::Boundary:
			Info.Placement = TEXT("on the boundary");
			break;
		case EMapForgePortalPlacement::Region:
			Info.Placement = TEXT("in a region");
			break;
		case EMapForgePortalPlacement::Wall:
			Info.Placement = TEXT("against a cave wall in a region");
			break;
		}
		if (Slot.Placement != EMapForgePortalPlacement::Boundary && !Slot.RegionTags.IsEmpty())
		{
			Info.Placement += FString::Printf(TEXT(" tagged %s"), *Slot.RegionTags.ToStringSimple());
		}
		if (Slot.bFarFromOthers)
		{
			Info.Placement += TEXT(", far from earlier portals");
		}
		Info.SourceNode = GetNodeGuid();
		Info.SourceNodeTitle = GetNodeTitle();
	}
}

void UMapForgeNode_PlacePortals::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions, /*bOptional*/ true);
	Pins.AddOutput(TEXT("Portals"), EMapForgeDataType::Portals);
}

EMapForgeNodeResult UMapForgeNode_PlacePortals::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	const TSharedPtr<const FMapForgeRegionsData> Regions = Ctx.GetInput<FMapForgeRegionsData>(TEXT("Regions"));
	if (!Domain || !Domain->Bounds.bIsValid)
	{
		Ctx.Error(TEXT("Missing or empty Domain."));
		return EMapForgeNodeResult::Error;
	}

	const double Spacing = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinSpacing), MinSpacing);
	const double Inset = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, BoundaryInset), BoundaryInset);
	const int32 NumCandidates = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Candidates), Candidates), 1, 256);

	const TArray<FVector2D> Outline = TopologyNodes::GetOutline(*Domain);
	const FVector2D Center = Geometry::Centroid(Outline);
	TArray<double> Cumulative = { 0.0 };
	for (int32 I = 0; I < Outline.Num(); ++I)
	{
		Cumulative.Add(Cumulative.Last() + FVector2D::Distance(Outline[I], Outline[(I + 1) % Outline.Num()]));
	}
	const double Perimeter = Cumulative.Last();

	FRandomStream& Random = Ctx.GetRandom();
	TSharedRef<FMapForgePortalsData> Out = MakeShared<FMapForgePortalsData>();
	TArray<FMapPortal>& Portals = Out->Portals;

	struct FCandidate
	{
		FVector2D Pos;
		FVector2D Facing;
	};

	auto BoundaryCandidate = [&](FCandidate& OutCandidate)
	{
		const double S = Random.GetFraction() * Perimeter;
		const int32 Segment = FMath::Clamp(Algo::UpperBound(Cumulative, S) - 1, 0, Outline.Num() - 1);
		const double Len = Cumulative[Segment + 1] - Cumulative[Segment];
		const double T = Len > 0.0 ? (S - Cumulative[Segment]) / Len : 0.0;
		const FVector2D OnEdge = FMath::Lerp(Outline[Segment], Outline[(Segment + 1) % Outline.Num()], T);
		const FVector2D Inward = (Center - OnEdge).GetSafeNormal();
		OutCandidate.Pos = OnEdge + Inward * Inset;
		OutCandidate.Facing = Inward;
		return Domain->IsInside(OutCandidate.Pos);
	};

	for (int32 SlotIndex = 0; SlotIndex < Slots.Num(); ++SlotIndex)
	{
		const FMapForgePortalSlot& Slot = Slots[SlotIndex];
		const int32 Count = TopologyNodes::ResolveCount(Ctx, Slot.CountParameter, Slot.Count, Slot.Count, Random);

		TArray<int32> AllowedRegions;
		if (Slot.Placement == EMapForgePortalPlacement::Wall && !Domain->HasWalls())
		{
			Ctx.Error(FString::Printf(TEXT("Slot '%s' uses Wall placement but the Domain has no cave walls (connect Cave Chambers or Tunnels)."), *Slot.Key.ToString()));
			return EMapForgeNodeResult::Error;
		}
		if (Slot.Placement == EMapForgePortalPlacement::Region || Slot.Placement == EMapForgePortalPlacement::Wall)
		{
			if (!Regions)
			{
				Ctx.Error(FString::Printf(TEXT("Slot '%s' uses Region placement but Regions is not connected."), *Slot.Key.ToString()));
				return EMapForgeNodeResult::Error;
			}
			for (int32 R = 0; R < Regions->Regions.Num(); ++R)
			{
				const FMapRegion& Region = Regions->Regions[R];
				/**
				 * Region placement skips regions centred outside the playable area (the rim).
				 * Cave chamber cells are centred anywhere, often in rock: Wall placement checks each candidate instead.
				 */
				const bool bUsable = Slot.Placement == EMapForgePortalPlacement::Wall || Domain->IsInside(Geometry::Centroid(Region.Polygon));
				if (bUsable && NodeUtil::PassesTagFilter(Region.Tags, Slot.RegionTags, FGameplayTagContainer()))
				{
					AllowedRegions.Add(R);
				}
			}
			if (AllowedRegions.IsEmpty() && Count > 0)
			{
				Ctx.Warning(FString::Printf(TEXT("Slot '%s': no region matches its RegionTags."), *Slot.Key.ToString()));
				return EMapForgeNodeResult::Fail;
			}
		}

		for (int32 Instance = 0; Instance < Count; ++Instance)
		{
			bool bHave = false;
			double BestScore = -1.0;
			FCandidate Best;
			for (int32 C = 0; C < NumCandidates; ++C)
			{
				FCandidate Candidate;
				if (Slot.Placement == EMapForgePortalPlacement::Boundary)
				{
					if (!BoundaryCandidate(Candidate))
					{
						continue;
					}
				}
				else
				{
					const FMapRegion& Region = Regions->Regions[AllowedRegions[Random.RandHelper(AllowedRegions.Num())]];
					Candidate.Pos = NodeUtil::RandomPointInPolygon(Region.Polygon, Random);
					Candidate.Facing = (Center - Candidate.Pos).GetSafeNormal();
					if (Slot.Placement == EMapForgePortalPlacement::Wall)
					{
						// Slide towards the nearest wall until it is Inset away, then face into the open.
						for (int32 Step = 0; Step < 4; ++Step)
						{
							const FVector2D Away = Domain->GetWallNormal(Candidate.Pos);
							if (Away.IsZero())
							{
								break;
							}
							Candidate.Pos -= Away * (Domain->GetWallDistance(Candidate.Pos) - Inset);
						}
						Candidate.Facing = Domain->GetWallNormal(Candidate.Pos);
						if (Candidate.Facing.IsZero() || FMath::Abs(Domain->GetWallDistance(Candidate.Pos) - Inset) > FMath::Max(Inset * 0.25, 50.0))
						{
							continue;
						}
					}
					if (!Domain->IsInside(Candidate.Pos) || (Domain->HasWalls() && Domain->GetClearance(Candidate.Pos) < Inset * 0.75))
					{
						continue;
					}
				}

				double MinDist = UE_BIG_NUMBER;
				for (const FMapPortal& Placed : Portals)
				{
					MinDist = FMath::Min(MinDist, FVector2D::Distance(NodeUtil::Pos2D(Placed.Transform), Candidate.Pos));
				}
				if (MinDist < Spacing)
				{
					continue;
				}
				const double Score = Slot.bFarFromOthers ? MinDist : 0.0;
				if (!bHave || Score > BestScore)
				{
					bHave = true;
					BestScore = Score;
					Best = Candidate;
					if (!Slot.bFarFromOthers)
					{
						break;
					}
				}
			}

			if (!bHave)
			{
				Ctx.Warning(FString::Printf(TEXT("Could not place portal '%s' %d with %.0f cm spacing."), *Slot.Key.ToString(), Instance, Spacing));
				return EMapForgeNodeResult::Fail;
			}

			FMapPortal& Portal = Portals.AddDefaulted_GetRef();
			Portal.Id = Ctx.MakeId(Portals.Num() - 1);
			Portal.Key = Count > 1 ? FName(*FString::Printf(TEXT("%s%d"), *Slot.Key.ToString(), Instance)) : Slot.Key;
			Portal.Kind = Slot.Kind;
			Portal.Transform = NodeUtil::MakePlanarTransform(Best.Pos, Best.Facing);
			Portal.Link.TargetPortalKey = Slot.TargetPortalKey;
		}
	}

	Ctx.SetOutput(TEXT("Portals"), Out);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Place POIs

FMapForgePOIRule::FMapForgePOIRule()
{
	ExcludedRegionTags.AddTag(MapForgeTags::Region_Rim);
}

void UMapForgeNode_PlacePOIs::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions, true);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, true);
	Pins.AddOutput(TEXT("POIs"), EMapForgeDataType::POIs);
}

EMapForgeNodeResult UMapForgeNode_PlacePOIs::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	const TSharedPtr<const FMapForgeRegionsData> Regions = Ctx.GetInput<FMapForgeRegionsData>(TEXT("Regions"));
	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	if (!Domain || !Domain->Bounds.bIsValid)
	{
		Ctx.Error(TEXT("Missing or empty Domain."));
		return EMapForgeNodeResult::Error;
	}

	const int32 Tries = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CandidatesPerPOI), CandidatesPerPOI), 1, 4096);
	const TArray<FVector2D> Outline = TopologyNodes::GetOutline(*Domain);
	const bool bHasEdge = Domain->Boundary.Num() >= 3 || Domain->HasWalls();

	TOptional<FVector2D> Entry;
	double MaxEntryDist = 1.0;
	if (Portals)
	{
		if (const FMapPortal* P = NodeUtil::FindPortal(Portals->Portals, EntryKey))
		{
			Entry = NodeUtil::Pos2D(P->Transform);
			for (const FVector2D& V : Outline)
			{
				MaxEntryDist = FMath::Max(MaxEntryDist, FVector2D::Distance(V, *Entry));
			}
		}
	}

	TOptional<NodeUtil::FRegionLookup> Lookup;
	if (Regions)
	{
		Lookup.Emplace(Regions->Regions);
	}

	FRandomStream& Random = Ctx.GetRandom();
	TSharedRef<FMapForgePOIsData> Out = MakeShared<FMapForgePOIsData>();
	const FBox2D Bounds = Domain->Bounds;
	const FVector2D Extent = Bounds.GetSize();

	for (int32 RuleIndex = 0; RuleIndex < Rules.Num(); ++RuleIndex)
	{
		const FMapForgePOIRule& Rule = Rules[RuleIndex];
		const int32 Wanted = TopologyNodes::ResolveCount(Ctx, Rule.CountParameter, Rule.CountMin, Rule.CountMax, Random);
		const int32 Required = Rule.CountParameter.IsNone() ? Rule.CountMin : Wanted;
		const double R = Rule.FootprintRadius;
		const bool bBandActive = Entry.IsSet() && (Rule.EntryBandMin > 0.f || Rule.EntryBandMax < 1.f);
		if (!Entry && (Rule.EntryBandMin > 0.f || Rule.EntryBandMax < 1.f))
		{
			Ctx.Warning(FString::Printf(TEXT("Rule %d (%s): entry band ignored, no entry portal '%s'."), RuleIndex, *Rule.Type.ToString(), *EntryKey.ToString()));
		}

		int32 Placed = 0;
		for (int32 K = 0; K < Wanted; ++K)
		{
			bool bFound = false;
			FVector2D Pos = FVector2D::ZeroVector;
			for (int32 Try = 0; Try < Tries && !bFound; ++Try)
			{
				Pos = FVector2D(Bounds.Min.X + Random.GetFraction() * Extent.X, Bounds.Min.Y + Random.GetFraction() * Extent.Y);
				if (!Domain->IsInside(Pos))
				{
					continue;
				}
				if (bHasEdge && Domain->GetClearance(Pos) < R + Rule.BoundaryMargin)
				{
					continue;
				}
				if (bBandActive)
				{
					const double F = FVector2D::Distance(Pos, *Entry) / MaxEntryDist;
					if (F < Rule.EntryBandMin || F > Rule.EntryBandMax)
					{
						continue;
					}
				}
				if (Lookup)
				{
					const FMapRegion* Region = Lookup->FindRegion(Pos);
					if (!Region || !NodeUtil::PassesTagFilter(Region->Tags, Rule.AllowedRegionTags, Rule.ExcludedRegionTags))
					{
						continue;
					}
				}
				const bool bNearPOI = Out->POIs.ContainsByPredicate([&](const FMapPOI& Other)
				{
					return FVector2D::Distance(NodeUtil::Pos2D(Other.Transform), Pos) - R - Other.Footprint.Radius < Rule.MinSpacing;
				});
				if (bNearPOI)
				{
					continue;
				}
				const bool bNearPortal = Portals && Portals->Portals.ContainsByPredicate([&](const FMapPortal& Portal)
				{
					return FVector2D::Distance(NodeUtil::Pos2D(Portal.Transform), Pos) - R < Rule.MinDistanceFromPortals;
				});
				if (bNearPortal)
				{
					continue;
				}
				bFound = true;
			}
			if (!bFound)
			{
				break;
			}

			const int32 Index = Out->POIs.Num();
			FMapPOI& POI = Out->POIs.AddDefaulted_GetRef();
			POI.Id = Ctx.MakeId(Index);
			POI.Type = Rule.Type;
			const double Yaw = Random.GetFraction() * 360.0;
			POI.Transform = FTransform(FRotator(0.0, Yaw, 0.0), FVector(Pos.X, Pos.Y, 0.0));
			POI.Footprint.Shape = EMapFootprintShape::Circle;
			POI.Footprint.Radius = float(R);
			if (Rule.ContentPool.Num() > 0)
			{
				POI.Content = Rule.ContentPool[Random.RandHelper(Rule.ContentPool.Num())];
			}
			else
			{
				POI.Content.ThemeKey = Rule.ContentTag.IsValid() ? Rule.ContentTag : Rule.Type;
			}
			Out->PendingAnchors.Add(Rule.Anchors);
			FMapForgeRoadside& Roadside = Out->Roadsides.AddDefaulted_GetRef();
			Roadside.bBesideRoad = Rule.bBesideRoad;
			Roadside.GapMin = FMath::Max(Rule.RoadGapMin, 0.f);
			Roadside.GapMax = FMath::Max(Rule.RoadGapMax, Roadside.GapMin);
			++Placed;
		}

		if (Placed < Required)
		{
			Ctx.Warning(FString::Printf(TEXT("Rule %d (%s): placed %d of at least %d."), RuleIndex, *Rule.Type.ToString(), Placed, Required));
		}
	}

	Ctx.SetOutput(TEXT("POIs"), Out);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Connect

UMapForgeNode_Connect::UMapForgeNode_Connect()
{
	MainRouteKeys = { TEXT("Entry"), TEXT("MainExit") };
	MainEdgeType = MapForgeTags::Path_Road;
	BranchEdgeType = MapForgeTags::Path_Trail;
}

void UMapForgeNode_Connect::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, true);
	Pins.AddOutput(TEXT("Graph"), EMapForgeDataType::Graph);
}

EMapForgeNodeResult UMapForgeNode_Connect::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	const TSharedPtr<const FMapForgePOIsData> POIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	if (!Portals)
	{
		Ctx.Error(TEXT("Missing Portals."));
		return EMapForgeNodeResult::Error;
	}

	const int32 NumLoops = FMath::Max(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, LoopEdges), LoopEdges), 0);
	const double MaxLen = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaxEdgeLength), MaxEdgeLength);
	const double Detour = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, LoopMinDetour), LoopMinDetour), 1.0);

	TSharedRef<FMapForgeGraphData> Out = MakeShared<FMapForgeGraphData>();
	TArray<FMapForgeGraphData::FNode>& Nodes = Out->Nodes;
	for (const FMapPortal& Portal : Portals->Portals)
	{
		FMapForgeGraphData::FNode& N = Nodes.AddDefaulted_GetRef();
		N.Id = Portal.Id;
		N.Position = NodeUtil::Pos2D(Portal.Transform);
		N.bIsPortal = true;
		N.PortalKey = Portal.Key;
	}
	if (POIs)
	{
		for (int32 PoiIndex = 0; PoiIndex < POIs->POIs.Num(); ++PoiIndex)
		{
			const FMapPOI& POI = POIs->POIs[PoiIndex];
			FMapForgeGraphData::FNode& N = Nodes.AddDefaulted_GetRef();
			if (POIs->Roadsides.IsValidIndex(PoiIndex))
			{
				N.Roadside = POIs->Roadsides[PoiIndex];
				N.SpurType = BranchEdgeType;
			}
			N.Id = POI.Id;
			N.Position = NodeUtil::Pos2D(POI.Transform);
			N.Radius = float(NodeUtil::FootprintRadius(POI.Footprint));
		}
	}

	const int32 Num = Nodes.Num();
	if (Num < 2)
	{
		Ctx.Warning(TEXT("Fewer than 2 portals/POIs: no edges."));
		Ctx.SetOutput(TEXT("Graph"), Out);
		return EMapForgeNodeResult::Success;
	}

	auto Dist = [&](int32 A, int32 B) { return FVector2D::Distance(Nodes[A].Position, Nodes[B].Position); };

	// Prim's MST, lowest index on ties.
	TArray<bool> InTree;
	InTree.SetNumZeroed(Num);
	TArray<double> BestDist;
	BestDist.Init(TNumericLimits<double>::Max(), Num);
	TArray<int32> BestParent;
	BestParent.Init(INDEX_NONE, Num);
	TArray<TPair<int32, int32>> TreeEdges;
	BestDist[0] = 0.0;
	for (int32 Step = 0; Step < Num; ++Step)
	{
		int32 Next = INDEX_NONE;
		for (int32 I = 0; I < Num; ++I)
		{
			if (!InTree[I] && (Next == INDEX_NONE || BestDist[I] < BestDist[Next]))
			{
				Next = I;
			}
		}
		InTree[Next] = true;
		if (BestParent[Next] != INDEX_NONE)
		{
			TreeEdges.Emplace(BestParent[Next], Next);
		}
		for (int32 I = 0; I < Num; ++I)
		{
			if (!InTree[I] && Dist(Next, I) < BestDist[I])
			{
				BestDist[I] = Dist(Next, I);
				BestParent[I] = Next;
			}
		}
	}

	TArray<TArray<int32>> Adjacent;
	Adjacent.SetNum(Num);
	TArray<TPair<int32, int32>> AllEdges;
	auto AddEdge = [&](int32 A, int32 B)
	{
		Adjacent[A].Add(B);
		Adjacent[B].Add(A);
		AllEdges.Emplace(A, B);
	};
	for (const TPair<int32, int32>& E : TreeEdges)
	{
		if (Dist(E.Key, E.Value) > MaxLen)
		{
			Ctx.Warning(FString::Printf(TEXT("Tree edge of %.0f cm exceeds MaxEdgeLength (kept for connectivity)."), Dist(E.Key, E.Value)));
		}
		AddEdge(E.Key, E.Value);
	}

	// Main route: tree path between consecutive main route keys.
	TSet<uint64> MainEdges;
	auto EdgeKey = [](int32 A, int32 B) { return (uint64(FMath::Min(A, B)) << 32) | uint64(FMath::Max(A, B)); };
	TArray<int32> RouteNodes;
	for (const FName Key : MainRouteKeys)
	{
		const int32 Index = Nodes.IndexOfByPredicate([Key](const FMapForgeGraphData::FNode& N) { return N.bIsPortal && N.PortalKey == Key; });
		if (Index != INDEX_NONE)
		{
			RouteNodes.Add(Index);
		}
	}
	for (int32 R = 0; R + 1 < RouteNodes.Num(); ++R)
	{
		// BFS in the tree (unique path).
		TArray<int32> Prev;
		Prev.Init(INDEX_NONE, Num);
		TArray<int32> Queue = { RouteNodes[R] };
		Prev[RouteNodes[R]] = RouteNodes[R];
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			for (const int32 N : Adjacent[Queue[Head]])
			{
				if (Prev[N] == INDEX_NONE)
				{
					Prev[N] = Queue[Head];
					Queue.Add(N);
				}
			}
		}
		for (int32 N = RouteNodes[R + 1]; N != RouteNodes[R] && Prev[N] != INDEX_NONE; N = Prev[N])
		{
			MainEdges.Add(EdgeKey(N, Prev[N]));
		}
	}

	// Loop edges: shortest candidates first, only where they shortcut a long detour.
	TArray<TPair<double, TPair<int32, int32>>> Candidates;
	for (int32 A = 0; A < Num; ++A)
	{
		for (int32 B = A + 1; B < Num; ++B)
		{
			if (!Adjacent[A].Contains(B) && Dist(A, B) <= MaxLen)
			{
				Candidates.Emplace(Dist(A, B), TPair<int32, int32>(A, B));
			}
		}
	}
	Candidates.Sort([](const auto& X, const auto& Y)
	{
		if (X.Key != Y.Key) { return X.Key < Y.Key; }
		return X.Value.Key != Y.Value.Key ? X.Value.Key < Y.Value.Key : X.Value.Value < Y.Value.Value;
	});

	auto GraphDistance = [&](int32 From, int32 To)
	{
		TArray<double> D;
		D.Init(TNumericLimits<double>::Max(), Num);
		TArray<bool> Done;
		Done.SetNumZeroed(Num);
		D[From] = 0.0;
		for (int32 Step = 0; Step < Num; ++Step)
		{
			int32 U = INDEX_NONE;
			for (int32 I = 0; I < Num; ++I)
			{
				if (!Done[I] && D[I] < TNumericLimits<double>::Max() && (U == INDEX_NONE || D[I] < D[U])) { U = I; }
			}
			if (U == INDEX_NONE || U == To) { break; }
			Done[U] = true;
			for (const int32 V : Adjacent[U])
			{
				D[V] = FMath::Min(D[V], D[U] + Dist(U, V));
			}
		}
		return D[To];
	};

	int32 Added = 0;
	TSet<uint64> LoopEdgeKeys;
	for (const auto& C : Candidates)
	{
		if (Added >= NumLoops)
		{
			break;
		}
		const int32 A = C.Value.Key;
		const int32 B = C.Value.Value;
		if (GraphDistance(A, B) >= Detour * C.Key)
		{
			AddEdge(A, B);
			LoopEdgeKeys.Add(EdgeKey(A, B));
			++Added;
		}
	}
	if (Added < NumLoops)
	{
		Ctx.Info(FString::Printf(TEXT("Added %d of %d loop edges (no other candidates within MaxEdgeLength / LoopMinDetour)."), Added, NumLoops));
	}

	for (const TPair<int32, int32>& E : AllEdges)
	{
		FMapForgeGraphData::FEdge& Edge = Out->Edges.AddDefaulted_GetRef();
		Edge.From = Nodes[E.Key].Id;
		Edge.To = Nodes[E.Value].Id;
		Edge.Type = MainEdges.Contains(EdgeKey(E.Key, E.Value)) ? MainEdgeType : BranchEdgeType;

		FMapForgeDebugShape Shape;
		Shape.Type = EMapForgeDebugShapeType::Polyline;
		Shape.Category = TEXT("Graph");
		Shape.Points = { Nodes[E.Key].Position, Nodes[E.Value].Position };
		Shape.Color = MainEdges.Contains(EdgeKey(E.Key, E.Value)) ? FLinearColor(1.f, 0.5f, 0.1f)
			: (LoopEdgeKeys.Contains(EdgeKey(E.Key, E.Value)) ? FLinearColor(0.9f, 0.2f, 0.9f) : FLinearColor(0.9f, 0.9f, 0.3f));
		Ctx.AddDebugShape(MoveTemp(Shape));
	}

	Ctx.SetOutput(TEXT("Graph"), Out);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Assign Area Level

void UMapForgeNode_AssignAreaLevel::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals);
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions, true);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, true);
	Pins.AddInput(TEXT("Anchors"), EMapForgeDataType::Anchors, true);
	Pins.AddOutput(TEXT("Regions"), EMapForgeDataType::Regions);
	Pins.AddOutput(TEXT("POIs"), EMapForgeDataType::POIs);
	Pins.AddOutput(TEXT("Anchors"), EMapForgeDataType::Anchors);
}

EMapForgeNodeResult UMapForgeNode_AssignAreaLevel::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	const TSharedPtr<const FMapForgeRegionsData> InRegions = Ctx.GetInput<FMapForgeRegionsData>(TEXT("Regions"));
	const TSharedPtr<const FMapForgePOIsData> InPOIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	const TSharedPtr<const FMapForgeAnchorsData> InAnchors = Ctx.GetInput<FMapForgeAnchorsData>(TEXT("Anchors"));
	if (!Portals)
	{
		Ctx.Error(TEXT("Missing Portals."));
		return EMapForgeNodeResult::Error;
	}

	const int32 Base = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, BaseLevel), BaseLevel);
	const int32 Span = FMath::Max(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, LevelSpan), LevelSpan), 0);

	TSharedRef<FMapForgeRegionsData> Regions = InRegions ? MakeShared<FMapForgeRegionsData>(*InRegions) : MakeShared<FMapForgeRegionsData>();
	TSharedRef<FMapForgePOIsData> POIs = InPOIs ? MakeShared<FMapForgePOIsData>(*InPOIs) : MakeShared<FMapForgePOIsData>();
	TSharedRef<FMapForgeAnchorsData> Anchors = InAnchors ? MakeShared<FMapForgeAnchorsData>(*InAnchors) : MakeShared<FMapForgeAnchorsData>();

	const FMapPortal* Entry = NodeUtil::FindPortal(Portals->Portals, EntryKey);
	const FMapPortal* Exit = NodeUtil::FindPortal(Portals->Portals, ExitKey);
	if (!Entry)
	{
		Ctx.Warning(FString::Printf(TEXT("No entry portal '%s': everything gets BaseLevel."), *EntryKey.ToString()));
	}

	TArray<FVector2D> RegionCentroids;
	for (const FMapRegion& R : Regions->Regions) { RegionCentroids.Add(Geometry::Centroid(R.Polygon)); }

	const FVector2D EntryPos = Entry ? NodeUtil::Pos2D(Entry->Transform) : FVector2D::ZeroVector;
	double FarDist = 1.0;
	if (Entry && !Exit)
	{
		for (const FVector2D& C : RegionCentroids) { FarDist = FMath::Max(FarDist, FVector2D::Distance(C, EntryPos)); }
		for (const FMapPOI& P : POIs->POIs) { FarDist = FMath::Max(FarDist, FVector2D::Distance(NodeUtil::Pos2D(P.Transform), EntryPos)); }
		for (const FMapAnchor& A : Anchors->Anchors) { FarDist = FMath::Max(FarDist, FVector2D::Distance(NodeUtil::Pos2D(A.Transform), EntryPos)); }
	}

	auto LevelAt = [&](const FVector2D& P)
	{
		if (!Entry)
		{
			return Base;
		}
		const double DE = FVector2D::Distance(P, EntryPos);
		double T;
		if (Exit)
		{
			const double DX = FVector2D::Distance(P, NodeUtil::Pos2D(Exit->Transform));
			T = DE + DX > 0.0 ? DE / (DE + DX) : 0.0;
		}
		else
		{
			T = DE / FarDist;
		}
		return Base + FMath::Min(FMath::FloorToInt32(FMath::Clamp(T, 0.0, 1.0) * (Span + 1)), Span);
	};

	for (int32 I = 0; I < Regions->Regions.Num(); ++I) { Regions->Regions[I].AreaLevel = LevelAt(RegionCentroids[I]); }
	for (FMapPOI& P : POIs->POIs) { P.AreaLevel = LevelAt(NodeUtil::Pos2D(P.Transform)); }
	for (FMapAnchor& A : Anchors->Anchors) { A.AreaLevel = LevelAt(NodeUtil::Pos2D(A.Transform)); }

	Ctx.SetOutput(TEXT("Regions"), Regions);
	Ctx.SetOutput(TEXT("POIs"), POIs);
	Ctx.SetOutput(TEXT("Anchors"), Anchors);
	return EMapForgeNodeResult::Success;
}
