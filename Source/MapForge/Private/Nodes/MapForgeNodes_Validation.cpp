#include "Nodes/MapForgeNodes_Validation.h"

#include "Async/ParallelFor.h"
#include "Graph/MapForgeNodeContext.h"
#include "MapForgeGameplayTags.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgeRaster.h"

// ---------------------------------------------------------------------------------------------------------------------
// Require Reachable

UMapForgeNode_RequireReachable::UMapForgeNode_RequireReachable()
{
	BlockerPathTypes.AddTag(MapForgeTags::Path_River);
	BlockerPathTypes.AddTag(MapForgeTags::Path_Lake);
}

void UMapForgeNode_RequireReachable::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, /*bOptional*/ true);
	Pins.AddInput(TEXT("HeightField"), EMapForgeDataType::HeightField, true);
	Pins.AddInput(TEXT("BlockerMasks"), EMapForgeDataType::Mask, true, /*bMulti*/ true);
	Pins.AddInput(TEXT("BlockerPaths"), EMapForgeDataType::Paths, true, true);
	Pins.AddInput(TEXT("Bridges"), EMapForgeDataType::Anchors, true, true);
	Pins.AddOutput(TEXT("Mask"), EMapForgeDataType::Mask);
}

EMapForgeNodeResult UMapForgeNode_RequireReachable::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	const TSharedPtr<const FMapForgePOIsData> POIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	const TSharedPtr<const FMapForgeHeightFieldData> Height = Ctx.GetInput<FMapForgeHeightFieldData>(TEXT("HeightField"));
	const TArray<TSharedRef<const FMapForgeMaskData>> Masks = Ctx.GetInputs<FMapForgeMaskData>(TEXT("BlockerMasks"));
	if (!Domain || !Domain->Bounds.bIsValid || !Portals)
	{
		Ctx.Error(TEXT("Missing Domain or Portals."));
		return EMapForgeNodeResult::Error;
	}

	const double Cell = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CellSize), CellSize), 25.0);
	const double MaxSlope = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaxWalkableSlope), MaxWalkableSlope);
	const double MaskThreshold = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaskBlockThreshold), MaskBlockThreshold);
	const double Tolerance = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, TargetTolerance), TargetTolerance);
	const bool bPOIs = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, bRequirePOIs), bRequirePOIs);

	const FMapForgeGrid Grid = FMapForgeGrid::FromBounds(Domain->Bounds, Cell);
	TArray<uint8> Walkable;
	Domain->RasterizeInside(Grid, Walkable); // Boundary, and cave walls if the domain has them.

	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			uint8& W = Walkable[Grid.Index(X, Y)];
			if (!W)
			{
				continue;
			}
			const FVector2D P = Grid.Position(X, Y);
			if (Height)
			{
				const FMapHeightField& HF = Height->HeightField;
				const double H = Cell * 0.5;
				const double DX = (HF.SampleHeight(P + FVector2D(H, 0.0)) - HF.SampleHeight(P - FVector2D(H, 0.0))) / (2.0 * H);
				const double DY = (HF.SampleHeight(P + FVector2D(0.0, H)) - HF.SampleHeight(P - FVector2D(0.0, H))) / (2.0 * H);
				if (FMath::Sqrt(DX * DX + DY * DY) > MaxSlope)
				{
					W = 0;
					continue;
				}
			}
			for (const TSharedRef<const FMapForgeMaskData>& Mask : Masks)
			{
				if (Mask->Mask.Sample(P) > MaskThreshold)
				{
					W = 0;
					break;
				}
			}
		}
	});

	// Blocking paths (rivers, lakes), then bridges re-open their crossing.
	TArray<uint8> Blocked;
	Blocked.SetNumZeroed(Grid.Num());
	for (const TSharedRef<const FMapForgePathsData>& In : Ctx.GetInputs<FMapForgePathsData>(TEXT("BlockerPaths")))
	{
		for (const FMapPath& Path : In->Paths)
		{
			if (!NodeUtil::PassesTagFilter(Path.Type, BlockerPathTypes, FGameplayTagContainer()))
			{
				continue;
			}
			const NodeUtil::FPathShape Shape = NodeUtil::MakePathShape(Path);
			if (Path.bClosed)
			{
				Raster::FillPolygon(Grid, Shape.Points, Blocked);
			}
			else
			{
				TArray<float> Half;
				for (const float H : Shape.HalfWidths) { Half.Add(FMath::Max(H, float(Cell))); } // At least 2 cells: no 4-connected leaks.
				Raster::FillPolyline(Grid, Shape.Points, Half, false, Blocked);
			}
		}
	}
	for (int32 I = 0; I < Grid.Num(); ++I)
	{
		if (Blocked[I]) { Walkable[I] = 0; }
	}
	for (const TSharedRef<const FMapForgeAnchorsData>& In : Ctx.GetInputs<FMapForgeAnchorsData>(TEXT("Bridges")))
	{
		for (const FMapAnchor& Bridge : In->Anchors)
		{
			Raster::FillCircle(Grid, NodeUtil::Pos2D(Bridge.Transform), Bridge.Radius + Cell, Walkable);
		}
	}

	// 4-connected flood from the entry.
	const FMapPortal* Entry = NodeUtil::FindPortal(Portals->Portals, EntryKey);
	if (!Entry)
	{
		Ctx.Warning(FString::Printf(TEXT("No entry portal '%s'."), *EntryKey.ToString()));
		return EMapForgeNodeResult::Fail;
	}

	TArray<uint8> Reached;
	Reached.SetNumZeroed(Grid.Num());
	auto NearestWalkable = [&](const FVector2D& P, double Radius)
	{
		const FIntPoint C = Grid.NearestCell(P);
		const int32 Rings = FMath::CeilToInt32(Radius / Cell);
		int32 Best = INDEX_NONE;
		double BestD = UE_BIG_NUMBER;
		for (int32 Y = C.Y - Rings; Y <= C.Y + Rings; ++Y)
		{
			for (int32 X = C.X - Rings; X <= C.X + Rings; ++X)
			{
				if (Grid.Contains(X, Y) && Walkable[Grid.Index(X, Y)])
				{
					const double D = FVector2D::DistSquared(Grid.Position(X, Y), P);
					if (D < BestD) { BestD = D; Best = Grid.Index(X, Y); }
				}
			}
		}
		return Best;
	};

	const int32 Start = NearestWalkable(NodeUtil::Pos2D(Entry->Transform), Tolerance + Cell);
	if (Start == INDEX_NONE)
	{
		Ctx.Warning(TEXT("The entry portal stands on unwalkable ground."));
		return EMapForgeNodeResult::Fail;
	}
	TArray<int32> Queue = { Start };
	Reached[Start] = 1;
	for (int32 Head = 0; Head < Queue.Num(); ++Head)
	{
		const int32 I = Queue[Head];
		const int32 X = I % Grid.SizeX;
		const int32 Y = I / Grid.SizeX;
		const int32 Neighbours[4] = { X > 0 ? I - 1 : -1, X + 1 < Grid.SizeX ? I + 1 : -1, Y > 0 ? I - Grid.SizeX : -1, Y + 1 < Grid.SizeY ? I + Grid.SizeX : -1 };
		for (const int32 N : Neighbours)
		{
			if (N >= 0 && Walkable[N] && !Reached[N])
			{
				Reached[N] = 1;
				Queue.Add(N);
			}
		}
	}

	auto IsReached = [&](const FVector2D& P, double Radius)
	{
		FIntPoint Min, Max;
		if (!Grid.CellRange(FBox2D(P - FVector2D(Radius), P + FVector2D(Radius)), Min, Max))
		{
			return false;
		}
		for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
		{
			for (int32 X = Min.X; X <= Max.X; ++X)
			{
				if (Reached[Grid.Index(X, Y)] && FVector2D::DistSquared(Grid.Position(X, Y), P) <= Radius * Radius)
				{
					return true;
				}
			}
		}
		return false;
	};

	TArray<FString> Unreached;
	for (const FMapPortal& Portal : Portals->Portals)
	{
		if (!IsReached(NodeUtil::Pos2D(Portal.Transform), Tolerance + Cell))
		{
			Unreached.Add(FString::Printf(TEXT("portal %s"), *Portal.Key.ToString()));
		}
	}
	if (POIs && bPOIs)
	{
		for (const FMapPOI& POI : POIs->POIs)
		{
			if (!IsReached(NodeUtil::Pos2D(POI.Transform), NodeUtil::FootprintRadius(POI.Footprint) + Tolerance))
			{
				Unreached.Add(FString::Printf(TEXT("POI %s %s"), *POI.Type.ToString(), *POI.Id.ToString()));
			}
		}
	}

	TArray<float> Values;
	Values.SetNumUninitialized(Grid.Num());
	for (int32 I = 0; I < Grid.Num(); ++I)
	{
		Values[I] = Reached[I] ? 1.f : (Walkable[I] ? 0.35f : 0.f);
	}
	TSharedRef<FMapForgeMaskData> Out = MakeShared<FMapForgeMaskData>();
	Out->Mask = Raster::MakeMask(MaskName, Grid, MoveTemp(Values));
	Ctx.SetOutput(TEXT("Mask"), Out);

	if (Unreached.Num() > 0)
	{
		Ctx.Warning(FString::Printf(TEXT("Unreachable from the entry: %s."), *FString::Join(Unreached, TEXT(", "))));
		return EMapForgeNodeResult::Fail;
	}
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Require Count

