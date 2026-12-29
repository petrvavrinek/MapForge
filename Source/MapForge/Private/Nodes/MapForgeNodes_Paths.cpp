#include "Nodes/MapForgeNodes_Paths.h"

#include "Async/ParallelFor.h"
#include "Graph/MapForgeNodeContext.h"
#include "MapForgeGameplayTags.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgeNoise.h"
#include "Util/MapForgePathfinding.h"
#include "Util/MapForgeRaster.h"

namespace UE::MapForge::PathNodes
{
	/** Where a polyline crosses itself, the loop between the two crossing segments is left out: it goes straight on from the crossing. */
	static void CutLoops(TArray<FVector2D>& Points)
	{
		for (int32 I = 0; I + 1 < Points.Num(); ++I)
		{
			for (int32 J = Points.Num() - 2; J >= I + 2; --J)
			{
				FVector2D Hit;
				double T = 0.0, U = 0.0;
				if (Geometry::SegmentIntersection(Points[I], Points[I + 1], Points[J], Points[J + 1], Hit, T, U))
				{
					Points[I + 1] = Hit;
					Points.RemoveAt(I + 2, J - I - 1);
					break;
				}
			}
		}
	}

	/** Every path from a multi input, in link order. */
	TArray<const FMapPath*> GatherPaths(const TArray<TSharedRef<const FMapForgePathsData>>& Inputs)
	{
		TArray<const FMapPath*> Out;
		for (const TSharedRef<const FMapForgePathsData>& In : Inputs)
		{
			for (const FMapPath& P : In->Paths) { Out.Add(&P); }
		}
		return Out;
	}

	/** Height gradient (dh/dx, dh/dy) by central differences. */
	FVector2D HeightGradient(const FMapHeightField& HF, const FVector2D& P, double H)
	{
		return FVector2D(
			(HF.SampleHeight(P + FVector2D(H, 0.0)) - HF.SampleHeight(P - FVector2D(H, 0.0))) / (2.0 * H),
			(HF.SampleHeight(P + FVector2D(0.0, H)) - HF.SampleHeight(P - FVector2D(0.0, H))) / (2.0 * H));
	}

	/** Nearest walkable cell within a few rings, or INDEX_NONE coordinates. */
	FIntPoint NearestWalkable(const FMapForgeGrid& Grid, TConstArrayView<float> Cost, const FVector2D& P, int32 MaxRing = 6)
	{
		const FIntPoint C = Grid.NearestCell(P);
		for (int32 Ring = 0; Ring <= MaxRing; ++Ring)
		{
			FIntPoint Best(INDEX_NONE, INDEX_NONE);
			double BestDist = UE_BIG_NUMBER;
			for (int32 DY = -Ring; DY <= Ring; ++DY)
			{
				for (int32 DX = -Ring; DX <= Ring; ++DX)
				{
					if (FMath::Max(FMath::Abs(DX), FMath::Abs(DY)) != Ring) { continue; }
					const FIntPoint N = C + FIntPoint(DX, DY);
					if (!Grid.Contains(N.X, N.Y) || Cost[Grid.Index(N.X, N.Y)] < 0.f) { continue; }
					const double D = FVector2D::DistSquared(Grid.Position(N.X, N.Y), P);
					if (D < BestDist) { BestDist = D; Best = N; }
				}
			}
			if (Best.X != INDEX_NONE)
			{
				return Best;
			}
		}
		return FIntPoint(INDEX_NONE, INDEX_NONE);
	}

	/** Added to the cost of cells in and right around a POI that roads pass beside: a route crosses them only if there is no other way. */
	constexpr float RoadsideKeepOutCost = 1000.f;

	/**
	 * POIs with a Roadside: makes their surroundings expensive in Cost and moves the meeting point of those on a through route out to the road.
	 * The meeting point lies on the side the neighbours are on, at a seeded gap from the footprint, so the road passes without a big detour.
	 * Returns the node indices whose meeting point moved (they need a branch path to the POI itself).
	 */
	TArray<int32> PlaceRoadsides(FMapForgeNodeContext& Ctx, const FMapForgeGraphData& Graph, const FMapForgeGrid& Grid, TArray<float>& Cost,
		TFunctionRef<float(const FGameplayTag&)> WidthOf, TArray<FVector2D>& MeetingPoints)
	{
		TArray<int32> Moved;
		float WidestRoad = 0.f;
		for (const FMapForgeGraphData::FEdge& Edge : Graph.Edges) { WidestRoad = FMath::Max(WidestRoad, WidthOf(Edge.Type)); }

		auto ForCellsAround = [&Grid](const FVector2D& Center, double Radius, TFunctionRef<void(int32, const FVector2D&, double)> Visit)
		{
			const FIntPoint C = Grid.NearestCell(Center);
			const int32 Reach = FMath::CeilToInt32(Radius / Grid.CellSize) + 1;
			for (int32 Y = FMath::Max(C.Y - Reach, 0); Y <= FMath::Min(C.Y + Reach, Grid.SizeY - 1); ++Y)
			{
				for (int32 X = FMath::Max(C.X - Reach, 0); X <= FMath::Min(C.X + Reach, Grid.SizeX - 1); ++X)
				{
					const FVector2D P = Grid.Position(X, Y);
					const double Distance = FVector2D::Distance(P, Center);
					if (Distance <= Radius) { Visit(Grid.Index(X, Y), P, Distance); }
				}
			}
		};

		// Distance from the POI's centre that a road's centreline keeps.
		auto KeepOut = [WidestRoad](const FMapForgeGraphData::FNode& Node) { return double(Node.Radius) + Node.Roadside.GapMin + WidestRoad * 0.5; };
		for (const FMapForgeGraphData::FNode& Node : Graph.Nodes)
		{
			if (Node.Roadside.bBesideRoad)
			{
				ForCellsAround(Node.Position, KeepOut(Node), [&Cost](int32 I, const FVector2D&, double)
				{
					if (Cost[I] >= 0.f && Cost[I] < RoadsideKeepOutCost) { Cost[I] += RoadsideKeepOutCost; }
				});
			}
		}

		for (int32 N = 0; N < Graph.Nodes.Num(); ++N)
		{
			const FMapForgeGraphData::FNode& Node = Graph.Nodes[N];
			if (!Node.Roadside.bBesideRoad)
			{
				continue;
			}
			TArray<FVector2D> Neighbours;
			for (const FMapForgeGraphData::FEdge& Edge : Graph.Edges)
			{
				if (const FMapForgeGraphData::FNode* Other = Edge.From == Node.Id ? Graph.FindNode(Edge.To) : (Edge.To == Node.Id ? Graph.FindNode(Edge.From) : nullptr))
				{
					Neighbours.Add(Other->Position);
				}
			}
			if (Neighbours.Num() < 2)
			{
				continue; // The end of a path: nothing passes, the path leads straight to the POI.
			}
			const double Keep = KeepOut(Node);
			const double Wanted = Keep + Ctx.GetRandom().GetFraction() * (Node.Roadside.GapMax - Node.Roadside.GapMin);
			double BestScore = UE_BIG_NUMBER;
			ForCellsAround(Node.Position, Wanted + Grid.CellSize, [&](int32 I, const FVector2D& P, double Distance)
			{
				if (Cost[I] < 0.f || Cost[I] >= RoadsideKeepOutCost || Distance <= Keep || Distance < Wanted - Grid.CellSize)
				{
					return;
				}
				double Score = double(Cost[I]) * Grid.CellSize; // Prefer easy ground (a road, not a slope) over a few metres of detour.
				for (const FVector2D& Neighbour : Neighbours) { Score += FVector2D::Distance(P, Neighbour); }
				if (Score < BestScore)
				{
					BestScore = Score;
					MeetingPoints[N] = P;
				}
			});
			if (BestScore < UE_BIG_NUMBER)
			{
				Moved.Add(N);
			}
			else
			{
				Ctx.Warning(FString::Printf(TEXT("No room for a road beside POI %s: the road runs to its centre."), *Node.Id.ToString()));
			}
		}
		return Moved;
	}
}

