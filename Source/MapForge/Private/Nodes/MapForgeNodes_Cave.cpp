#include "Nodes/MapForgeNodes_Cave.h"

#include "Async/ParallelFor.h"
#include "Graph/MapForgeNodeContext.h"
#include "MapForgeGameplayTags.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgeNoise.h"
#include "Util/MapForgePathfinding.h"
#include "Util/MapForgeRaster.h"

namespace UE::MapForge::CaveNodes
{
	/** SDF values are clamped to +-this, cm (only the band near the walls matters). */
	constexpr float MaxSdf = 3000.f;

	/** Largest raster the cave nodes accept (samples). */
	constexpr int64 MaxGridSamples = 4ll * 1024 * 1024;

	double DistanceToBoundsEdge(const FBox2D& Bounds, const FVector2D& P)
	{
		return FMath::Min(FMath::Min(P.X - Bounds.Min.X, Bounds.Max.X - P.X), FMath::Min(P.Y - Bounds.Min.Y, Bounds.Max.Y - P.Y));
	}

	/** Per sample: distance to the edge of the map (bounds rectangle and organic boundary), cm. 0 outside the boundary. */
	TArray<float> EdgeDistance(const FMapForgeDomainData& Domain, const FMapForgeGrid& Grid)
	{
		TArray<float> Out;
		Out.SetNumUninitialized(Grid.Num());
		TArray<float> ToBoundary;
		TArray<uint8> Inside;
		if (Domain.Boundary.Num() >= 3)
		{
			Inside.SetNumZeroed(Grid.Num());
			Raster::FillPolygon(Grid, Domain.Boundary, Inside);
			TArray<uint8> Outside;
			Outside.SetNumUninitialized(Grid.Num());
			for (int32 I = 0; I < Grid.Num(); ++I) { Outside[I] = Inside[I] ? 0 : 1; }
			ToBoundary = Raster::DistanceTransform(Grid, Outside);
		}
		for (int32 I = 0; I < Grid.Num(); ++I)
		{
			double D = DistanceToBoundsEdge(Domain.Bounds, Grid.Position(I));
			if (!Inside.IsEmpty())
			{
				D = Inside[I] ? FMath::Min(D, double(ToBoundary[I])) : 0.0;
			}
			Out[I] = float(FMath::Max(D, 0.0));
		}
		return Out;
	}

	/**
	 * Signed distance (cm) from a binary open mask: negative on open samples, positive on rock, zero halfway between an open and a rock sample.
	 * Clamped to +-MaxSdf.
	 */
	TArray<float> SignedDistance(const FMapForgeGrid& Grid, const TArray<uint8>& Open)
	{
		TArray<uint8> Rock;
		Rock.SetNumUninitialized(Grid.Num());
		bool bAnyOpen = false;
		bool bAnyRock = false;
		for (int32 I = 0; I < Grid.Num(); ++I)
		{
			Rock[I] = Open[I] ? 0 : 1;
			bAnyOpen |= Open[I] != 0;
			bAnyRock |= Rock[I] != 0;
		}
		TArray<float> Out;
		if (!bAnyOpen || !bAnyRock)
		{
			Out.Init(bAnyOpen ? -MaxSdf : MaxSdf, Grid.Num());
			return Out;
		}
		const TArray<float> ToRock = Raster::DistanceTransform(Grid, Rock);
		const TArray<float> ToOpen = Raster::DistanceTransform(Grid, Open);
		const float Half = float(Grid.CellSize * 0.5);
		Out.SetNumUninitialized(Grid.Num());
		for (int32 I = 0; I < Grid.Num(); ++I)
		{
			Out[I] = FMath::Clamp(Open[I] ? -(ToRock[I] - Half) : (ToOpen[I] - Half), -MaxSdf, MaxSdf);
		}
		return Out;
	}

	/** 3 x 3 box blur (edges clamped). Smooths the staircase of a raster SDF so its iso-line is a clean curve. */
	void Blur3(TArray<float>& Values, const FMapForgeGrid& Grid)
	{
		TArray<float> Temp;
		Temp.SetNumUninitialized(Values.Num());
		ParallelFor(Grid.SizeY, [&](int32 Y)
		{
			for (int32 X = 0; X < Grid.SizeX; ++X)
			{
				Temp[Grid.Index(X, Y)] = (Values[Grid.Index(FMath::Max(X - 1, 0), Y)] + Values[Grid.Index(X, Y)] + Values[Grid.Index(FMath::Min(X + 1, Grid.SizeX - 1), Y)]) / 3.f;
			}
		});
		ParallelFor(Grid.SizeY, [&](int32 Y)
		{
			for (int32 X = 0; X < Grid.SizeX; ++X)
			{
				Values[Grid.Index(X, Y)] = (Temp[Grid.Index(X, FMath::Max(Y - 1, 0))] + Temp[Grid.Index(X, Y)] + Temp[Grid.Index(X, FMath::Min(Y + 1, Grid.SizeY - 1))]) / 3.f;
			}
		});
	}