void UMapForgeNode_RequireCount::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, true, true);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, true, true);
	Pins.AddInput(TEXT("Anchors"), EMapForgeDataType::Anchors, true, true);
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths, true, true);
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions, true, true);
}

EMapForgeNodeResult UMapForgeNode_RequireCount::Execute(FMapForgeNodeContext& Ctx) const
{
	const TArray<TSharedRef<const FMapForgePOIsData>> POIs = Ctx.GetInputs<FMapForgePOIsData>(TEXT("POIs"));
	const TArray<TSharedRef<const FMapForgePortalsData>> Portals = Ctx.GetInputs<FMapForgePortalsData>(TEXT("Portals"));
	const TArray<TSharedRef<const FMapForgeAnchorsData>> Anchors = Ctx.GetInputs<FMapForgeAnchorsData>(TEXT("Anchors"));
	const TArray<TSharedRef<const FMapForgePathsData>> Paths = Ctx.GetInputs<FMapForgePathsData>(TEXT("Paths"));
	const TArray<TSharedRef<const FMapForgeRegionsData>> Regions = Ctx.GetInputs<FMapForgeRegionsData>(TEXT("Regions"));

	auto Matches = [](const FGameplayTag& Have, const FGameplayTag& Want) { return !Want.IsValid() || Have.MatchesTag(Want); };

	bool bFailed = false;
	for (int32 RuleIndex = 0; RuleIndex < Rules.Num(); ++RuleIndex)
	{
		const FMapForgeCountRule& Rule = Rules[RuleIndex];
		int32 Num = 0;
		switch (Rule.Element)
		{
		case EMapForgeElementType::POI:
			for (const auto& In : POIs) { for (const FMapPOI& E : In->POIs) { Num += Matches(E.Type, Rule.Tag) ? 1 : 0; } }
			break;
		case EMapForgeElementType::Portal:
			for (const auto& In : Portals)
			{
				for (const FMapPortal& E : In->Portals)
				{
					Num += Matches(E.Kind, Rule.Tag) && (Rule.PortalKeyPrefix.IsEmpty() || E.Key.ToString().StartsWith(Rule.PortalKeyPrefix)) ? 1 : 0;
				}
			}
			break;
		case EMapForgeElementType::Anchor:
			for (const auto& In : Anchors) { for (const FMapAnchor& E : In->Anchors) { Num += Matches(E.Tag, Rule.Tag) ? 1 : 0; } }
			break;
		case EMapForgeElementType::Path:
			for (const auto& In : Paths) { for (const FMapPath& E : In->Paths) { Num += Matches(E.Type, Rule.Tag) ? 1 : 0; } }
			break;
		case EMapForgeElementType::Region:
			for (const auto& In : Regions)
			{
				for (const FMapRegion& E : In->Regions) { Num += !Rule.Tag.IsValid() || E.Tags.HasTag(Rule.Tag) ? 1 : 0; }
			}
			break;
		}

		if (Num < Rule.Min || (Rule.Max >= 0 && Num > Rule.Max))
		{
			Ctx.Warning(FString::Printf(TEXT("Rule %d: %s %s%s count %d is outside [%d, %s]."), RuleIndex,
				*StaticEnum<EMapForgeElementType>()->GetNameStringByValue(int64(Rule.Element)),
				Rule.Tag.IsValid() ? *Rule.Tag.ToString() : TEXT("(any)"),
				Rule.PortalKeyPrefix.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(" '%s*'"), *Rule.PortalKeyPrefix),
				Num, Rule.Min, Rule.Max >= 0 ? *FString::FromInt(Rule.Max) : TEXT("inf")));
			bFailed = true;
		}
	}
	return bFailed ? EMapForgeNodeResult::Fail : EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Assert No Overlap