// Route Paths

UMapForgeNode_RoutePaths::UMapForgeNode_RoutePaths()
{
	FMapForgePathWidth& Road = Widths.AddDefaulted_GetRef();
	Road.Type = MapForgeTags::Path_Road;
	Road.Width = 600.f;
	FMapForgePathWidth& Trail = Widths.AddDefaulted_GetRef();
	Trail.Type = MapForgeTags::Path_Trail;
	Trail.Width = 320.f;
}

void UMapForgeNode_RoutePaths::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Graph"), EMapForgeDataType::Graph);
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("HeightField"), EMapForgeDataType::HeightField, /*bOptional*/ true);
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions, true);
	Pins.AddInput(TEXT("CostMasks"), EMapForgeDataType::Mask, true, /*bMulti*/ true);
	Pins.AddOutput(TEXT("Paths"), EMapForgeDataType::Paths);
	Pins.AddOutput(TEXT("CostMask"), EMapForgeDataType::Mask);
}

EMapForgeNodeResult UMapForgeNode_RoutePaths::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeGraphData> GraphData = Ctx.GetInput<FMapForgeGraphData>(TEXT("Graph"));
	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	const TSharedPtr<const FMapForgeHeightFieldData> Height = Ctx.GetInput<FMapForgeHeightFieldData>(TEXT("HeightField"));
	const TSharedPtr<const FMapForgeRegionsData> Regions = Ctx.GetInput<FMapForgeRegionsData>(TEXT("Regions"));
	const TArray<TSharedRef<const FMapForgeMaskData>> Masks = Ctx.GetInputs<FMapForgeMaskData>(TEXT("CostMasks"));
	if (!GraphData || !Domain || !Domain->Bounds.bIsValid)
	{
		Ctx.Error(TEXT("Missing Graph or Domain."));
		return EMapForgeNodeResult::Error;
	}

	const double Cell = FMath::Max<double>(CellSize, 50.0);
	const double Base = FMath::Max<double>(BaseCost, 1.0);
	const double SlopeW = SlopeWeight;
	const double SlopeMax = MaxSlope;
	const double Margin = BoundaryMargin;
	const double MarginCost = BoundaryCost;
	const double Reuse = FMath::Clamp<double>(ReuseFactor, 0.0, 1.0);
	const bool bShare = bShareSegments;

	const FMapForgeGrid Grid = FMapForgeGrid::FromBounds(Domain->Bounds, Cell);
	if (int64(Grid.SizeX) * Grid.SizeY > 4ll * 1024 * 1024)
	{
		Ctx.Error(FString::Printf(TEXT("Routing grid %d x %d is too large; increase CellSize."), Grid.SizeX, Grid.SizeY));
		return EMapForgeNodeResult::Error;
	}

	// Cost field.
	TArray<uint8> Inside;
	Domain->RasterizeInside(Grid, Inside); // Boundary, and cave walls if the domain has them.
	TArray<uint8> Outside;
	Outside.SetNumUninitialized(Grid.Num());
	for (int32 I = 0; I < Grid.Num(); ++I) { Outside[I] = Inside[I] ? 0 : 1; }
	const TArray<float> BoundaryDistance = Raster::DistanceTransform(Grid, Outside);

	TArray<const FMapMask*> CostMaskPtrs;
	for (const FMapForgeMaskCost& MC : MaskCosts)
	{
		const TSharedRef<const FMapForgeMaskData>* Found = Masks.FindByPredicate([&MC](const TSharedRef<const FMapForgeMaskData>& M) { return M->Mask.Name == MC.MaskName; });
		if (!Found)
		{
			Ctx.Warning(FString::Printf(TEXT("Mask cost '%s': no such mask on CostMasks."), *MC.MaskName.ToString()));
		}
		CostMaskPtrs.Add(Found ? &(*Found)->Mask : nullptr);
	}

	TOptional<NodeUtil::FRegionLookup> Lookup;
	if (Regions && RegionCosts.Num() > 0)
	{
		Lookup.Emplace(Regions->Regions);
	}

	TArray<float> Cost;
	Cost.SetNumUninitialized(Grid.Num());
	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const int32 I = Grid.Index(X, Y);
			if (!Inside[I])
			{
				Cost[I] = -1.f;
				continue;
			}
			const FVector2D P = Grid.Position(X, Y);
			double C = Base;
			if (Height)
			{
				const double Slope = PathNodes::HeightGradient(Height->HeightField, P, Cell * 0.5).Size();
				if (Slope > SlopeMax)
				{
					Cost[I] = -1.f;
					continue;
				}
				C += SlopeW * Slope;
			}
			if (BoundaryDistance[I] < Margin)
			{
				C += MarginCost * (1.0 - BoundaryDistance[I] / Margin);
			}
			bool bBlocked = false;
			for (int32 M = 0; M < MaskCosts.Num(); ++M)
			{
				if (const FMapMask* Mask = CostMaskPtrs[M])
				{
					const double V = Mask->Sample(P);
					bBlocked |= V > MaskCosts[M].BlockAbove;
					C += MaskCosts[M].Weight * V;
				}
			}
			if (Lookup)
			{
				if (const FMapRegion* Region = Lookup->FindRegion(P))
				{
					for (const FMapForgeRegionCost& RC : RegionCosts)
					{
						if (Region->Tags.HasTag(RC.Tag))
						{
							bBlocked |= RC.bImpassable;
							C += RC.Cost;
						}
					}
				}
			}
			Cost[I] = bBlocked ? -1.f : float(C);
		}
	});

	auto WidthOf = [&](const FGameplayTag& Type)
	{
		const FMapForgePathWidth* W = Widths.FindByPredicate([&Type](const FMapForgePathWidth& E) { return E.Type == Type; });
		return W ? W->Width : DefaultWidth;
	};

	// Wider types first, then shorter edges first.
	TArray<int32> Order;
	for (int32 I = 0; I < GraphData->Edges.Num(); ++I) { Order.Add(I); }
	auto EdgeLength = [&](int32 I)
	{
		const FMapForgeGraphData::FNode* A = GraphData->FindNode(GraphData->Edges[I].From);
		const FMapForgeGraphData::FNode* B = GraphData->FindNode(GraphData->Edges[I].To);
		return A && B ? FVector2D::Distance(A->Position, B->Position) : 0.0;
	};
	Order.Sort([&](int32 A, int32 B)
	{
		const float WA = WidthOf(GraphData->Edges[A].Type);
		const float WB = WidthOf(GraphData->Edges[B].Type);
		if (WA != WB) { return WA > WB; }
		const double LA = EdgeLength(A);
		const double LB = EdgeLength(B);
		return LA != LB ? LA < LB : A < B;
	});

	// Where the routes meet each graph node: its own position, or a point beside the POI for a road that passes it.
	TArray<FVector2D> MeetingPoints;
	for (const FMapForgeGraphData::FNode& Node : GraphData->Nodes) { MeetingPoints.Add(Node.Position); }
	const TArray<int32> PassedPOIs = PathNodes::PlaceRoadsides(Ctx, *GraphData, Grid, Cost, WidthOf, MeetingPoints);

	TArray<int32> Owner;
	Owner.Init(INDEX_NONE, Grid.Num());
	TSharedRef<FMapForgePathsData> Out = MakeShared<FMapForgePathsData>();
	int32 NumFailed = 0;

	// The walkable cells around each portal, for the routes that only pass by.
	constexpr float NearPortalCost = 1000.f;
	TArray<TPair<FMapForgeId, TArray<int32>>> PortalCells;
	if (PortalClearance > 0.f)
	{
		for (const FMapForgeGraphData::FNode& Node : GraphData->Nodes)
		{
			if (!Node.bIsPortal)
			{
				continue;
			}
			TArray<int32>& Near = PortalCells.Emplace_GetRef(Node.Id, TArray<int32>()).Value;
			for (int32 I = 0; I < Grid.Num(); ++I)
			{
				if (Cost[I] >= 0.f && FVector2D::Distance(Grid.Position(I), Node.Position) < PortalClearance)
				{
					Near.Add(I);
				}
			}
		}
	}

	auto RouteEdge = [&](const FMapForgeGraphData::FEdge& Edge, const FVector2D& FromPos, const FVector2D& ToPos, int32 PathOwner)
	{
		TArray<TPair<int32, float>> Original;
		for (const TPair<FMapForgeId, TArray<int32>>& Portal : PortalCells)
		{
			if (Portal.Key == Edge.From || Portal.Key == Edge.To)
			{
				continue;
			}
			for (const int32 I : Portal.Value)
			{
				Original.Emplace(I, Cost[I]);
				Cost[I] += NearPortalCost;
			}
		}
		const FIntPoint Start = PathNodes::NearestWalkable(Grid, Cost, FromPos);
		const FIntPoint Goal = PathNodes::NearestWalkable(Grid, Cost, ToPos);
		TArray<FIntPoint> Cells;
		const bool bFound = Start.X != INDEX_NONE && Goal.X != INDEX_NONE && Pathfinding::FindPath(Grid.SizeX, Grid.SizeY, Cost, Start, Goal, Cells);
		// Backwards: a cell near two portals was raised twice.
		for (int32 I = Original.Num() - 1; I >= 0; --I)
		{
			Cost[Original[I].Key] = Original[I].Value;
		}
		if (!bFound)
		{
			++NumFailed;
			Ctx.Warning(FString::Printf(TEXT("No route between %s and %s."), *Edge.From.ToString(), *Edge.To.ToString()));
			return;
		}

		const float W = WidthOf(Edge.Type);
		auto EmitRun = [&](int32 First, int32 Last)
		{
			if (Last - First < 1)
			{
				return;
			}
			FMapPath& Path = Out->Paths.AddDefaulted_GetRef();
			Path.Id = Ctx.MakeId(Out->Paths.Num() - 1);
			Path.Type = Edge.Type;
			Path.FromNode = Edge.From;
			Path.ToNode = Edge.To;
			// Exact node positions at the true ends, grid cells in between.
			for (int32 I = First; I <= Last; ++I)
			{
				FMapPathPoint& Pt = Path.Points.AddDefaulted_GetRef();
				Pt.Pos = I == 0 ? FromPos : (I == Cells.Num() - 1 ? ToPos : Grid.Position(Cells[I].X, Cells[I].Y));
				Pt.Width = W;
			}
		};

		if (!bShare)
		{
			EmitRun(0, Cells.Num() - 1);
		}
		else
		{
			// Split into runs of cells no earlier route owns, each extended by one shared cell to stay connected.
			int32 RunStart = INDEX_NONE;
			for (int32 I = 0; I <= Cells.Num(); ++I)
			{
				const bool bNew = I < Cells.Num() && Owner[Grid.Index(Cells[I].X, Cells[I].Y)] == INDEX_NONE;
				if (bNew && RunStart == INDEX_NONE)
				{
					RunStart = I;
				}
				else if (!bNew && RunStart != INDEX_NONE)
				{
					EmitRun(FMath::Max(RunStart - 1, 0), FMath::Min(I, Cells.Num() - 1));
					RunStart = INDEX_NONE;
				}
			}
		}

		for (const FIntPoint& C : Cells)
		{
			const int32 I = Grid.Index(C.X, C.Y);
			if (Owner[I] == INDEX_NONE)
			{
				Owner[I] = PathOwner;
			}
			Cost[I] = float(FMath::Max(1.0, Cost[I] * Reuse));
		}
	};

	for (const int32 EdgeIndex : Order)
	{
		if (Ctx.IsCancelled())
		{
			return EMapForgeNodeResult::Error;
		}
		const FMapForgeGraphData::FEdge& Edge = GraphData->Edges[EdgeIndex];
		const FMapForgeGraphData::FNode* From = GraphData->FindNode(Edge.From);
		const FMapForgeGraphData::FNode* To = GraphData->FindNode(Edge.To);
		if (!From || !To)
		{
			Ctx.Error(TEXT("Graph edge references a missing node."));
			return EMapForgeNodeResult::Error;
		}
		RouteEdge(Edge, MeetingPoints[From - GraphData->Nodes.GetData()], MeetingPoints[To - GraphData->Nodes.GetData()], EdgeIndex);
	}

	// A short branch path leads from the passing road into each POI beside it.
	for (const int32 NodeIndex : PassedPOIs)
	{
		const FMapForgeGraphData::FNode& Node = GraphData->Nodes[NodeIndex];
		FMapForgeGraphData::FEdge Spur;
		Spur.From = Node.Id;
		Spur.To = Node.Id;
		Spur.Type = Node.SpurType;
		RouteEdge(Spur, MeetingPoints[NodeIndex], Node.Position, GraphData->Edges.Num() + NodeIndex);
	}

	if (NumFailed > 0)
	{
		return EMapForgeNodeResult::Fail; // An unreachable POI/portal: retry with another layout.
	}

	// Cost mask for the preview: 0 = BaseCost, 1 = blocked or very expensive.
	TArray<float> CostValues;
	CostValues.SetNumUninitialized(Grid.Num());
	for (int32 I = 0; I < Grid.Num(); ++I)
	{
		CostValues[I] = Cost[I] < 0.f ? 1.f : float(FMath::Clamp((Cost[I] - Base) / (Base * 8.0), 0.0, 1.0));
	}
	TSharedRef<FMapForgeMaskData> CostMask = MakeShared<FMapForgeMaskData>();
	CostMask->Mask = Raster::MakeMask(TEXT("PathCost"), Grid, MoveTemp(CostValues));

	Ctx.SetOutput(TEXT("Paths"), Out);
	Ctx.SetOutput(TEXT("CostMask"), CostMask);
	return EMapForgeNodeResult::Success;
}