	/** 4-connected components of Mask (non-zero samples). Labels are assigned in sample order (deterministic); -1 = not in Mask. */
	int32 LabelComponents(const FMapForgeGrid& Grid, const TArray<uint8>& Mask, TArray<int32>& OutLabels, TArray<int32>& OutSizes)
	{
		OutLabels.Init(INDEX_NONE, Grid.Num());
		OutSizes.Reset();
		TArray<int32> Queue;
		for (int32 Seed = 0; Seed < Grid.Num(); ++Seed)
		{
			if (!Mask[Seed] || OutLabels[Seed] != INDEX_NONE)
			{
				continue;
			}
			const int32 Label = OutSizes.Add(0);
			Queue.Reset();
			Queue.Add(Seed);
			OutLabels[Seed] = Label;
			for (int32 Head = 0; Head < Queue.Num(); ++Head)
			{
				const int32 I = Queue[Head];
				++OutSizes[Label];
				const int32 X = I % Grid.SizeX;
				const int32 Y = I / Grid.SizeX;
				const int32 Neighbours[4] = { X > 0 ? I - 1 : -1, X + 1 < Grid.SizeX ? I + 1 : -1, Y > 0 ? I - Grid.SizeX : -1, Y + 1 < Grid.SizeY ? I + Grid.SizeX : -1 };
				for (const int32 N : Neighbours)
				{
					if (N >= 0 && Mask[N] && OutLabels[N] == INDEX_NONE)
					{
						OutLabels[N] = Label;
						Queue.Add(N);
					}
				}
			}
		}
		return OutSizes.Num();
	}

	/** Chaikin corner cutting of an open polyline; the end points stay. */
	void SmoothOpen(TArray<FVector2D>& Points, int32 Passes)
	{
		for (int32 Pass = 0; Pass < Passes && Points.Num() >= 3; ++Pass)
		{
			TArray<FVector2D> Out;
			Out.Reserve(Points.Num() * 2);
			Out.Add(Points[0]);
			for (int32 I = 0; I + 1 < Points.Num(); ++I)
			{
				const FVector2D& A = Points[I];
				const FVector2D& B = Points[I + 1];
				if (I > 0) { Out.Add(FMath::Lerp(A, B, 0.25)); }
				if (I + 2 < Points.Num()) { Out.Add(FMath::Lerp(A, B, 0.75)); }
			}
			Out.Add(Points.Last());
			Points = MoveTemp(Out);
		}
	}

	/** Points at roughly Step spacing along the polyline (end points kept). */
	TArray<FVector2D> Resample(TConstArrayView<FVector2D> Points, double Step)
	{
		TArray<FVector2D> Out;
		if (Points.IsEmpty())
		{
			return Out;
		}
		for (int32 I = 0; I + 1 < Points.Num(); ++I)
		{
			const int32 Sub = FMath::Clamp(FMath::CeilToInt32(FVector2D::Distance(Points[I], Points[I + 1]) / FMath::Max(Step, 1.0)), 1, 4096);
			for (int32 S = 0; S < Sub; ++S)
			{
				Out.Add(FMath::Lerp(Points[I], Points[I + 1], double(S) / Sub));
			}
		}
		Out.Add(Points.Last());
		return Out;
	}

