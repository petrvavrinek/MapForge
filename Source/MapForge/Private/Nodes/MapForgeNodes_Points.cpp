#include "Nodes/MapForgeNodes_Points.h"

#include "Graph/MapForgeNodeContext.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"

namespace UE::MapForge::PointNodes
{
	void AddPointsDebugShape(FMapForgeNodeContext& Ctx, const FMapForgePointsData& Points, const FLinearColor& Color, float Size)
	{
		FMapForgeDebugShape Shape;
		Shape.Type = EMapForgeDebugShapeType::Points;
		Shape.Category = TEXT("Points");
		Shape.Color = Color;
		Shape.Size = Size;
		for (const FMapForgePoint& P : Points.Points)
		{
			Shape.Points.Add(P.Position);
		}
		Ctx.AddDebugShape(MoveTemp(Shape));
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Jitter Points

void UMapForgeNode_JitterPoints::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Points"), EMapForgeDataType::Points);
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain, /*bOptional*/ true);
	Pins.AddOutput(TEXT("Points"), EMapForgeDataType::Points);
}

EMapForgeNodeResult UMapForgeNode_JitterPoints::Execute(FMapForgeNodeContext& Ctx) const
{
	const TSharedPtr<const FMapForgePointsData> In = Ctx.GetInput<FMapForgePointsData>(TEXT("Points"));
	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Points."));
		return EMapForgeNodeResult::Error;
	}

	const double Max = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Amount), Amount), 0.0);
	const bool bKeepInside = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, bKeepInsideBoundary), bKeepInsideBoundary) && Domain.IsValid();

	TSharedRef<FMapForgePointsData> Out = MakeShared<FMapForgePointsData>(*In);
	FRandomStream& Random = Ctx.GetRandom();
	for (FMapForgePoint& P : Out->Points)
	{
		// Uniform in a disc.
		const double Angle = Random.GetFraction() * UE_DOUBLE_TWO_PI;
		const double Radius = Max * FMath::Sqrt(Random.GetFraction());
		const FVector2D Moved = P.Position + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
		if (!bKeepInside || Domain->IsInside(Moved))
		{
			P.Position = Moved;
		}
	}

	UE::MapForge::PointNodes::AddPointsDebugShape(Ctx, *Out, FLinearColor(0.6f, 0.9f, 1.f), 6.f);
	Ctx.SetOutput(TEXT("Points"), Out);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Filter Points

void UMapForgeNode_FilterPoints::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Points"), EMapForgeDataType::Points);
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain, true);
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions, true);
	Pins.AddInput(TEXT("Mask"), EMapForgeDataType::Mask, true);
	Pins.AddOutput(TEXT("Points"), EMapForgeDataType::Points);
}

EMapForgeNodeResult UMapForgeNode_FilterPoints::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePointsData> In = Ctx.GetInput<FMapForgePointsData>(TEXT("Points"));
	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	const TSharedPtr<const FMapForgeRegionsData> Regions = Ctx.GetInput<FMapForgeRegionsData>(TEXT("Regions"));
	const TSharedPtr<const FMapForgeMaskData> Mask = Ctx.GetInput<FMapForgeMaskData>(TEXT("Mask"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Points."));
		return EMapForgeNodeResult::Error;
	}

	const bool bInside = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, bInsideBoundaryOnly), bInsideBoundaryOnly);
	const double MinBoundary = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinDistanceFromBoundary), MinDistanceFromBoundary);
	const double Lo = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaskMin), MaskMin);
	const double Hi = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaskMax), MaskMax);

	TOptional<NodeUtil::FRegionLookup> Lookup;
	if (Regions)
	{
		Lookup.Emplace(Regions->Regions);
	}

	TSharedRef<FMapForgePointsData> Out = MakeShared<FMapForgePointsData>();
	for (const FMapForgePoint& P : In->Points)
	{
		if (Domain)
		{
			if (bInside && !Domain->IsInside(P.Position))
			{
				continue;
			}
			if (MinBoundary > 0.0 && Domain->GetClearance(P.Position) < MinBoundary)
			{
				continue;
			}
		}
		if (Lookup && (!RegionTags.IsEmpty() || !ExcludedRegionTags.IsEmpty()))
		{
			const FMapRegion* Region = Lookup->FindRegion(P.Position);
			if (!Region || !NodeUtil::PassesTagFilter(Region->Tags, RegionTags, ExcludedRegionTags))
			{
				continue;
			}
		}
		if (Mask)
		{
			const double V = Mask->Mask.Sample(P.Position);
			if (V < Lo || V > Hi)
			{
				continue;
			}
		}
		if (!NodeUtil::PassesTagFilter(P.Tags, PointTags, ExcludedPointTags))
		{
			continue;
		}
		Out->Points.Add(P);
	}

	PointNodes::AddPointsDebugShape(Ctx, *Out, FLinearColor(0.3f, 1.f, 0.4f), 8.f);
	Ctx.SetOutput(TEXT("Points"), Out);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Select N