// River

UMapForgeNode_River::UMapForgeNode_River()
{
	BridgedPathTypes.AddTag(MapForgeTags::Path_Road);
	BridgedPathTypes.AddTag(MapForgeTags::Path_Trail);
}

void UMapForgeNode_River::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("HeightField"), EMapForgeDataType::HeightField);
	Pins.AddInput(TEXT("Roads"), EMapForgeDataType::Paths, true, true);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, true);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, true);
	Pins.AddOutput(TEXT("Rivers"), EMapForgeDataType::Paths);
	Pins.AddOutput(TEXT("Bridges"), EMapForgeDataType::Anchors);
}

EMapForgeNodeResult UMapForgeNode_River::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	const TSharedPtr<const FMapForgeHeightFieldData> Height = Ctx.GetInput<FMapForgeHeightFieldData>(TEXT("HeightField"));
	const TArray<const FMapPath*> Roads = PathNodes::GatherPaths(Ctx.GetInputs<FMapForgePathsData>(TEXT("Roads")));
	const TSharedPtr<const FMapForgePOIsData> POIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	if (!Domain || !Domain->Bounds.bIsValid || !Height || !Height->HeightField.IsValid())
	{
		Ctx.Error(TEXT("Missing Domain or HeightField."));
		return EMapForgeNodeResult::Error;
	}

	const FMapHeightField& HF = Height->HeightField;
	const int32 NumRivers = FMath::Clamp(Count, 0, 16);
	const double W0 = Width;
	const double WGrow = WidthGrowth;
	const double Step = FMath::Max<double>(StepLength, 50.0);
	const double Keep = FMath::Clamp<double>(Momentum, 0.0, 1.0);
	const double Downhill = DownhillWeight;
	const double Meander = MeanderStrength;
	const double MeanderFreq = 1.0 / FMath::Max<double>(MeanderWavelength, 100.0);
	const double Climb = MaxClimb;
	const double LakeR = LakeRadius;
	const double MinLen = MinLength;
	const double Avoid = AvoidMargin;

	// Obstacles: POI footprints and portals (+ the river's own half width + margin).
	struct FObstacle { FVector2D Pos; double Radius; };
	TArray<FObstacle> Obstacles;
	if (POIs)
	{
		for (const FMapPOI& P : POIs->POIs) { Obstacles.Add({ NodeUtil::Pos2D(P.Transform), NodeUtil::FootprintRadius(P.Footprint) + Avoid + (W0 + WGrow) * 0.5 }); }
	}
	if (Portals)
	{
		for (const FMapPortal& P : Portals->Portals) { Obstacles.Add({ NodeUtil::Pos2D(P.Transform), Avoid + (W0 + WGrow) * 0.5 }); }
	}
	auto IsClear = [&](const FVector2D& P)
	{
		return !Obstacles.ContainsByPredicate([&P](const FObstacle& O) { return FVector2D::DistSquared(O.Pos, P) < O.Radius * O.Radius; });
	};

	const TArray<FVector2D> Outline = Domain->Boundary.Num() >= 3 ? Domain->Boundary : Geometry::MakeBoxPolygon(Domain->Bounds);
	const FVector2D Center = Geometry::Centroid(Outline);
	const double Diagonal = Domain->Bounds.GetSize().Size();
	FRandomStream& Random = Ctx.GetRandom();

	TSharedRef<FMapForgePathsData> Rivers = MakeShared<FMapForgePathsData>();
	TSharedRef<FMapForgeAnchorsData> Bridges = MakeShared<FMapForgeAnchorsData>();

	for (int32 RiverIndex = 0; RiverIndex < NumRivers; ++RiverIndex)
	{
		TArray<FVector2D> Best;
		bool bBestLake = false;
		double BestLength = -1.0;

		for (int32 SourceTry = 0; SourceTry < 8; ++SourceTry)
		{
			// Source and initial heading.
			FVector2D Pos;
			FVector2D Dir;
			if (Source == EMapForgeRiverSource::MapEdge)
			{
				const FVector2D OnEdge = Outline[Random.RandHelper(Outline.Num())];
				Dir = (Center - OnEdge).GetSafeNormal().GetRotated(Random.FRandRange(-35.f, 35.f));
				Pos = OnEdge - Dir * Step * 2.0; // Start just outside.
			}
			else
			{
				double BestH = -UE_BIG_NUMBER;
				Pos = Center;
				for (int32 C = 0; C < 64; ++C)
				{
					const FVector2D P = NodeUtil::RandomPointInPolygon(Outline, Random);
					const double H = HF.SampleHeight(P);
					if (IsClear(P) && H > BestH) { BestH = H; Pos = P; }
				}
				Dir = -PathNodes::HeightGradient(HF, Pos, Step).GetSafeNormal();
				if (Dir.IsNearlyZero()) { Dir = (Center - Pos).GetSafeNormal(); }
			}
			const uint32 MeanderSeed = Random.GetUnsignedInt();

			TArray<FVector2D> Points = { Pos };
			bool bEnteredMap = Source == EMapForgeRiverSource::HighGround;
			bool bLake = false;
			double MinH = UE_BIG_NUMBER;
			int32 MinIndex = 0;
			const int32 MaxSteps = FMath::CeilToInt32(3.0 * Diagonal / Step);
			for (int32 S = 0; S < MaxSteps; ++S)
			{
				const bool bInside = Domain->IsInside(Pos);
				if (bInside)
				{
					bEnteredMap = true;
				}
				else if (bEnteredMap)
				{
					break; // Left the map: ends at the edge.
				}

				if (bInside)
				{
					const double H = HF.SampleHeight(Pos);
					if (H < MinH) { MinH = H; MinIndex = Points.Num() - 1; }
					else if (H > MinH + Climb)
					{
						Points.SetNum(MinIndex + 1); // Back to the lowest point: a lake.
						bLake = true;
						break;
					}
				}

				const FVector2D Down = -PathNodes::HeightGradient(HF, Pos, Step);
				const double Slope = Down.Size();
				FVector2D Want = Dir * Keep;
				if (bInside && Slope > 1e-4)
				{
					Want += Down / Slope * Downhill * FMath::Min(1.0, Slope / 0.05);
				}
				const double Along = double(Points.Num()) * Step;
				Want += FVector2D(-Dir.Y, Dir.X) * Meander * Noise::Gradient2D(Along * MeanderFreq, 0.37, MeanderSeed) * 2.0;
				for (const FObstacle& O : Obstacles)
				{
					const FVector2D Away = Pos - O.Pos;
					const double D = Away.Size();
					if (D < O.Radius * 1.6 && D > 1.0)
					{
						Want += Away / D * 2.0 * (1.0 - D / (O.Radius * 1.6));
					}
				}
				if (!bInside && !bEnteredMap)
				{
					Want = Dir; // Still entering: go straight.
				}
				Dir = Want.GetSafeNormal();
				if (Dir.IsNearlyZero())
				{
					bLake = true;
					break;
				}
				Pos += Dir * Step;

				/**
				 * Flat ground does not pull the river anywhere, so its meanders can curl it back into its own course.
				 * It ends there in a lake instead: the loop is cut off and the lake lies inside it (or at its start if the loop is wide).
				 */
				const double LoopGap = (W0 + WGrow) * 2.0;
				const int32 LoopSkip = FMath::CeilToInt32(LoopGap * 2.0 / Step);
				const int32 LoopStart = Points.IndexOfByPredicate([&Pos, LoopGap](const FVector2D& P) { return FVector2D::DistSquared(P, Pos) < LoopGap * LoopGap; });
				if (LoopStart != INDEX_NONE && LoopStart < Points.Num() - LoopSkip)
				{
					FVector2D LoopCenter = FVector2D::ZeroVector;
					for (int32 I = LoopStart; I < Points.Num(); ++I) { LoopCenter += Points[I]; }
					LoopCenter /= double(Points.Num() - LoopStart);
					Points.SetNum(LoopStart + 1);
					if (FVector2D::Distance(LoopCenter, Points.Last()) < LakeR) { Points.Add(LoopCenter); }
					bLake = true;
					break;
				}
				Points.Add(Pos);
			}

			PathNodes::CutLoops(Points);
			double Length = 0.0;
			for (int32 I = 1; I < Points.Num(); ++I) { Length += FVector2D::Distance(Points[I - 1], Points[I]); }
			const bool bTouchesObstacle = Points.ContainsByPredicate([&](const FVector2D& P)
			{
				return Obstacles.ContainsByPredicate([&P, Avoid](const FObstacle& O) { return FVector2D::DistSquared(O.Pos, P) < FMath::Square(O.Radius - Avoid * 0.5); });
			});
			const double Score = bTouchesObstacle ? Length * 0.1 : Length;
			if (Score > BestLength)
			{
				BestLength = Score;
				Best = MoveTemp(Points);
				bBestLake = bLake;
			}
			if (Length >= MinLen && !bTouchesObstacle)
			{
				break;
			}
		}

		if (Best.Num() < 2)
		{
			continue;
		}

		const int32 Index = Rivers->Paths.Num();
		FMapPath& River = Rivers->Paths.AddDefaulted_GetRef();
		River.Id = Ctx.MakeId(Index);
		River.Type = MapForgeTags::Path_River;
		for (int32 I = 0; I < Best.Num(); ++I)
		{
			FMapPathPoint& Pt = River.Points.AddDefaulted_GetRef();
			Pt.Pos = Best[I];
			Pt.Width = float(W0 + WGrow * double(I) / double(Best.Num() - 1));
		}

		if (bBestLake)
		{
			FMapPath& Lake = Rivers->Paths.AddDefaulted_GetRef();
			Lake.Id = Ctx.MakeId(Rivers->Paths.Num() - 1);
			Lake.Type = MapForgeTags::Path_Lake;
			Lake.bClosed = true;
			const FVector2D LakeCenter = Best.Last();
			const uint32 LakeSeed = Random.GetUnsignedInt();
			constexpr int32 LakePoints = 28;
			for (int32 I = 0; I < LakePoints; ++I)
			{
				const double A = UE_DOUBLE_TWO_PI * I / LakePoints;
				const double R = LakeR * (0.75 + 0.35 * Noise::Gradient2D(FMath::Cos(A) * 1.5, FMath::Sin(A) * 1.5, LakeSeed));
				FMapPathPoint& Pt = Lake.Points.AddDefaulted_GetRef();
				Pt.Pos = LakeCenter + FVector2D(FMath::Cos(A), FMath::Sin(A)) * R;
				Pt.Width = 0.f;
			}
		}
	}

	if (Rivers->Paths.Num() < NumRivers)
	{
		Ctx.Warning(FString::Printf(TEXT("Generated %d of %d rivers."), Rivers->Paths.Num(), NumRivers));
	}

	// Bridges where bridged roads cross a river.
	for (const FMapPath& River : Rivers->Paths)
	{
		if (River.Type != MapForgeTags::Path_River)
		{
			continue;
		}
		for (const FMapPath* Road : Roads)
		{
			if (!NodeUtil::PassesTagFilter(Road->Type, BridgedPathTypes, FGameplayTagContainer()))
			{
				continue;
			}
			TArray<FVector2D> Placed;
			for (int32 RI = 0; RI + 1 < River.Points.Num(); ++RI)
			{
				for (int32 RoadI = 0; RoadI + 1 < Road->Points.Num(); ++RoadI)
				{
					FVector2D Hit;
					double T, U;
					if (!Geometry::SegmentIntersection(River.Points[RI].Pos, River.Points[RI + 1].Pos, Road->Points[RoadI].Pos, Road->Points[RoadI + 1].Pos, Hit, T, U))
					{
						continue;
					}
					if (Placed.ContainsByPredicate([&Hit](const FVector2D& P) { return FVector2D::DistSquared(P, Hit) < 1500.0 * 1500.0; }))
					{
						continue;
					}
					Placed.Add(Hit);
					FMapAnchor& Bridge = Bridges->Anchors.AddDefaulted_GetRef();
					Bridge.Id = Ctx.MakeId(Bridges->Anchors.Num() - 1, /*Salt*/ 1);
					Bridge.Tag = MapForgeTags::Anchor_Bridge;
					Bridge.Transform = NodeUtil::MakePlanarTransform(Hit, Road->Points[RoadI + 1].Pos - Road->Points[RoadI].Pos);
					const float RiverWidth = FMath::Lerp(River.Points[RI].Width, River.Points[RI + 1].Width, float(T));
					Bridge.Radius = RiverWidth * 0.5f + Road->Points[RoadI].Width;
				}
			}
		}
	}

	Ctx.SetOutput(TEXT("Rivers"), Rivers);
	Ctx.SetOutput(TEXT("Bridges"), Bridges);
	return EMapForgeNodeResult::Success;
}