	/** Lowers the SDF along a polyline of varying half width (union of the open space with the tunnel). */
	void CarvePolyline(FMapMask& Sdf, TConstArrayView<FVector2D> Points, TConstArrayView<float> HalfWidths)
	{
		const FMapForgeGrid Grid = FMapForgeGrid::FromMask(Sdf);
		for (int32 K = 0; K + 1 < Points.Num(); ++K)
		{
			const FVector2D A = Points[K];
			const FVector2D B = Points[K + 1];
			const double HA = HalfWidths[K];
			const double HB = HalfWidths[K + 1];
			const double Reach = FMath::Max(HA, HB) + 2.0 * Grid.CellSize;
			FBox2D Box(ForceInit);
			Box += A;
			Box += B;
			FIntPoint Min, Max;
			if (!Grid.CellRange(Box.ExpandBy(Reach), Min, Max))
			{
				continue;
			}
			for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
			{
				for (int32 X = Min.X; X <= Max.X; ++X)
				{
					double T = 0.0;
					const double D = FMath::Sqrt(Geometry::DistanceToSegmentSquared(Grid.Position(X, Y), A, B, &T)) - FMath::Lerp(HA, HB, T);
					float& V = Sdf.Values[Grid.Index(X, Y)];
					V = FMath::Min(V, float(FMath::Max(D, double(-MaxSdf))));
				}
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Cave Chambers

UMapForgeNode_CaveChambers::UMapForgeNode_CaveChambers()
{
	ChamberTags.AddTag(MapForgeTags::Region_Cave_Chamber);
}

void UMapForgeNode_CaveChambers::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("Points"), EMapForgeDataType::Points);
	Pins.AddOutput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddOutput(TEXT("Regions"), EMapForgeDataType::Regions);
	Pins.AddOutput(TEXT("WallSDF"), EMapForgeDataType::Mask);
}

EMapForgeNodeResult UMapForgeNode_CaveChambers::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::CaveNodes;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	const TSharedPtr<const FMapForgePointsData> Points = Ctx.GetInput<FMapForgePointsData>(TEXT("Points"));
	if (!Domain || !Domain->Bounds.bIsValid || !Points)
	{
		Ctx.Error(TEXT("Missing Domain or Points."));
		return EMapForgeNodeResult::Error;
	}

	const double Cell = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CellSize), CellSize), 25.0);
	const double RMin = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, RadiusMin), RadiusMin), 100.0);
	const double RMax = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, RadiusMax), RadiusMax), RMin);
	const int32 LMin = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, LobesMin), LobesMin), 0, 12);
	const int32 LMax = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, LobesMax), LobesMax), LMin, 12);
	const double Noise = FMath::Clamp<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, NoiseAmount), NoiseAmount), 0.0, 1.0);
	const double Frequency = 1.0 / FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, NoiseWavelength), NoiseWavelength), 100.0);
	const int32 Passes = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, SmoothingPasses), SmoothingPasses), 0, 8);
	const double Margin = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, EdgeMargin), EdgeMargin), 0.0);

	const FMapForgeGrid Grid = FMapForgeGrid::FromBounds(Domain->Bounds, Cell);
	if (int64(Grid.SizeX) * Grid.SizeY > MaxGridSamples)
	{
		Ctx.Error(FString::Printf(TEXT("Cave grid %d x %d is too large; increase CellSize."), Grid.SizeX, Grid.SizeY));
		return EMapForgeNodeResult::Error;
	}
	const TArray<float> EdgeDist = EdgeDistance(*Domain, Grid);
	auto EdgeDistAt = [&](const FVector2D& P) { return double(EdgeDist[Grid.Index(Grid.NearestCell(P).X, Grid.NearestCell(P).Y)]); };

	// --- Balls: a core per chamber plus lobes around it ------------------------------------------------------------------
	struct FBall
	{
		FVector2D Center;
		double Radius;
	};
	TArray<FBall> Balls;
	TArray<FVector2D> Centers;
	FRandomStream& Random = Ctx.GetRandom();
	const uint32 NoiseSeed = Random.GetUnsignedInt();
	int32 NumSkipped = 0;
	for (const FMapForgePoint& Point : Points->Points)
	{
		// Every roll is drawn before any rejection, so one skipped chamber does not change the others.
		const double R = FMath::Lerp(RMin, RMax, double(Random.GetFraction()));
		const int32 NumLobes = Random.RandRange(LMin, LMax);
		TArray<FBall, TInlineAllocator<13>> Chamber;
		Chamber.Add({ Point.Position, R });
		for (int32 L = 0; L < NumLobes; ++L)
		{
			const double Angle = Random.GetFraction() * UE_DOUBLE_TWO_PI;
			const double Dist = FMath::Lerp(0.35, 0.8, double(Random.GetFraction())) * R;
			const double LobeR = FMath::Lerp(0.45, 0.75, double(Random.GetFraction())) * R;
			Chamber.Add({ Point.Position + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Dist, LobeR });
		}
		const bool bNearEdge = EdgeDistAt(Point.Position) < Margin + R * 0.5;
		const bool bDuplicate = Centers.ContainsByPredicate([&](const FVector2D& C) { return FVector2D::Distance(C, Point.Position) < RMin * 0.5; });
		if (bNearEdge || bDuplicate)
		{
			++NumSkipped;
			continue;
		}
		Centers.Add(Point.Position);
		Balls.Append(Chamber);
	}
	if (Centers.IsEmpty())
	{
		Ctx.Warning(TEXT("No chamber point lies far enough inside the map."));
		return EMapForgeNodeResult::Fail;
	}

	// --- Metaball field (Wyvill kernel, compact support) -------------------------------------------------------------
	constexpr double Influence = 1.6;
	const double Threshold = FMath::Pow(1.0 - 1.0 / (Influence * Influence), 3.0); // Field of one ball at its radius.
	TArray<float> Field;
	Field.SetNumZeroed(Grid.Num());
	for (const FBall& Ball : Balls)
	{
		const double Reach = Ball.Radius * Influence;
		FIntPoint Min, Max;
		if (!Grid.CellRange(FBox2D(Ball.Center - FVector2D(Reach), Ball.Center + FVector2D(Reach)), Min, Max))
		{
			continue;
		}
		const double InvReach2 = 1.0 / (Reach * Reach);
		for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
		{
			for (int32 X = Min.X; X <= Max.X; ++X)
			{
				const double Q = FVector2D::DistSquared(Grid.Position(X, Y), Ball.Center) * InvReach2;
				if (Q < 1.0)
				{
					const double K = 1.0 - Q;
					Field[Grid.Index(X, Y)] += float(K * K * K);
				}
			}
		}
	}

	TArray<uint8> Open;
	Open.SetNumZeroed(Grid.Num());
	const Noise::FFbmSettings Fbm{ 3, 2.0, 0.5, false };
	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const int32 I = Grid.Index(X, Y);
			if (Field[I] <= 0.f || EdgeDist[I] < Margin)
			{
				continue;
			}
			const FVector2D P = Grid.Position(X, Y);
			const double Warp = 1.0 + Noise * Noise::Fbm2D(P.X * Frequency, P.Y * Frequency, NoiseSeed, Fbm);
			Open[I] = Field[I] * Warp >= Threshold ? 1 : 0;
		}
	});

	// --- Cellular smoothing: majority of the 3 x 3 neighbourhood (outside the grid counts as rock) --------------------
	for (int32 Pass = 0; Pass < Passes; ++Pass)
	{
		TArray<uint8> Next;
		Next.SetNumZeroed(Grid.Num());
		ParallelFor(Grid.SizeY, [&](int32 Y)
		{
			for (int32 X = 0; X < Grid.SizeX; ++X)
			{
				int32 Count = 0;
				for (int32 DY = -1; DY <= 1; ++DY)
				{
					for (int32 DX = -1; DX <= 1; ++DX)
					{
						Count += Grid.Contains(X + DX, Y + DY) ? Open[Grid.Index(X + DX, Y + DY)] : 0;
					}
				}
				const int32 I = Grid.Index(X, Y);
				Next[I] = Count >= 5 && EdgeDist[I] >= Margin ? 1 : 0;
			}
		});
		Open = MoveTemp(Next);
	}

	// --- Keep only floor connected to a chamber centre (detached specks become rock) ---------------------------------
	TArray<int32> Labels;
	TArray<int32> Sizes;
	LabelComponents(Grid, Open, Labels, Sizes);
	TArray<bool> Keep;
	Keep.Init(false, Sizes.Num());
	int32 NumLost = 0;
	for (const FVector2D& C : Centers)
	{
		const FIntPoint Cell2 = Grid.NearestCell(C);
		const int32 Label = Labels[Grid.Index(Cell2.X, Cell2.Y)];
		if (Label != INDEX_NONE)
		{
			Keep[Label] = true;
		}
		else
		{
			++NumLost;
		}
	}
	for (int32 I = 0; I < Grid.Num(); ++I)
	{
		if (Open[I] && !Keep[Labels[I]])
		{
			Open[I] = 0;
		}
	}

	// --- Signed distance, smoothed, with a guaranteed rock frame --------------------------------------------------------
	TArray<float> Sdf = SignedDistance(Grid, Open);
	Blur3(Sdf, Grid);
	const float Frame = float(Margin * 0.5);
	for (int32 I = 0; I < Grid.Num(); ++I)
	{
		Sdf[I] = FMath::Clamp(FMath::Max(Sdf[I], Frame - EdgeDist[I]), -MaxSdf, MaxSdf);
	}

	TSharedRef<FMapForgeDomainData> OutDomain = MakeShared<FMapForgeDomainData>();
	OutDomain->Bounds = Domain->Bounds;
	OutDomain->Boundary = Domain->Boundary;
	OutDomain->WallSDF = Raster::MakeMask(WallSDFMaskName, Grid, MoveTemp(Sdf));

	TSharedRef<FMapForgeMaskData> OutMask = MakeShared<FMapForgeMaskData>();
	OutMask->Mask = OutDomain->WallSDF;

	// --- Regions: the Voronoi cell of every chamber ---------------------------------------------------------------------
	TSharedRef<FMapForgeRegionsData> OutRegions = MakeShared<FMapForgeRegionsData>();
	TArray<TArray<FVector2D>> Cells;
	Geometry::ComputeVoronoiCells(Centers, Domain->Bounds, Cells);
	for (int32 I = 0; I < Cells.Num(); ++I)
	{
		if (Cells[I].Num() < 3)
		{
			continue;
		}
		FMapRegion& Region = OutRegions->Regions.AddDefaulted_GetRef();
		Region.Id = Ctx.MakeId(I);
		Region.Polygon = MoveTemp(Cells[I]);
		Region.Tags = ChamberTags;
	}
	FMapForgeDebugShape Shape;
	Shape.Type = EMapForgeDebugShapeType::Points;
	Shape.Category = TEXT("Points");
	Shape.Points = Centers;
	Shape.Color = FLinearColor(0.9f, 0.6f, 0.2f);
	Shape.Size = 10.f;
	Ctx.AddDebugShape(MoveTemp(Shape));

	if (NumSkipped > 0)
	{
		Ctx.Info(FString::Printf(TEXT("%d chamber point(s) too close to the map edge or to another chamber were skipped."), NumSkipped));
	}
	if (NumLost > 0)
	{
		Ctx.Info(FString::Printf(TEXT("%d chamber(s) were eroded away by the noise."), NumLost));
	}
	Ctx.SetOutput(TEXT("Domain"), OutDomain);
	Ctx.SetOutput(TEXT("Regions"), OutRegions);
	Ctx.SetOutput(TEXT("WallSDF"), OutMask);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Tunnels

