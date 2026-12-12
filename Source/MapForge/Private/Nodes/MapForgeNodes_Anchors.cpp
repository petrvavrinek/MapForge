#include "Nodes/MapForgeNodes_Anchors.h"

#include "Graph/MapForgeNodeContext.h"
#include "MapForgeGameplayTags.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"

// ---------------------------------------------------------------------------------------------------------------------
// Scatter Anchors

UMapForgeNode_ScatterAnchors::UMapForgeNode_ScatterAnchors()
{
	Tag = MapForgeTags::Anchor_EnemyCamp;
	ExcludedRegionTags.AddTag(MapForgeTags::Region_Rim);
}

void UMapForgeNode_ScatterAnchors::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, /*bOptional*/ true);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, true);
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths, true, /*bMulti*/ true);
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions, true);
	Pins.AddInput(TEXT("Density"), EMapForgeDataType::Mask, true);
	Pins.AddOutput(TEXT("Anchors"), EMapForgeDataType::Anchors);
}

EMapForgeNodeResult UMapForgeNode_ScatterAnchors::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!Domain || !Domain->Bounds.bIsValid)
	{
		Ctx.Error(TEXT("Missing or empty Domain."));
		return EMapForgeNodeResult::Error;
	}
	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	const TSharedPtr<const FMapForgePOIsData> POIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	const TSharedPtr<const FMapForgeRegionsData> Regions = Ctx.GetInput<FMapForgeRegionsData>(TEXT("Regions"));
	const TSharedPtr<const FMapForgeMaskData> Density = Ctx.GetInput<FMapForgeMaskData>(TEXT("Density"));
	const TArray<TSharedRef<const FMapForgePathsData>> PathInputs = Ctx.GetInputs<FMapForgePathsData>(TEXT("Paths"));

	const float Rad = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Radius), Radius);
	const double Spacing = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinSpacing), MinSpacing);
	const double PortalGap = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinDistanceFromPortals), MinDistanceFromPortals);
	const double EntryGap = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinDistanceFromEntry), MinDistanceFromEntry);
	const double POIGap = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinDistanceFromPOIs), MinDistanceFromPOIs);
	const double PathGap = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinDistanceFromPaths), MinDistanceFromPaths);
	const double PathPref = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, PreferredPathDistance), PreferredPathDistance);
	const double Margin = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, BoundaryMargin), BoundaryMargin);
	const double RegionPref = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, RegionPreference), RegionPreference);
	const int32 NumCandidates = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CandidatesPerAnchor), CandidatesPerAnchor), 1, 512);

	int32 Wanted = FMath::Max(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Count), Count), 0);
	const double PerKm2 = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, DensityPerKm2), DensityPerKm2);
	if (PerKm2 > 0.0)
	{
		const double AreaCm2 = Domain->GetPlayableArea();
		Wanted = FMath::RoundToInt32(PerKm2 * AreaCm2 / 1e10);
	}

	TArray<NodeUtil::FPathShape> PathShapes;
	for (const TSharedRef<const FMapForgePathsData>& In : PathInputs)
	{
		for (const FMapPath& P : In->Paths) { PathShapes.Add(NodeUtil::MakePathShape(P)); }
	}
	TOptional<NodeUtil::FRegionLookup> Lookup;
	if (Regions)
	{
		Lookup.Emplace(Regions->Regions);
	}
	const FMapPortal* Entry = Portals ? NodeUtil::FindPortal(Portals->Portals, EntryKey) : nullptr;
	const bool bHasEdge = Domain->Boundary.Num() >= 3 || Domain->HasWalls();

	FRandomStream& Random = Ctx.GetRandom();
	TSharedRef<FMapForgeAnchorsData> Out = MakeShared<FMapForgeAnchorsData>();
	const FBox2D Bounds = Domain->Bounds;
	const FVector2D Extent = Bounds.GetSize();

	for (int32 K = 0; K < Wanted; ++K)
	{
		bool bFound = false;
		double BestScore = -UE_BIG_NUMBER;
		FVector2D BestPos = FVector2D::ZeroVector;
		int32 BestLevel = 0;
		// Several rounds of candidates so a crowded map still finds the rare valid spots.
		for (int32 Round = 0; Round < 4 && !bFound; ++Round)
		{
			for (int32 C = 0; C < NumCandidates; ++C)
			{
				const FVector2D P(Bounds.Min.X + Random.GetFraction() * Extent.X, Bounds.Min.Y + Random.GetFraction() * Extent.Y);
				const double Jitter = Random.GetFraction() * 0.25; // Always drawn: keeps the stream independent of rejections.
				if (!Domain->IsInside(P) || (bHasEdge && Domain->GetClearance(P) < Margin))
				{
					continue;
				}
				if (Out->Anchors.ContainsByPredicate([&](const FMapAnchor& A) { return FVector2D::DistSquared(NodeUtil::Pos2D(A.Transform), P) < Spacing * Spacing; }))
				{
					continue;
				}
				if (Portals && Portals->Portals.ContainsByPredicate([&](const FMapPortal& Pt) { return FVector2D::DistSquared(NodeUtil::Pos2D(Pt.Transform), P) < PortalGap * PortalGap; }))
				{
					continue;
				}
				if (Entry && FVector2D::DistSquared(NodeUtil::Pos2D(Entry->Transform), P) < EntryGap * EntryGap)
				{
					continue;
				}
				if (POIs && POIs->POIs.ContainsByPredicate([&](const FMapPOI& POI) { return NodeUtil::DistanceToFootprint(POI, P) < POIGap; }))
				{
					continue;
				}
				const double PathDist = PathShapes.Num() > 0 ? NodeUtil::DistanceToPathEdges(PathShapes, P) : UE_BIG_NUMBER;
				if (PathDist < PathGap + Rad)
				{
					continue;
				}

				const FMapRegion* Region = Lookup ? Lookup->FindRegion(P) : nullptr;
				if (Region && !NodeUtil::PassesTagFilter(Region->Tags, FGameplayTagContainer(), ExcludedRegionTags))
				{
					continue;
				}

				double Score = Jitter;
				if (Region && !PreferredRegionTags.IsEmpty() && Region->Tags.HasAny(PreferredRegionTags))
				{
					Score += RegionPref;
				}
				if (PathPref > 0.0)
				{
					Score += FMath::Min(PathDist, PathPref) / PathPref;
				}
				if (Density)
				{
					Score += Density->Mask.Sample(P);
				}
				if (Score > BestScore)
				{
					BestScore = Score;
					BestPos = P;
					BestLevel = Region ? Region->AreaLevel : 0;
					bFound = true;
				}
			}
		}
		if (!bFound)
		{
			break;
		}

		FMapAnchor& Anchor = Out->Anchors.AddDefaulted_GetRef();
		Anchor.Id = Ctx.MakeId(Out->Anchors.Num() - 1);
		Anchor.Tag = Tag;
		const double Yaw = Random.GetFraction() * UE_DOUBLE_TWO_PI;
		Anchor.Transform = NodeUtil::MakePlanarTransform(BestPos, FVector2D(FMath::Cos(Yaw), FMath::Sin(Yaw)));
		Anchor.Radius = Rad;
		Anchor.AreaLevel = BestLevel;
	}

	if (Out->Anchors.Num() < Wanted)
	{
		Ctx.Warning(FString::Printf(TEXT("Placed %d of %d %s anchors."), Out->Anchors.Num(), Wanted, *Tag.ToString()));
	}
	Ctx.SetOutput(TEXT("Anchors"), Out);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// POI Anchors