// Smooth Paths

void UMapForgeNode_SmoothPaths::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths);
	Pins.AddOutput(TEXT("Paths"), EMapForgeDataType::Paths);
}

EMapForgeNodeResult UMapForgeNode_SmoothPaths::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePathsData> In = Ctx.GetInput<FMapForgePathsData>(TEXT("Paths"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Paths."));
		return EMapForgeNodeResult::Error;
	}
	const int32 NumIterations = FMath::Clamp(Iterations, 0, 6);

	TSharedRef<FMapForgePathsData> Out = MakeShared<FMapForgePathsData>(*In);
	for (FMapPath& Path : Out->Paths)
	{
		if (!NodeUtil::PassesTagFilter(Path.Type, Types, FGameplayTagContainer()))
		{
			continue;
		}
		for (int32 Iteration = 0; Iteration < NumIterations; ++Iteration)
		{
			const TArray<FMapPathPoint>& Src = Path.Points;
			const int32 Num = Src.Num();
			if (Num < 3)
			{
				break;
			}
			TArray<FMapPathPoint> Dst;
			Dst.Reserve(Num * 2);
			auto Mix = [](const FMapPathPoint& A, const FMapPathPoint& B, float T)
			{
				FMapPathPoint P;
				P.Pos = FMath::Lerp(A.Pos, B.Pos, double(T));
				P.Width = FMath::Lerp(A.Width, B.Width, T);
				return P;
			};
			if (Path.bClosed)
			{
				for (int32 I = 0; I < Num; ++I)
				{
					const FMapPathPoint& A = Src[I];
					const FMapPathPoint& B = Src[(I + 1) % Num];
					Dst.Add(Mix(A, B, 0.25f));
					Dst.Add(Mix(A, B, 0.75f));
				}
			}
			else
			{
				Dst.Add(Src[0]);
				for (int32 I = 0; I + 1 < Num; ++I)
				{
					const FMapPathPoint& A = Src[I];
					const FMapPathPoint& B = Src[I + 1];
					if (I > 0) { Dst.Add(Mix(A, B, 0.25f)); }
					if (I + 2 < Num) { Dst.Add(Mix(A, B, 0.75f)); }
				}
				Dst.Add(Src.Last());
			}
			Path.Points = MoveTemp(Dst);
		}
	}

	Ctx.SetOutput(TEXT("Paths"), Out);
	return EMapForgeNodeResult::Success;
}