UMapForgeNode_Tunnels::UMapForgeNode_Tunnels()
{
	PathType = MapForgeTags::Path_Tunnel;
}

void UMapForgeNode_Tunnels::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("Graph"), EMapForgeDataType::Graph);
	Pins.AddOutput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddOutput(TEXT("Paths"), EMapForgeDataType::Paths);
	Pins.AddOutput(TEXT("WallSDF"), EMapForgeDataType::Mask);
}

EMapForgeNodeResult UMapForgeNode_Tunnels::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::CaveNodes;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	const TSharedPtr<const FMapForgeGraphData> Graph = Ctx.GetInput<FMapForgeGraphData>(TEXT("Graph"));
	if (!Domain || !Domain->Bounds.bIsValid || !Graph)
	{
		Ctx.Error(TEXT("Missing Domain or Graph."));
		return EMapForgeNodeResult::Error;
	}
	if (!Domain->HasWalls())
	{
		Ctx.Error(TEXT("The Domain has no cave walls: connect the Domain output of Cave Chambers."));
		return EMapForgeNodeResult::Error;
	}

	const double WMin = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, WidthMin), WidthMin), 100.0);
	const double WMax = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, WidthMax), WidthMax), WMin);
	const double WidthFrequency = 1.0 / FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, WidthWavelength), WidthWavelength), 100.0);
	const double RouteCell = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, RouteCellSize), RouteCellSize), 50.0);
	const double Rock = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, RockCost), RockCost), 0.0);
	const double Wander = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, WanderCost), WanderCost), 0.0);
	const double WanderFrequency = 1.0 / FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, WanderWavelength), WanderWavelength), 100.0);
	const int32 Passes = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, SmoothingPasses), SmoothingPasses), 0, 6);
	const double Margin = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, EdgeMargin), EdgeMargin), 0.0);
	const bool bPockets = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, bConnectPockets), bConnectPockets);
	const double MinPocketCm2 = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinPocketArea), MinPocketArea), 0.0) * 1e4;

	FRandomStream& Random = Ctx.GetRandom();
	const uint32 WanderSeed = Random.GetUnsignedInt();
	const uint32 WidthSeed = Random.GetUnsignedInt();

	FMapMask Sdf = Domain->WallSDF;
	const FMapForgeGrid SdfGrid = FMapForgeGrid::FromMask(Sdf);
	const TArray<float> SdfEdgeDist = EdgeDistance(*Domain, SdfGrid);

	// --- Routing cost: open floor 1, rock 1 + RockCost + wander noise, the edge band blocked --------------------------
	const FMapForgeGrid Grid = FMapForgeGrid::FromBounds(Domain->Bounds, RouteCell);
	if (int64(Grid.SizeX) * Grid.SizeY > MaxGridSamples)
	{
		Ctx.Error(FString::Printf(TEXT("Routing grid %d x %d is too large; increase RouteCellSize."), Grid.SizeX, Grid.SizeY));
		return EMapForgeNodeResult::Error;
	}
	const TArray<float> RouteEdgeDist = EdgeDistance(*Domain, Grid);
	const Noise::FFbmSettings Fbm{ 3, 2.0, 0.5, false };
	TArray<float> RockCostField;
	RockCostField.SetNumUninitialized(Grid.Num());
	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const FVector2D P = Grid.Position(X, Y);
			const double N = 0.5 + 0.5 * Noise::Fbm2D(P.X * WanderFrequency, P.Y * WanderFrequency, WanderSeed, Fbm);
			RockCostField[Grid.Index(X, Y)] = float(1.0 + Rock + Wander * FMath::Clamp(N, 0.0, 1.0));
		}
	});
	TArray<float> Cost;
	Cost.SetNumUninitialized(Grid.Num());
	auto RefreshCost = [&](const FBox2D& Box)
	{
		FIntPoint Min, Max;
		if (!Grid.CellRange(Box, Min, Max))
		{
			return;
		}
		for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
		{
			for (int32 X = Min.X; X <= Max.X; ++X)
			{
				const int32 I = Grid.Index(X, Y);
				Cost[I] = RouteEdgeDist[I] < Margin ? -1.f : (Sdf.Sample(Grid.Position(X, Y)) < 0.f ? 1.f : RockCostField[I]);
			}
		}
	};
	RefreshCost(Domain->Bounds);

	TSharedRef<FMapForgePathsData> OutPaths = MakeShared<FMapForgePathsData>();

	/** Routes Start -> Goal, carves the tunnel and emits it as a path. False if no route exists. */
	auto Dig = [&](const FVector2D& Start, const FVector2D& Goal, const FMapForgeId& Id, const FMapForgeId& From, const FMapForgeId& To)
	{
		const FIntPoint S = Grid.NearestCell(Start);
		const FIntPoint G = Grid.NearestCell(Goal);
		const int32 SI = Grid.Index(S.X, S.Y);
		const int32 GI = Grid.Index(G.X, G.Y);
		const float SavedS = Cost[SI];
		const float SavedG = Cost[GI];
		Cost[SI] = FMath::Max(Cost[SI], 1.f); // The end points may sit in the edge band; never block them.
		Cost[GI] = FMath::Max(Cost[GI], 1.f);
		TArray<FIntPoint> Cells;
		const bool bFound = Pathfinding::FindPath(Grid.SizeX, Grid.SizeY, Cost, S, G, Cells);
		Cost[SI] = SavedS;
		Cost[GI] = SavedG;
		if (!bFound || Cells.IsEmpty())
		{
			return false;
		}

		TArray<FVector2D> Line;
		Line.Add(Start);
		for (int32 K = 1; K + 1 < Cells.Num(); ++K)
		{
			Line.Add(Grid.Position(Cells[K].X, Cells[K].Y));
		}
		Line.Add(Goal);
		const TArray<int32> Kept = Geometry::SimplifyPolyline(Line, RouteCell * 0.6);
		TArray<FVector2D> Simple;
		for (const int32 K : Kept)
		{
			Simple.Add(Line[K]);
		}
		SmoothOpen(Simple, Passes);
		const TArray<FVector2D> Centre = Resample(Simple, RouteCell);

		FMapPath& Path = OutPaths->Paths.AddDefaulted_GetRef();
		Path.Id = Id;
		Path.Type = PathType;
		Path.FromNode = From;
		Path.ToNode = To;
		TArray<float> HalfWidths;
		double Along = 0.0;
		const double Lane = double(OutPaths->Paths.Num()) * 7.31; // Separates the width noise of different tunnels.
		FBox2D Box(ForceInit);
		for (int32 K = 0; K < Centre.Num(); ++K)
		{
			if (K > 0)
			{
				Along += FVector2D::Distance(Centre[K - 1], Centre[K]);
			}
			const double N = FMath::Clamp(0.5 + 0.5 * Noise::Gradient2D(Along * WidthFrequency, Lane, WidthSeed) * 1.6, 0.0, 1.0);
			const float Width = float(FMath::Lerp(WMin, WMax, N));
			FMapPathPoint& Point = Path.Points.AddDefaulted_GetRef();
			Point.Pos = Centre[K];
			Point.Width = Width;
			HalfWidths.Add(Width * 0.5f);
			Box += Centre[K];
		}
		CarvePolyline(Sdf, Centre, HalfWidths);
		RefreshCost(Box.ExpandBy(WMax + RouteCell));
		return true;
	};

	// --- Tunnels along the graph edges ----------------------------------------------------------------------------------
	int32 NumEdgeTunnels = 0;
	for (int32 E = 0; E < Graph->Edges.Num(); ++E)
	{
		const FMapForgeGraphData::FEdge& Edge = Graph->Edges[E];
		const FMapForgeGraphData::FNode* A = Graph->FindNode(Edge.From);
		const FMapForgeGraphData::FNode* B = Graph->FindNode(Edge.To);
		if (!A || !B)
		{
			Ctx.Warning(FString::Printf(TEXT("Edge %d refers to a node the graph does not have."), E));
			continue;
		}
		if (!Dig(A->Position, B->Position, Ctx.MakeId(E), Edge.From, Edge.To))
		{
			Ctx.Warning(FString::Printf(TEXT("No tunnel route for edge %d."), E));
			return EMapForgeNodeResult::Fail;
		}
		++NumEdgeTunnels;
	}

	// --- Pockets: connect cut-off floor (or fill it when it is tiny) ----------------------------------------------------
	int32 NumPocketTunnels = 0;
	int32 NumFilled = 0;
	const double SampleArea = SdfGrid.CellSize * SdfGrid.CellSize;
	for (int32 Iteration = 0; Iteration < 64; ++Iteration)
	{
		TArray<uint8> Open;
		Open.SetNumUninitialized(SdfGrid.Num());
		for (int32 I = 0; I < SdfGrid.Num(); ++I) { Open[I] = Sdf.Values[I] < 0.f ? 1 : 0; }
		TArray<int32> Labels;
		TArray<int32> Sizes;
		if (LabelComponents(SdfGrid, Open, Labels, Sizes) <= 1)
		{
			break;
		}

		// The main cave: the component of the first graph node (the entry portal comes first), else the largest.
		int32 Main = INDEX_NONE;
		if (!Graph->Nodes.IsEmpty())
		{
			const FIntPoint C = SdfGrid.NearestCell(Graph->Nodes[0].Position);
			Main = Labels[SdfGrid.Index(C.X, C.Y)];
		}
		if (Main == INDEX_NONE)
		{
			Main = 0;
			for (int32 L = 1; L < Sizes.Num(); ++L) { if (Sizes[L] > Sizes[Main]) { Main = L; } }
		}
		const int32 Pocket = Main == 0 ? 1 : 0; // Labels follow sample order: the first cut-off pocket found.

		if (!bPockets || Sizes[Pocket] * SampleArea < MinPocketCm2)
		{
			for (int32 I = 0; I < SdfGrid.Num(); ++I)
			{
				if (Labels[I] == Pocket) { Sdf.Values[I] = float(SdfGrid.CellSize * 0.5); }
			}
			RefreshCost(Domain->Bounds);
			++NumFilled;
			continue;
		}

		// From the pocket's deepest sample to the nearest main-cave sample.
		int32 Deepest = INDEX_NONE;
		for (int32 I = 0; I < SdfGrid.Num(); ++I)
		{
			if (Labels[I] == Pocket && (Deepest == INDEX_NONE || Sdf.Values[I] < Sdf.Values[Deepest])) { Deepest = I; }
		}
		const FVector2D From = SdfGrid.Position(Deepest);
		int32 Nearest = INDEX_NONE;
		double NearestD = UE_BIG_NUMBER;
		for (int32 I = 0; I < SdfGrid.Num(); ++I)
		{
			if (Labels[I] == Main)
			{
				const double D = FVector2D::DistSquared(SdfGrid.Position(I), From);
				if (D < NearestD) { NearestD = D; Nearest = I; }
			}
		}
		if (Nearest == INDEX_NONE || !Dig(From, SdfGrid.Position(Nearest), Ctx.MakeId(NumPocketTunnels, /*Salt*/ 1), FMapForgeId(), FMapForgeId()))
		{
			Ctx.Warning(TEXT("A pocket of the cave could not be connected."));
			return EMapForgeNodeResult::Fail;
		}
		++NumPocketTunnels;
	}

	// The edge band stays solid whatever was carved.
	const float Frame = float(Margin * 0.5);
	for (int32 I = 0; I < SdfGrid.Num(); ++I)
	{
		Sdf.Values[I] = FMath::Clamp(FMath::Max(Sdf.Values[I], Frame - SdfEdgeDist[I]), -MaxSdf, MaxSdf);
	}

	TSharedRef<FMapForgeDomainData> OutDomain = MakeShared<FMapForgeDomainData>();
	OutDomain->Bounds = Domain->Bounds;
	OutDomain->Boundary = Domain->Boundary;
	OutDomain->WallSDF = Sdf;
	TSharedRef<FMapForgeMaskData> OutMask = MakeShared<FMapForgeMaskData>();
	OutMask->Mask = MoveTemp(Sdf);

	Ctx.Info(FString::Printf(TEXT("%d tunnel(s) along graph edges, %d to cut-off pockets, %d tiny pocket(s) filled."), NumEdgeTunnels, NumPocketTunnels, NumFilled));
	Ctx.SetOutput(TEXT("Domain"), OutDomain);
	Ctx.SetOutput(TEXT("Paths"), OutPaths);
	Ctx.SetOutput(TEXT("WallSDF"), OutMask);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Cave Light Anchors