UMapForgeNode_AssertNoOverlap::UMapForgeNode_AssertNoOverlap()
{
	PathTypes.AddTag(MapForgeTags::Path_River);
	PathTypes.AddTag(MapForgeTags::Path_Lake);
}

void UMapForgeNode_AssertNoOverlap::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs);
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths, true, true);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, true);
}

EMapForgeNodeResult UMapForgeNode_AssertNoOverlap::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePOIsData> POIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	if (!POIs)
	{
		Ctx.Error(TEXT("Missing POIs."));
		return EMapForgeNodeResult::Error;
	}
	const double M = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Margin), Margin);
	const double PadR = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, PortalRadius), PortalRadius);

	TArray<NodeUtil::FPathShape> Shapes;
	for (const TSharedRef<const FMapForgePathsData>& In : Ctx.GetInputs<FMapForgePathsData>(TEXT("Paths")))
	{
		for (const FMapPath& Path : In->Paths)
		{
			if (NodeUtil::PassesTagFilter(Path.Type, PathTypes, FGameplayTagContainer()))
			{
				Shapes.Add(NodeUtil::MakePathShape(Path));
			}
		}
	}

	TArray<FString> Problems;
	const TArray<FMapPOI>& List = POIs->POIs;
	for (int32 I = 0; I < List.Num(); ++I)
	{
		const FMapPOI& POI = List[I];
		const FVector2D C = NodeUtil::Pos2D(POI.Transform);
		const double R = NodeUtil::FootprintRadius(POI.Footprint);

		for (const NodeUtil::FPathShape& Shape : Shapes)
		{
			if (bIgnoreConnectedPaths && (Shape.Path->FromNode == POI.Id || Shape.Path->ToNode == POI.Id))
			{
				continue;
			}
			if (!Shape.Box.ExpandBy(R + M + 5000.0).IsInside(C))
			{
				continue;
			}
			const NodeUtil::FPathShape* One = &Shape;
			if (NodeUtil::DistanceToPathEdges(MakeArrayView(One, 1), C) < R + M)
			{
				Problems.Add(FString::Printf(TEXT("POI %s overlaps path %s (%s)"), *POI.Type.ToString(), *Shape.Path->Id.ToString(), *Shape.Path->Type.ToString()));
			}
		}
		if (bCheckPOIsAgainstEachOther)
		{
			for (int32 J = I + 1; J < List.Num(); ++J)
			{
				const double RJ = NodeUtil::FootprintRadius(List[J].Footprint);
				if (FVector2D::Distance(C, NodeUtil::Pos2D(List[J].Transform)) < R + RJ + M)
				{
					Problems.Add(FString::Printf(TEXT("POIs %s and %s overlap"), *POI.Id.ToString(), *List[J].Id.ToString()));
				}
			}
		}
		if (Portals)
		{
			for (const FMapPortal& Portal : Portals->Portals)
			{
				if (FVector2D::Distance(C, NodeUtil::Pos2D(Portal.Transform)) < R + PadR + M)
				{
					Problems.Add(FString::Printf(TEXT("POI %s overlaps portal %s"), *POI.Id.ToString(), *Portal.Key.ToString()));
				}
			}
		}
	}
	if (Portals)
	{
		for (const FMapPortal& Portal : Portals->Portals)
		{
			if (Shapes.Num() > 0 && NodeUtil::DistanceToPathEdges(Shapes, NodeUtil::Pos2D(Portal.Transform)) < PadR + M)
			{
				Problems.Add(FString::Printf(TEXT("Portal %s overlaps a blocking path"), *Portal.Key.ToString()));
			}
		}
	}

	if (Problems.Num() > 0)
	{
		Ctx.Warning(FString::Join(Problems, TEXT("; ")));
		return EMapForgeNodeResult::Fail;
	}
	return EMapForgeNodeResult::Success;
}