// Simplify Paths

void UMapForgeNode_SimplifyPaths::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths);
	Pins.AddOutput(TEXT("Paths"), EMapForgeDataType::Paths);
}

EMapForgeNodeResult UMapForgeNode_SimplifyPaths::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePathsData> In = Ctx.GetInput<FMapForgePathsData>(TEXT("Paths"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Paths."));
		return EMapForgeNodeResult::Error;
	}
	const double Tol = FMath::Max<double>(Tolerance, 0.0);

	TSharedRef<FMapForgePathsData> Out = MakeShared<FMapForgePathsData>(*In);
	for (FMapPath& Path : Out->Paths)
	{
		if (!NodeUtil::PassesTagFilter(Path.Type, Types, FGameplayTagContainer()) || Path.Points.Num() < 3)
		{
			continue;
		}
		TArray<FVector2D> Positions;
		Positions.Reserve(Path.Points.Num() + 1);
		for (const FMapPathPoint& P : Path.Points) { Positions.Add(P.Pos); }
		if (Path.bClosed)
		{
			Positions.Add(Positions[0]);
		}
		TArray<int32> Kept = Geometry::SimplifyPolyline(Positions, Tol);
		if (Path.bClosed)
		{
			Kept.Pop(); // The duplicated first point.
			if (Kept.Num() < 3)
			{
				continue;
			}
		}
		TArray<FMapPathPoint> Points;
		for (const int32 I : Kept) { Points.Add(Path.Points[I]); }
		Path.Points = MoveTemp(Points);
	}

	Ctx.SetOutput(TEXT("Paths"), Out);
	return EMapForgeNodeResult::Success;
}