UMapForgeNode_CaveLightAnchors::UMapForgeNode_CaveLightAnchors()
{
	Tag = MapForgeTags::Anchor_Light;
}

void UMapForgeNode_CaveLightAnchors::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, /*bOptional*/ true);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, /*bOptional*/ true);
	Pins.AddOutput(TEXT("Anchors"), EMapForgeDataType::Anchors);
}

EMapForgeNodeResult UMapForgeNode_CaveLightAnchors::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	const TSharedPtr<const FMapForgePOIsData> POIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	if (!Domain || !Domain->HasWalls())
	{
		Ctx.Error(TEXT("Needs a Domain with cave walls (Cave Chambers / Tunnels)."));
		return EMapForgeNodeResult::Error;
	}

	const double Space = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Spacing), Spacing), 100.0);
	const double DMin = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, WallDistanceMin), WallDistanceMin), 0.0);
	const double DMax = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, WallDistanceMax), WallDistanceMax), DMin);
	const float Rad = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, LightRadius), LightRadius);
	const double POIGap = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MinDistanceFromPOIs), MinDistanceFromPOIs);
	const int32 Cap = FMath::Max(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaxLights), MaxLights), 0);
	const bool bPortals = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, bLightPortals), bLightPortals);

	TSharedRef<FMapForgeAnchorsData> Out = MakeShared<FMapForgeAnchorsData>();
	auto Add = [&](const FVector2D& P, const FVector2D& Facing)
	{
		FMapAnchor& Anchor = Out->Anchors.AddDefaulted_GetRef();
		Anchor.Id = Ctx.MakeId(Out->Anchors.Num() - 1);
		Anchor.Tag = Tag;
		Anchor.Transform = NodeUtil::MakePlanarTransform(P, Facing.IsZero() ? FVector2D(1.0, 0.0) : Facing);
		Anchor.Radius = Rad;
	};
	auto FarFromLights = [&](const FVector2D& P)
	{
		return !Out->Anchors.ContainsByPredicate([&](const FMapAnchor& A) { return FVector2D::DistSquared(NodeUtil::Pos2D(A.Transform), P) < Space * Space; });
	};

	// Next to each portal (beside it, so the light does not sit in the doorway).
	if (bPortals && Portals)
	{
		for (const FMapPortal& Portal : Portals->Portals)
		{
			const FVector2D P = NodeUtil::Pos2D(Portal.Transform);
			const FVector2D F = NodeUtil::Forward2D(Portal.Transform);
			FVector2D Spot = P + FVector2D(-F.Y, F.X) * 350.0 + F * 150.0;
			if (!Domain->IsInside(Spot))
			{
				Spot = P + F * 300.0;
			}
			if (Out->Anchors.Num() < Cap && Domain->IsInside(Spot))
			{
				Add(Spot, F);
			}
		}
	}

	// Candidates: wall-grid samples in the wanted distance band from a wall, visited in a seeded order.
	const FMapForgeGrid Grid = FMapForgeGrid::FromMask(Domain->WallSDF);
	TArray<int32> Candidates;
	for (int32 I = 0; I < Grid.Num(); ++I)
	{
		const double D = -Domain->WallSDF.Values[I];
		if (D >= DMin && D <= DMax && Domain->IsInside(Grid.Position(I)))
		{
			Candidates.Add(I);
		}
	}
	FRandomStream& Random = Ctx.GetRandom();
	for (int32 I = Candidates.Num() - 1; I > 0; --I)
	{
		Candidates.Swap(I, Random.RandRange(0, I));
	}
	for (const int32 I : Candidates)
	{
		if (Out->Anchors.Num() >= Cap)
		{
			break;
		}
		const FVector2D P = Grid.Position(I);
		if (!FarFromLights(P))
		{
			continue;
		}
		if (POIs && POIs->POIs.ContainsByPredicate([&](const FMapPOI& POI) { return NodeUtil::DistanceToFootprint(POI, P) < POIGap; }))
		{
			continue;
		}
		Add(P, Domain->GetWallNormal(P));
	}

	Ctx.SetOutput(TEXT("Anchors"), Out);
	return EMapForgeNodeResult::Success;
}