void UMapForgeNode_SelectN::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Points"), EMapForgeDataType::Points);
	Pins.AddOutput(TEXT("Points"), EMapForgeDataType::Points);
}

EMapForgeNodeResult UMapForgeNode_SelectN::Execute(FMapForgeNodeContext& Ctx) const
{
	const TSharedPtr<const FMapForgePointsData> In = Ctx.GetInput<FMapForgePointsData>(TEXT("Points"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Points."));
		return EMapForgeNodeResult::Error;
	}

	const int32 N = FMath::Max(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Count), Count), 0);
	const bool bWeighted = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, bUseWeights), bUseWeights);
	const double Spacing = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinSpacing), MinSpacing);

	// Weighted sampling without replacement (Efraimidis-Spirakis): smallest -ln(u) / w first.
	FRandomStream& Random = Ctx.GetRandom();
	TArray<TPair<double, int32>> Keys;
	Keys.Reserve(In->Points.Num());
	for (int32 Index = 0; Index < In->Points.Num(); ++Index)
	{
		const double U = FMath::Max(double(Random.GetFraction()), 1e-12);
		const double W = bWeighted ? double(In->Points[Index].Weight) : 1.0;
		Keys.Emplace(W > 0.0 ? -FMath::Loge(U) / W : TNumericLimits<double>::Max(), Index);
	}
	Keys.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B) { return A.Key != B.Key ? A.Key < B.Key : A.Value < B.Value; });

	TArray<int32> Picked;
	for (const TPair<double, int32>& Key : Keys)
	{
		if (Picked.Num() >= N)
		{
			break;
		}
		if (Key.Key == TNumericLimits<double>::Max())
		{
			break; // Zero weights are never picked.
		}
		const FVector2D P = In->Points[Key.Value].Position;
		const bool bTooClose = Spacing > 0.0 && Picked.ContainsByPredicate([&](int32 Other)
		{
			return FVector2D::DistSquared(In->Points[Other].Position, P) < Spacing * Spacing;
		});
		if (!bTooClose)
		{
			Picked.Add(Key.Value);
		}
	}
	if (Picked.Num() < N)
	{
		Ctx.Warning(FString::Printf(TEXT("Selected %d of the requested %d points."), Picked.Num(), N));
	}

	Picked.Sort(); // Keep the input order.
	TSharedRef<FMapForgePointsData> Out = MakeShared<FMapForgePointsData>();
	for (const int32 Index : Picked)
	{
		Out->Points.Add(In->Points[Index]);
	}

	UE::MapForge::PointNodes::AddPointsDebugShape(Ctx, *Out, FLinearColor(1.f, 0.4f, 1.f), 12.f);
	Ctx.SetOutput(TEXT("Points"), Out);
	return EMapForgeNodeResult::Success;
}