// Path Junctions

UMapForgeNode_PathJunctions::UMapForgeNode_PathJunctions()
{
	Types.AddTag(MapForgeTags::Path_Road);
	Types.AddTag(MapForgeTags::Path_Trail);
	JunctionTag = MapForgeTags::Anchor_Junction;
}

void UMapForgeNode_PathJunctions::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths);
	Pins.AddOutput(TEXT("Paths"), EMapForgeDataType::Paths);
	Pins.AddOutput(TEXT("Junctions"), EMapForgeDataType::Anchors);
}

namespace UE::MapForge::PathNodes
{
	/** Closest point on an open path (Segment = index of its first vertex, T in [0, 1]). */
	struct FPathHit
	{
		int32 Segment = INDEX_NONE;
		double T = 0.0;
		double DistSq = TNumericLimits<double>::Max();
		FVector2D Pos = FVector2D::ZeroVector;
	};

	FPathHit ClosestOnPath(const TArray<FMapPathPoint>& Points, const FVector2D& P)
	{
		FPathHit Best;
		for (int32 I = 0; I + 1 < Points.Num(); ++I)
		{
			double T = 0.0;
			const double D = Geometry::DistanceToSegmentSquared(P, Points[I].Pos, Points[I + 1].Pos, &T);
			if (D < Best.DistSq)
			{
				Best.Segment = I;
				Best.T = T;
				Best.DistSq = D;
				Best.Pos = FMath::Lerp(Points[I].Pos, Points[I + 1].Pos, T);
			}
		}
		return Best;
	}

	/** Adds a vertex at Pos on segment Segment (or reuses an end of it within Tol). Returns its index. */
	int32 InsertOnPath(TArray<FMapPathPoint>& Points, int32 Segment, const FVector2D& Pos, double Tol)
	{
		if (FVector2D::DistSquared(Points[Segment].Pos, Pos) <= Tol * Tol)
		{
			Points[Segment].Pos = Pos;
			return Segment;
		}
		if (FVector2D::DistSquared(Points[Segment + 1].Pos, Pos) <= Tol * Tol)
		{
			Points[Segment + 1].Pos = Pos;
			return Segment + 1;
		}
		FMapPathPoint P;
		P.Pos = Pos;
		P.Width = FMath::Max(Points[Segment].Width, Points[Segment + 1].Width);
		Points.Insert(P, Segment + 1);
		return Segment + 1;
	}
}

