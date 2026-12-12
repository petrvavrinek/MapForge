#include "Nodes/MapForgeNode_VoronoiRegions.h"

#include "Graph/MapForgeNodeContext.h"
#include "MapForgeGameplayTags.h"
#include "Util/MapForgeGeometry.h"

UMapForgeNode_VoronoiRegions::UMapForgeNode_VoronoiRegions()
{
	CellTag = MapForgeTags::Region_Interior;
	RimTag = MapForgeTags::Region_Rim;
}

void UMapForgeNode_VoronoiRegions::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Points"), EMapForgeDataType::Points);
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddOutput(TEXT("Regions"), EMapForgeDataType::Regions);
}

EMapForgeNodeResult UMapForgeNode_VoronoiRegions::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePointsData> Points = Ctx.GetInput<FMapForgePointsData>(TEXT("Points"));
	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!Points || !Domain || !Domain->Bounds.bIsValid)
	{
		Ctx.Error(TEXT("Missing Points or Domain."));
		return EMapForgeNodeResult::Error;
	}

	const FBox2D Bounds = Domain->Bounds;
	TArray<FVector2D> Sites;
	Sites.Reserve(Points->Points.Num());
	int32 NumOutside = 0;
	int32 NumDuplicates = 0;
	for (const FMapForgePoint& P : Points->Points)
	{
		if (!Bounds.IsInside(P.Position))
		{
			++NumOutside;
		}
		else if (Sites.ContainsByPredicate([&P](const FVector2D& S) { return FVector2D::DistSquared(S, P.Position) < 1.0; }))
		{
			++NumDuplicates; // Coincident sites would share one cell.
		}
		else
		{
			Sites.Add(P.Position);
		}
	}
	if (NumOutside > 0)
	{
		Ctx.Warning(FString::Printf(TEXT("%d points outside the bounds were ignored."), NumOutside));
	}
	if (NumDuplicates > 0)
	{
		Ctx.Warning(FString::Printf(TEXT("%d points closer than 1 cm to another point were ignored."), NumDuplicates));
	}
	if (Sites.Num() < 2)
	{
		Ctx.Error(TEXT("Voronoi needs at least 2 points inside the bounds."));
		return EMapForgeNodeResult::Error;
	}

	TArray<TArray<FVector2D>> Cells;
	const int32 Iterations = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, LloydIterations), LloydIterations), 0, 16);
	for (int32 Iteration = 0; Iteration < Iterations; ++Iteration)
	{
		if (Ctx.IsCancelled())
		{
			return EMapForgeNodeResult::Error;
		}
		Geometry::ComputeVoronoiCells(Sites, Bounds, Cells);
		for (int32 Index = 0; Index < Sites.Num(); ++Index)
		{
			if (Cells[Index].Num() >= 3)
			{
				Sites[Index] = Geometry::Centroid(Cells[Index]);
			}
		}
	}
	Geometry::ComputeVoronoiCells(Sites, Bounds, Cells);

	TSharedRef<FMapForgeRegionsData> Out = MakeShared<FMapForgeRegionsData>();
	Out->Regions.Reserve(Cells.Num());
	for (int32 Index = 0; Index < Cells.Num(); ++Index)
	{
		if (Cells[Index].Num() < 3)
		{
			continue;
		}

		const int32 RegionIndex = Out->Regions.Num();
		FMapRegion& Region = Out->Regions.AddDefaulted_GetRef();
		Region.Id = Ctx.MakeId(RegionIndex);
		Region.Polygon = MoveTemp(Cells[Index]);
		const FGameplayTag& Tag = Domain->IsInside(Sites[Index]) ? CellTag : RimTag;
		if (Tag.IsValid())
		{
			Region.Tags.AddTag(Tag);
		}
	}

	Ctx.SetOutput(TEXT("Regions"), Out);
	return EMapForgeNodeResult::Success;
}
