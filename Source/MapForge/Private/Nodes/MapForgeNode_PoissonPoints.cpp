#include "Nodes/MapForgeNode_PoissonPoints.h"

#include "Graph/MapForgeNodeContext.h"

void UMapForgeNode_PoissonPoints::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddOutput(TEXT("Points"), EMapForgeDataType::Points);
}

EMapForgeNodeResult UMapForgeNode_PoissonPoints::Execute(FMapForgeNodeContext& Ctx) const
{
	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!Domain || !Domain->Bounds.bIsValid)
	{
		Ctx.Error(TEXT("Missing or empty Domain."));
		return EMapForgeNodeResult::Error;
	}

	const double Radius = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinDistance), MinDistance), 100.0);
	const int32 MaxCount = FMath::Max(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaxPoints), MaxPoints), 1);
	const int32 Attempts = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, AttemptsPerPoint), AttemptsPerPoint), 1, 100);
	const bool bInsideOnly = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, bInsideBoundaryOnly), bInsideBoundaryOnly);

	const FBox2D Rect = Domain->Bounds;
	const FVector2D Extent = Rect.GetSize();
	const double CellSize = Radius / UE_DOUBLE_SQRT_2;
	const int32 GridX = FMath::Max(1, FMath::CeilToInt32(Extent.X / CellSize));
	const int32 GridY = FMath::Max(1, FMath::CeilToInt32(Extent.Y / CellSize));
	if (int64(GridX) * int64(GridY) > 64ll * 1024 * 1024)
	{
		Ctx.Error(FString::Printf(TEXT("MinDistance %.0f cm is too small for a %.0f x %.0f cm domain."), Radius, Extent.X, Extent.Y));
		return EMapForgeNodeResult::Error;
	}

	TArray<int32> Grid;
	Grid.Init(INDEX_NONE, GridX * GridY);
	auto CellOf = [&](const FVector2D& P)
	{
		const int32 CX = FMath::Clamp(FMath::FloorToInt32((P.X - Rect.Min.X) / CellSize), 0, GridX - 1);
		const int32 CY = FMath::Clamp(FMath::FloorToInt32((P.Y - Rect.Min.Y) / CellSize), 0, GridY - 1);
		return FIntPoint(CX, CY);
	};

	TArray<FVector2D> Points;
	TArray<int32> Active;
	const double RadiusSq = Radius * Radius;

	auto IsFree = [&](const FVector2D& P)
	{
		const FIntPoint C = CellOf(P);
		for (int32 Y = FMath::Max(C.Y - 2, 0); Y <= FMath::Min(C.Y + 2, GridY - 1); ++Y)
		{
			for (int32 X = FMath::Max(C.X - 2, 0); X <= FMath::Min(C.X + 2, GridX - 1); ++X)
			{
				const int32 Other = Grid[Y * GridX + X];
				if (Other != INDEX_NONE && FVector2D::DistSquared(Points[Other], P) < RadiusSq)
				{
					return false;
				}
			}
		}
		return true;
	};

	auto Accept = [&](const FVector2D& P)
	{
		const FIntPoint C = CellOf(P);
		Grid[C.Y * GridX + C.X] = Points.Num();
		Active.Add(Points.Num());
		Points.Add(P);
	};

	FRandomStream& Random = Ctx.GetRandom();
	auto RandomInRect = [&]()
	{
		return FVector2D(Rect.Min.X + Random.GetFraction() * Extent.X, Rect.Min.Y + Random.GetFraction() * Extent.Y);
	};

	// Seed point (inside the boundary when filtering).
	for (int32 Try = 0; Try < 1000; ++Try)
	{
		const FVector2D P = RandomInRect();
		if (!bInsideOnly || Domain->IsInside(P))
		{
			Accept(P);
			break;
		}
	}

	int32 Iteration = 0;
	while (Active.Num() > 0 && Points.Num() < MaxCount)
	{
		if ((++Iteration & 255) == 0 && Ctx.IsCancelled())
		{
			return EMapForgeNodeResult::Error;
		}

		const int32 ActiveIndex = Random.RandHelper(Active.Num());
		const FVector2D Base = Points[Active[ActiveIndex]];
		bool bFound = false;
		for (int32 Try = 0; Try < Attempts; ++Try)
		{
			const double Angle = Random.GetFraction() * UE_DOUBLE_TWO_PI;
			const double Dist = Radius * (1.0 + Random.GetFraction());
			const FVector2D Candidate = Base + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Dist;
			if (!Rect.IsInside(Candidate) || (bInsideOnly && !Domain->IsInside(Candidate)) || !IsFree(Candidate))
			{
				continue;
			}
			Accept(Candidate);
			bFound = true;
			break;
		}
		if (!bFound)
		{
			Active.RemoveAtSwap(ActiveIndex, EAllowShrinking::No);
		}
	}

	if (Points.Num() >= MaxCount)
	{
		Ctx.Warning(FString::Printf(TEXT("Stopped at MaxPoints (%d); the domain is not fully covered."), MaxCount));
	}

	TSharedRef<FMapForgePointsData> Out = MakeShared<FMapForgePointsData>();
	Out->Points.Reserve(Points.Num());
	for (const FVector2D& P : Points)
	{
		FMapForgePoint& Point = Out->Points.AddDefaulted_GetRef();
		Point.Position = P;
		Point.Tags = PointTags;
	}

	FMapForgeDebugShape Shape;
	Shape.Type = EMapForgeDebugShapeType::Points;
	Shape.Category = TEXT("Points");
	Shape.Points = MoveTemp(Points);
	Shape.Color = FLinearColor::White;
	Shape.Size = 8.f;
	Ctx.AddDebugShape(MoveTemp(Shape));

	Ctx.SetOutput(TEXT("Points"), Out);
	return EMapForgeNodeResult::Success;
}