EMapForgeNodeResult UMapForgeNode_PathJunctions::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::PathNodes;

	const TSharedPtr<const FMapForgePathsData> In = Ctx.GetInput<FMapForgePathsData>(TEXT("Paths"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Paths."));
		return EMapForgeNodeResult::Error;
	}
	const double Snap = FMath::Max<double>(SnapDistance, 0.0);
	const double Blend = FMath::Max<double>(BlendLength, 0.0);
	const double Merge = FMath::Max<double>(MergeDistance, 0.0);
	const double Scale = FMath::Max<double>(RadiusScale, 0.0);
	const bool bCrossings = bSplitCrossings;
	constexpr double Tol = 1.0;

	TSharedRef<FMapForgePathsData> Out = MakeShared<FMapForgePathsData>(*In);
	TArray<int32> Joined;
	for (int32 I = 0; I < Out->Paths.Num(); ++I)
	{
		const FMapPath& Path = Out->Paths[I];
		if (!Path.bClosed && Path.Points.Num() >= 2 && NodeUtil::PassesTagFilter(Path.Type, Types, FGameplayTagContainer()))
		{
			Joined.Add(I);
		}
	}

	// Meeting points (merged later): position, a direction for the anchor, and the widest path there.
	struct FMeet { FVector2D Pos; FVector2D Dir; float Width; int32 NumPaths; };
	TArray<FMeet> Meets;
	auto AddMeet = [&Meets](const FVector2D& Pos, const FVector2D& Dir, float Width, int32 NumPaths)
	{
		Meets.Add({ Pos, Dir, Width, NumPaths });
	};

	// 1) Branch ends: find the target on the original geometry, so the result does not depend on the order of moves.
	struct FSnap { int32 Path; bool bEnd; int32 Target; };
	TArray<FSnap> Snaps;
	for (const int32 P : Joined)
	{
		const TArray<FMapPathPoint>& Points = Out->Paths[P].Points;
		for (const bool bEnd : { false, true })
		{
			const FVector2D EndPos = bEnd ? Points.Last().Pos : Points[0].Pos;
			int32 BestTarget = INDEX_NONE;
			FPathHit Best;
			for (const int32 Q : Joined)
			{
				if (Q == P)
				{
					continue;
				}
				const FPathHit Hit = ClosestOnPath(Out->Paths[Q].Points, EndPos);
				if (Hit.DistSq < Best.DistSq)
				{
					Best = Hit;
					BestTarget = Q;
				}
			}
			if (BestTarget == INDEX_NONE || Best.DistSq > Snap * Snap)
			{
				continue;
			}
			const TArray<FMapPathPoint>& TargetPoints = Out->Paths[BestTarget].Points;
			const bool bAtTargetEnd = (Best.Segment == 0 && Best.T <= 0.0) || (Best.Segment == TargetPoints.Num() - 2 && Best.T >= 1.0);
			if (bAtTargetEnd && Best.DistSq <= Tol * Tol)
			{
				continue; // Already meeting the other path's end (a shared POI or portal node).
			}
			Snaps.Add({ P, bEnd, BestTarget });
		}
	}

	// 2) Bend each branch end onto its target (smoothstep falloff over BlendLength along the branch).
	for (const FSnap& S : Snaps)
	{
		TArray<FMapPathPoint>& Points = Out->Paths[S.Path].Points;
		const FVector2D EndPos = S.bEnd ? Points.Last().Pos : Points[0].Pos;
		const FVector2D Delta = ClosestOnPath(Out->Paths[S.Target].Points, EndPos).Pos - EndPos;
		const int32 Num = Points.Num();
		double Along = 0.0;
		for (int32 K = 0; K < Num; ++K)
		{
			const int32 I = S.bEnd ? Num - 1 - K : K;
			if (K > 0)
			{
				Along += FVector2D::Distance(Points[I].Pos, Points[S.bEnd ? I + 1 : I - 1].Pos);
			}
			if (K > 0 && Along >= Blend)
			{
				break;
			}
			const double U = Blend > 0.0 ? 1.0 - Along / Blend : 1.0;
			Points[I].Pos += Delta * (U * U * (3.0 - 2.0 * U));
		}
	}

	// 3) Exact join: project again onto the (possibly bent) target and share a vertex.
	int32 NumBranches = 0;
	for (const FSnap& S : Snaps)
	{
		TArray<FMapPathPoint>& Points = Out->Paths[S.Path].Points;
		TArray<FMapPathPoint>& Target = Out->Paths[S.Target].Points;
		FMapPathPoint& End = S.bEnd ? Points.Last() : Points[0];
		const FPathHit Hit = ClosestOnPath(Target, End.Pos);
		const int32 V = InsertOnPath(Target, Hit.Segment, Hit.Pos, Tol);
		End.Pos = Target[V].Pos;
		if (V == 0 || V == Target.Num() - 1)
		{
			continue; // Joined end to end: the road just continues, no junction.
		}
		const int32 Next = FMath::Min(V + 1, Target.Num() - 1);
		const int32 Prev = FMath::Max(V - 1, 0);
		AddMeet(End.Pos, Target[Next].Pos - Target[Prev].Pos, FMath::Max(End.Width, Target[V].Width), 2);
		++NumBranches;
	}

	// 4) Crossings: a shared vertex in both paths.
	int32 NumCrossings = 0;
	if (bCrossings)
	{
		for (int32 A = 0; A < Joined.Num(); ++A)
		{
			for (int32 B = A + 1; B < Joined.Num(); ++B)
			{
				TArray<FMapPathPoint>& PA = Out->Paths[Joined[A]].Points;
				TArray<FMapPathPoint>& PB = Out->Paths[Joined[B]].Points;
				// Restart after each insertion (indices shift); crossings at existing shared vertices are skipped.
				bool bFound = true;
				int32 Guard = 0;
				while (bFound && Guard++ < 64)
				{
					bFound = false;
					for (int32 I = 0; I + 1 < PA.Num() && !bFound; ++I)
					{
						for (int32 J = 0; J + 1 < PB.Num() && !bFound; ++J)
						{
							FVector2D Hit;
							double T, U;
							if (!Geometry::SegmentIntersection(PA[I].Pos, PA[I + 1].Pos, PB[J].Pos, PB[J + 1].Pos, Hit, T, U))
							{
								continue;
							}
							auto NearVertex = [&](const TArray<FMapPathPoint>& Pts, int32 Seg)
							{
								return FVector2D::DistSquared(Pts[Seg].Pos, Hit) <= Tol * Tol || FVector2D::DistSquared(Pts[Seg + 1].Pos, Hit) <= Tol * Tol;
							};
							if (NearVertex(PA, I) && NearVertex(PB, J))
							{
								continue; // Already a shared vertex (a branch joined here).
							}
							const int32 VA = InsertOnPath(PA, I, Hit, Tol);
							const int32 VB = InsertOnPath(PB, J, Hit, Tol);
							PA[VA].Pos = Hit;
							PB[VB].Pos = Hit;
							const bool bAtEnd = VA == 0 || VA == PA.Num() - 1 || VB == 0 || VB == PB.Num() - 1;
							if (!bAtEnd)
							{
								AddMeet(Hit, PA[FMath::Min(VA + 1, PA.Num() - 1)].Pos - PA[FMath::Max(VA - 1, 0)].Pos, FMath::Max(PA[VA].Width, PB[VB].Width), 2);
								++NumCrossings;
							}
							bFound = true;
						}
					}
				}
			}
		}
	}

	// 5) Junction anchors, nearby meeting points merged (first one wins the position: deterministic order).
	TSharedRef<FMapForgeAnchorsData> Junctions = MakeShared<FMapForgeAnchorsData>();
	TArray<FMeet> Merged;
	for (const FMeet& M : Meets)
	{
		FMeet* Near = Merged.FindByPredicate([&M, Merge](const FMeet& E) { return FVector2D::DistSquared(E.Pos, M.Pos) <= Merge * Merge; });
		if (Near)
		{
			Near->Width = FMath::Max(Near->Width, M.Width);
			++Near->NumPaths;
		}
		else
		{
			Merged.Add(M);
		}
	}
	for (int32 I = 0; I < Merged.Num(); ++I)
	{
		FMapAnchor& Anchor = Junctions->Anchors.AddDefaulted_GetRef();
		Anchor.Id = Ctx.MakeId(I);
		Anchor.Tag = JunctionTag;
		Anchor.Transform = NodeUtil::MakePlanarTransform(Merged[I].Pos, Merged[I].Dir);
		Anchor.Radius = float(Merged[I].Width * Scale);
	}

	Ctx.Info(FString::Printf(TEXT("%d branch joins, %d crossings, %d junctions."), NumBranches, NumCrossings, Junctions->Anchors.Num()));
	Ctx.SetOutput(TEXT("Paths"), Out);
	Ctx.SetOutput(TEXT("Junctions"), Junctions);
	return EMapForgeNodeResult::Success;
}

// Clip Paths To POIs

UMapForgeNode_ClipPathsToPOIs::UMapForgeNode_ClipPathsToPOIs()
{
	Types.AddTag(MapForgeTags::Path_Road);
	Types.AddTag(MapForgeTags::Path_Trail);
}

void UMapForgeNode_ClipPathsToPOIs::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, true);
	Pins.AddOutput(TEXT("Paths"), EMapForgeDataType::Paths);
}