void UMapForgeNode_POIAnchors::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs);
	Pins.AddOutput(TEXT("POIs"), EMapForgeDataType::POIs);
	Pins.AddOutput(TEXT("Anchors"), EMapForgeDataType::Anchors);
}

EMapForgeNodeResult UMapForgeNode_POIAnchors::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePOIsData> In = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing POIs."));
		return EMapForgeNodeResult::Error;
	}

	TSharedRef<FMapForgePOIsData> POIs = MakeShared<FMapForgePOIsData>(*In);
	POIs->PendingAnchors.Reset(); // Consumed here.
	TSharedRef<FMapForgeAnchorsData> Anchors = MakeShared<FMapForgeAnchorsData>();

	for (int32 I = 0; I < POIs->POIs.Num() && I < In->PendingAnchors.Num(); ++I)
	{
		FMapPOI& POI = POIs->POIs[I];
		for (const FMapForgePOIAnchorSpec& Spec : In->PendingAnchors[I])
		{
			if (!Spec.Tag.IsValid())
			{
				continue;
			}
			FMapAnchor& Anchor = Anchors->Anchors.AddDefaulted_GetRef();
			Anchor.Id = Ctx.MakeId(Anchors->Anchors.Num() - 1);
			Anchor.Tag = Spec.Tag;
			const FVector Local(Spec.LocalOffset.X, Spec.LocalOffset.Y, 0.0);
			Anchor.Transform = FTransform(POI.Transform.GetRotation(), POI.Transform.TransformPosition(Local));
			Anchor.Radius = Spec.Radius >= 0.f ? Spec.Radius : float(NodeUtil::FootprintRadius(POI.Footprint));
			Anchor.AreaLevel = POI.AreaLevel;
			POI.Anchors.Add(Anchor.Id);
		}
	}

	Ctx.SetOutput(TEXT("POIs"), POIs);
	Ctx.SetOutput(TEXT("Anchors"), Anchors);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Player Start / Portal Arrival

void UMapForgeNode_PlayerStart::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals);
	// Optional: keeps arrivals and player starts off cave walls and the boundary.
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain, /*bOptional*/ true);
	Pins.AddOutput(TEXT("Anchors"), EMapForgeDataType::Anchors);
}

EMapForgeNodeResult UMapForgeNode_PlayerStart::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!Portals)
	{
		Ctx.Error(TEXT("Missing Portals."));
		return EMapForgeNodeResult::Error;
	}
	const double Dist = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, ArrivalDistance), ArrivalDistance);
	const float Rad = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, ArrivalRadius), ArrivalRadius);
	const int32 NumStarts = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, PlayerStartCount), PlayerStartCount), 0, 16);
	const double Spacing = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, PlayerStartSpacing), PlayerStartSpacing);

	TSharedRef<FMapForgeAnchorsData> Out = MakeShared<FMapForgeAnchorsData>();
	auto Add = [&](const FGameplayTag& Tag, const FMapPortal& Portal, const FVector2D& Pos, const FVector2D& Facing)
	{
		FMapAnchor& Anchor = Out->Anchors.AddDefaulted_GetRef();
		Anchor.Id = Ctx.MakeId(Out->Anchors.Num() - 1);
		Anchor.Tag = Tag;
		Anchor.Transform = NodeUtil::MakePlanarTransform(Pos, Facing);
		Anchor.Radius = Rad;
		FMapForgePortalAnchorParams Params;
		Params.PortalKey = Portal.Key;
		Params.PortalId = Portal.Id;
		Anchor.Params.InitializeAs<FMapForgePortalAnchorParams>(Params);
	};

	// With a Domain: a spot too close to a wall or the boundary moves towards Safe (in steps) until it has room.
	auto KeepClear = [&](const FVector2D& Wanted, const FVector2D& Safe)
	{
		if (!Domain)
		{
			return Wanted;
		}
		FVector2D Spot = Wanted;
		for (int32 Step = 0; Step < 8 && Domain->GetClearance(Spot) < Rad; ++Step)
		{
			Spot = FMath::Lerp(Spot, Safe, 0.35);
		}
		return Spot;
	};

	bool bHasEntry = false;
	for (const FMapPortal& Portal : Portals->Portals)
	{
		const FVector2D P = NodeUtil::Pos2D(Portal.Transform);
		const FVector2D F = NodeUtil::Forward2D(Portal.Transform);
		const FVector2D Arrival = KeepClear(P + F * Dist, P);
		Add(MapForgeTags::Anchor_PortalArrival, Portal, Arrival, F);

		if (Portal.Key == EntryKey)
		{
			bHasEntry = true;
			const FVector2D Side(-F.Y, F.X);
			for (int32 I = 0; I < NumStarts; ++I)
			{
				const double Offset = (double(I) - 0.5 * double(NumStarts - 1)) * Spacing;
				Add(MapForgeTags::Anchor_PlayerStart, Portal, KeepClear(P + F * (Dist + Spacing) + Side * Offset, Arrival), F);
			}
		}
	}
	if (!bHasEntry && NumStarts > 0)
	{
		Ctx.Warning(FString::Printf(TEXT("No entry portal '%s': no player starts."), *EntryKey.ToString()));
	}

	Ctx.SetOutput(TEXT("Anchors"), Out);
	return EMapForgeNodeResult::Success;
}