EMapForgeNodeResult UMapForgeNode_ClipPathsToPOIs::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePathsData> In = Ctx.GetInput<FMapForgePathsData>(TEXT("Paths"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Paths."));
		return EMapForgeNodeResult::Error;
	}
	const TSharedPtr<const FMapForgePOIsData> POIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	const double Inset = FMath::Max<double>(EndInset, 0.0);

	TSharedRef<FMapForgePathsData> Out = MakeShared<FMapForgePathsData>(*In);
	if (!POIs)
	{
		Ctx.SetOutput(TEXT("Paths"), Out);
		return EMapForgeNodeResult::Success;
	}

	int32 NumClipped = 0;
	for (FMapPath& Path : Out->Paths)
	{
		if (Path.bClosed || Path.Points.Num() < 2 || !NodeUtil::PassesTagFilter(Path.Type, Types, FGameplayTagContainer()))
		{
			continue;
		}
		for (const bool bEnd : { true, false })
		{
			TArray<FMapPathPoint>& Points = Path.Points;
			const FVector2D EndPos = bEnd ? Points.Last().Pos : Points[0].Pos;
			const FMapPOI* POI = POIs->POIs.FindByPredicate([&](const FMapPOI& Candidate)
			{
				return !ExcludedPOITypes.HasTag(Candidate.Type) && NodeUtil::SignedDistanceToFootprint(Candidate, EndPos) < -Inset;
			});
			if (!POI)
			{
				continue;
			}
			// Signed distance to the cut line: < 0 = deeper inside the POI than the path may reach.
			auto Depth = [POI, Inset](const FVector2D& P) { return NodeUtil::SignedDistanceToFootprint(*POI, P) + Inset; };
			const int32 Num = Points.Num();
			auto At = [&](int32 K) -> FMapPathPoint& { return Points[bEnd ? Num - 1 - K : K]; };
			// First point (walking in from the end) that lies outside the cut.
			int32 Outside = 1;
			while (Outside < Num && Depth(At(Outside).Pos) < 0.0)
			{
				++Outside;
			}
			if (Outside >= Num)
			{
				continue; // The whole path is inside the POI: leave it.
			}
			// Bisect the crossing on the segment Outside-1 (inside) -> Outside (outside).
			const FMapPathPoint Inner = At(Outside - 1);
			const FMapPathPoint Outer = At(Outside);
			double Lo = 0.0, Hi = 1.0; // Lerp(Outer, Inner): Lo outside, Hi inside.
			for (int32 Step = 0; Step < 24; ++Step)
			{
				const double Mid = 0.5 * (Lo + Hi);
				(Depth(FMath::Lerp(Outer.Pos, Inner.Pos, Mid)) < 0.0 ? Hi : Lo) = Mid;
			}
			FMapPathPoint Cut;
			Cut.Pos = FMath::Lerp(Outer.Pos, Inner.Pos, Lo);
			Cut.Width = FMath::Lerp(Outer.Width, Inner.Width, float(Lo));
			// Keep points [Outside, ...] and the cut point as the new end.
			if (bEnd)
			{
				Points.SetNum(Num - Outside);
				Points.Add(Cut);
			}
			else
			{
				Points.RemoveAt(0, Outside);
				Points.Insert(Cut, 0);
			}
			++NumClipped;
		}
	}

	Ctx.Info(FString::Printf(TEXT("Clipped %d path ends at POI footprints."), NumClipped));
	Ctx.SetOutput(TEXT("Paths"), Out);
	return EMapForgeNodeResult::Success;
}

// Align Portals To Paths

UMapForgeNode_AlignPortalsToPaths::UMapForgeNode_AlignPortalsToPaths()
{
	Types.AddTag(MapForgeTags::Path_Road);
	Types.AddTag(MapForgeTags::Path_Trail);
}

void UMapForgeNode_AlignPortalsToPaths::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals);
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths, true, /*bMulti*/ true);
	Pins.AddOutput(TEXT("Portals"), EMapForgeDataType::Portals);
}

EMapForgeNodeResult UMapForgeNode_AlignPortalsToPaths::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgePortalsData> In = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Portals."));
		return EMapForgeNodeResult::Error;
	}
	const TArray<TSharedRef<const FMapForgePathsData>> PathInputs = Ctx.GetInputs<FMapForgePathsData>(TEXT("Paths"));
	const TArray<const FMapPath*> Paths = PathNodes::GatherPaths(PathInputs);
	const double Reach = FMath::Max<double>(MaxDistance, 0.0);
	const double Ahead = FMath::Max<double>(LookAhead, 50.0);

	TSharedRef<FMapForgePortalsData> Out = MakeShared<FMapForgePortalsData>(*In);
	int32 NumAligned = 0;
	for (FMapPortal& Portal : Out->Portals)
	{
		if (ExcludedKinds.HasTag(Portal.Kind))
		{
			continue;
		}
		const FVector2D Position = NodeUtil::Pos2D(Portal.Transform);
		const FVector2D Placed = NodeUtil::Forward2D(Portal.Transform);

		// The widest path wins; between equal ones, the direction closest to the one the portal was placed with.
		bool bFound = false;
		float BestWidth = 0.f;
		double BestDot = 0.0;
		FVector2D BestFacing = Placed;
		for (const FMapPath* Path : Paths)
		{
			const TArray<FMapPathPoint>& Points = Path->Points;
			const int32 Num = Points.Num();
			if (Num < 2 || !NodeUtil::PassesTagFilter(Path->Type, Types, FGameplayTagContainer()))
			{
				continue;
			}
			const int32 NumSegments = Path->bClosed ? Num : Num - 1;
			int32 Segment = INDEX_NONE;
			double SegmentT = 0.0;
			double BestDistSq = FMath::Square(Reach);
			for (int32 S = 0; S < NumSegments; ++S)
			{
				double T = 0.0;
				const double DistSq = Geometry::DistanceToSegmentSquared(Position, Points[S].Pos, Points[(S + 1) % Num].Pos, &T);
				if (DistSq < BestDistSq || (Segment == INDEX_NONE && DistSq <= BestDistSq))
				{
					BestDistSq = DistSq;
					Segment = S;
					SegmentT = T;
				}
			}
			if (Segment == INDEX_NONE)
			{
				continue;
			}

			const FMapPathPoint& A = Points[Segment];
			const FMapPathPoint& B = Points[(Segment + 1) % Num];
			const FVector2D Closest = FMath::Lerp(A.Pos, B.Pos, SegmentT);
			const float Width = FMath::Lerp(A.Width, B.Width, float(SegmentT));

			// A path ends at the portal or passes it: walk both ways and skip a side that is only a short stub.
			for (const bool bForward : { true, false })
			{
				FVector2D At = Closest;
				double Walked = 0.0;
				int32 Next = bForward ? Segment + 1 : Segment;
				for (int32 Step = 0; Step < Num && Walked < Ahead; ++Step)
				{
					if (Path->bClosed)
					{
						Next = (Next + Num) % Num;
					}
					else if (!Points.IsValidIndex(Next))
					{
						break;
					}
					const FVector2D To = Points[Next].Pos;
					const double Length = FVector2D::Distance(At, To);
					const double Use = FMath::Min(Length, Ahead - Walked);
					if (Length > UE_DOUBLE_SMALL_NUMBER)
					{
						At = FMath::Lerp(At, To, Use / Length);
					}
					Walked += Use;
					Next += bForward ? 1 : -1;
				}
				const FVector2D Facing = (At - Position).GetSafeNormal();
				if (Walked < Ahead * 0.5 || Facing.IsZero())
				{
					continue;
				}
				const double Dot = FVector2D::DotProduct(Facing, Placed);
				if (!bFound || Width > BestWidth + 1.f || (Width > BestWidth - 1.f && Dot > BestDot))
				{
					bFound = true;
					BestWidth = Width;
					BestDot = Dot;
					BestFacing = Facing;
				}
			}
		}
		if (bFound)
		{
			const double Z = Portal.Transform.GetLocation().Z;
			Portal.Transform = NodeUtil::MakePlanarTransform(Position, BestFacing);
			Portal.Transform.SetLocation(FVector(Position.X, Position.Y, Z));
			++NumAligned;
		}
	}

	Ctx.Info(FString::Printf(TEXT("Turned %d of %d portals to their path."), NumAligned, Out->Portals.Num()));
	Ctx.SetOutput(TEXT("Portals"), Out);
	return EMapForgeNodeResult::Success;
}
