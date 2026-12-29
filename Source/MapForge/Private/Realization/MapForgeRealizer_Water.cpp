#include "Realization/MapForgeRealizer_Water.h"

#include "CompGeom/PolygonTriangulation.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/CollisionProfile.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeRealizeUtil.h"
#include "Materials/Material.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"

namespace UE::MapForge::WaterRealizer
{
	using namespace UE::Geometry;

	/** Water surface mesh builder: positions, one UV layer, up normals; triangles always face up. */
	struct FSurfaceBuilder
	{
		FSurfaceBuilder()
		{
			Mesh = MakeShared<FDynamicMesh3>();
			Mesh->EnableAttributes();
			Normals = Mesh->Attributes()->PrimaryNormals();
			UVs = Mesh->Attributes()->GetUVLayer(0);
		}

		int32 AddVertex(const FVector3d& P, const FVector2f& UV)
		{
			const int32 V = Mesh->AppendVertex(P);
			Normals->AppendElement(FVector3f::UpVector);
			UVs->AppendElement(UV);
			return V;
		}

		void AddTriangle(int32 A, int32 B, int32 C)
		{
			const FVector3d PA = Mesh->GetVertex(A), PB = Mesh->GetVertex(B), PC = Mesh->GetVertex(C);
			const double Cross = (PB.X - PA.X) * (PC.Y - PA.Y) - (PB.Y - PA.Y) * (PC.X - PA.X);
			if (FMath::Abs(Cross) < 1e-6)
			{
				return;
			}
			// Up-facing (+Z) triangles are clockwise in the XY plane in Unreal's convention.
			if (Cross > 0.0)
			{
				Swap(B, C);
			}
			const int32 Tri = Mesh->AppendTriangle(A, B, C);
			if (Tri >= 0)
			{
				Normals->SetTriangle(Tri, FIndex3i(A, B, C));
				UVs->SetTriangle(Tri, FIndex3i(A, B, C));
			}
		}

		TSharedPtr<FDynamicMesh3> Mesh;
		FDynamicMeshNormalOverlay* Normals = nullptr;
		FDynamicMeshUVOverlay* UVs = nullptr;
	};

	void MovingAverage(TArray<double>& Values, int32 HalfWindow)
	{
		if (HalfWindow <= 0 || Values.Num() < 3)
		{
			return;
		}
		const TArray<double> In = Values;
		for (int32 I = 0; I < In.Num(); ++I)
		{
			double Sum = 0.0;
			int32 Count = 0;
			for (int32 K = FMath::Max(I - HalfWindow, 0); K <= FMath::Min(I + HalfWindow, In.Num() - 1); ++K)
			{
				Sum += In[K];
				++Count;
			}
			Values[I] = Sum / Count;
		}
	}

	/**
	 * In a tight bend the inner edge of a ribbon folds back and forms a loop, and the higher water would stand over the lower water after the bend.
	 * All samples of such a loop move to where the edge crosses itself, at the lower of the two levels: the ribbon fans around that point.
	 */
	void RemoveEdgeLoops(TConstArrayView<FVector2D> Points, double MaxLoopLength, TArray<FVector2D>& Edge, TArray<double>& Levels)
	{
		for (int32 I = 0; I + 1 < Edge.Num(); ++I)
		{
			int32 LoopEnd = INDEX_NONE;
			FVector2D Crossing = FVector2D::ZeroVector;
			double Level = 0.0;
			double Length = 0.0;
			for (int32 J = I + 2; J + 1 < Edge.Num(); ++J)
			{
				Length += FVector2D::Distance(Points[J - 1], Points[J]);
				if (Length > MaxLoopLength)
				{
					break;
				}
				FVector2D Hit;
				double T = 0.0, U = 0.0;
				if (UE::MapForge::Geometry::SegmentIntersection(Edge[I], Edge[I + 1], Edge[J], Edge[J + 1], Hit, T, U))
				{
					LoopEnd = J;
					Crossing = Hit;
					Level = FMath::Min(FMath::Lerp(Levels[I], Levels[I + 1], T), FMath::Lerp(Levels[J], Levels[J + 1], U));
				}
			}
			if (LoopEnd != INDEX_NONE)
			{
				for (int32 K = I + 1; K <= LoopEnd; ++K)
				{
					Edge[K] = Crossing;
					Levels[K] = Level;
				}
				I = LoopEnd - 1;
			}
		}
	}
}

UMapForgeRealizer_Water::UMapForgeRealizer_Water()
{
	RiverTypes.AddTag(MapForgeTags::Path_River);
	LakeTypes.AddTag(MapForgeTags::Path_Lake);
	RiverMaterialTag = MapForgeTags::Theme_Water_River;
	LakeMaterialTag = MapForgeTags::Theme_Water_Lake;
	FallbackMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/MapForge/Materials/M_MapForge_Water.M_MapForge_Water")));
}

void UMapForgeRealizer_Water::GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const
{
	OutDependencies.Add(UMapForgeRealizer_Terrain::StaticClass());
}

void UMapForgeRealizer_Water::GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const
{
	OutEntries.Add({ EMapForgeThemeEntryKind::Material, RiverMaterialTag, !FallbackMaterial.IsNull() });
	OutEntries.Add({ EMapForgeThemeEntryKind::Material, LakeMaterialTag, !FallbackMaterial.IsNull() });
}

void UMapForgeRealizer_Water::Prepare(FMapForgePrepareContext& Ctx)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::WaterRealizer;
	using namespace UE::Geometry;

	const FMapLayout& Layout = Ctx.Layout;
	const Realize::FHeightGrid Heights(Layout.HeightField);
	if (!Heights.IsValid())
	{
		return;
	}
	const FSoftObjectPath RiverMaterial = Realize::FindMaterialPath(Ctx.Theme, RiverMaterialTag, FallbackMaterial);
	const FSoftObjectPath LakeMaterial = Realize::FindMaterialPath(Ctx.Theme, LakeMaterialTag, FallbackMaterial);
	const FGameplayTagContainer None;

	// Lake outlines first: rivers stop where they enter a lake.
	TArray<TArray<FVector2D>> LakeOutlines;
	TArray<double> LakeLevels;
	TArray<NodeUtil::FPathShape> Rivers;
	for (const FMapPath& Path : Layout.Paths)
	{
		if (!Path.bClosed && Path.Points.Num() >= 2 && NodeUtil::PassesTagFilter(Path.Type, RiverTypes, None))
		{
			Rivers.Add(NodeUtil::MakePathShape(Path));
		}
		if (Path.bClosed && Path.Points.Num() >= 3 && NodeUtil::PassesTagFilter(Path.Type, LakeTypes, None))
		{
			TArray<FVector2D>& Outline = LakeOutlines.AddDefaulted_GetRef();
			for (const FMapPathPoint& P : Path.Points)
			{
				Outline.Add(P.Pos);
			}
		}
	}
	for (const TArray<FVector2D>& Outline : LakeOutlines)
	{
		LakeLevels.Add(FindLakeLevel(Layout, Outline, RiverTypes));
	}

	/**
	 * How far past the water edge the surface reaches towards Direction: to the highest ground within ShoreOverlap.
	 * Its edge ends up inside the bank, and never hangs over ground falling away behind a narrow bank.
	 */
	const auto FindReach = [&Heights, Overlap = FMath::Max<double>(ShoreOverlap, 0.0)](const FVector2D& Edge, const FVector2D& Direction)
	{
		const int32 Steps = FMath::Max(1, FMath::CeilToInt32(Overlap / FMath::Max(Heights.Grid.CellSize * 0.5, 1.0)));
		double Reach = 0.0;
		double Highest = Heights.Sample(Edge);
		for (int32 S = 1; S <= Steps; ++S)
		{
			const double D = Overlap * S / Steps;
			const double H = Heights.Sample(Edge + Direction * D);
			if (H >= Highest)
			{
				Highest = H;
				Reach = D;
			}
		}
		return Reach;
	};
	const FBox2D MapBox(Heights.Grid.Origin, Heights.Grid.Position(Heights.Grid.SizeX - 1, Heights.Grid.SizeY - 1));

	for (const FMapPath& Path : Layout.Paths)
	{
		if (Ctx.IsCancelled())
		{
			return;
		}
		if (Path.bClosed || Path.Points.Num() < 2 || !NodeUtil::PassesTagFilter(Path.Type, RiverTypes, None))
		{
			continue;
		}

		TArray<FVector2D> Points;
		TArray<float> Widths;
		Realize::ResamplePath(Path, RiverStep, Points, Widths);
		const auto FindLake = [&LakeOutlines](const FVector2D& P)
		{
			return LakeOutlines.IndexOfByPredicate([&P](const TArray<FVector2D>& Outline) { return Geometry::IsPointInPolygon(Outline, P); });
		};
		// The lake the river ends in. It may touch that lake (or another one) before: only the last entry counts.
		const int32 Lake = FindLake(Points.Last());
		if (Lake != INDEX_NONE)
		{
			const TArray<FVector2D>& Outline = LakeOutlines[Lake];
			int32 Last = Points.Num() - 1;
			while (Last > 0 && Geometry::IsPointInPolygon(Outline, Points[Last - 1]))
			{
				--Last;
			}
			// The ribbon tucks under the lake surface: it goes on until its whole end lies inside, however slanted it enters.
			while (Last + 1 < Points.Num() && Geometry::DistanceToPolyline(Outline, Points[Last], /*bClosed*/ true) < Widths[Last] * 0.5 + ShoreOverlap)
			{
				++Last;
			}
			Points.SetNum(Last + 1);
			Widths.SetNum(Last + 1);
		}
		if (Points.Num() < 2)
		{
			continue;
		}

		// The carved channel has round ends: close the ribbon over them, unless it runs into a lake or off the map.
		const auto AddCap = [&Points, &Widths, &MapBox](bool bStart)
		{
			const FVector2D End = bStart ? Points[0] : Points.Last();
			const FVector2D Out = (End - (bStart ? Points[1] : Points[Points.Num() - 2])).GetSafeNormal();
			const float Width = bStart ? Widths[0] : Widths.Last();
			for (const double Angle : { 0.25 * UE_DOUBLE_PI, 0.48 * UE_DOUBLE_PI })
			{
				const FVector2D P = End + Out * (Width * 0.5 * FMath::Sin(Angle));
				if (MapBox.IsInside(P))
				{
					Points.Insert(P, bStart ? 0 : Points.Num());
					Widths.Insert(Width * float(FMath::Cos(Angle)), bStart ? 0 : Widths.Num());
				}
			}
		};
		AddCap(/*bStart*/ true);
		if (Lake == INDEX_NONE)
		{
			AddCap(/*bStart*/ false);
		}

		const TArray<FVector2D> Normals = Realize::PolylineNormals(Points);
		const NodeUtil::FPathShape Shape[] = { NodeUtil::MakePathShape(Path) };
		TArray<double> Levels;
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			const double HalfWidth = Widths[I] * 0.5;
			double Level = UE_BIG_NUMBER;
			for (const double Side : { HalfWidth, -HalfWidth })
			{
				const FVector2D Edge = Points[I] + Normals[I] * Side;
				if (const int32 EdgeLake = FindLake(Edge); EdgeLake != INDEX_NONE)
				{
					Level = FMath::Min(Level, LakeLevels[EdgeLake]); // Beside the mouth the ground is the lake's bed, not a bank.
				}
				else if (NodeUtil::DistanceToPathEdges(Shape, Edge) > -Heights.Grid.CellSize * 0.5)
				{
					Level = FMath::Min(Level, Heights.Sample(Edge));
				}
				// Else: the inner side of a bend, where the edge falls into the river's own bed.
			}
			Levels.Add(Level < UE_BIG_NUMBER ? Level : Levels.IsEmpty() ? Heights.Sample(Points[I]) : Levels.Last());
		}
		if (Lake != INDEX_NONE)
		{
			Levels.Last() = LakeLevels[Lake] - 1.0; // Just below the lake's surface.
		}
		// Smoothing must not lift the water over a low bank, nor drain the bed ahead of a steep drop.
		const TArray<double> Banks = Levels;
		MovingAverage(Levels, FMath::RoundToInt32(LevelSmoothing * 0.5 / FMath::Max(RiverStep, 1.f)));
		for (int32 I = 0; I < Levels.Num(); ++I)
		{
			const double Depth = FMath::Max(Banks[I] - Heights.Sample(Points[I]), 0.0);
			Levels[I] = FMath::Clamp(Levels[I], Banks[I] - Depth * 0.15, Banks[I]);
			if (I > 0)
			{
				Levels[I] = FMath::Min(Levels[I], Levels[I - 1]); // Never flows uphill.
			}
			if (Lake != INDEX_NONE)
			{
				Levels[I] = FMath::Max(Levels[I], LakeLevels[Lake] - 1.0); // Nor below the lake it runs into.
			}
		}

		// Reach into each bank. Where the edge would still cut across lower ground, both ends of that segment move to where it is buried best.
		TArray<double> Reaches[2];
		// Half widths along the sample normals: wider in a turn, or the ribbon would get too narrow for the bed there.
		TArray<double> HalfWidths;
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			double Cos = 1.0;
			for (const int32 J : { I - 1, I + 1 })
			{
				if (Points.IsValidIndex(J))
				{
					const FVector2D Segment = (Points[J] - Points[I]).GetSafeNormal();
					Cos = FMath::Min(Cos, FMath::Abs(FVector2D::DotProduct(FVector2D(-Segment.Y, Segment.X), Normals[I])));
				}
			}
			HalfWidths.Add(Widths[I] * 0.5 / FMath::Max(Cos, 0.5));
		}
		for (int32 SideIndex = 0; SideIndex < 2; ++SideIndex)
		{
			const double Sign = SideIndex == 0 ? 1.0 : -1.0;
			TArray<double>& Reach = Reaches[SideIndex];
			for (int32 I = 0; I < Points.Num(); ++I)
			{
				Reach.Add(FindReach(Points[I] + Normals[I] * (Sign * HalfWidths[I]), Normals[I] * Sign));
			}
			const auto EdgeAt = [&](int32 I) { return Points[I] + Normals[I] * (Sign * (HalfWidths[I] + Reach[I])); };
			// How much of the edge from sample I to I + 1 hangs above the ground.
			const auto Hang = [&](int32 I)
			{
				double Sum = 0.0;
				if (I >= 0 && I + 1 < Points.Num())
				{
					const FVector2D A = EdgeAt(I), B = EdgeAt(I + 1);
					for (const double T : { 0.1, 0.3, 0.5, 0.7, 0.9 })
					{
						Sum += FMath::Max(FMath::Lerp(Levels[I], Levels[I + 1], T) - SurfaceOffset - Heights.Sample(FMath::Lerp(A, B, T)), 0.0);
					}
				}
				return Sum;
			};
			for (int32 Pass = 0; Pass < 3; ++Pass)
			{
				for (int32 I = 0; I + 1 < Points.Num(); ++I)
				{
					if (Hang(I) <= 0.0)
					{
						continue;
					}
					double Best = Hang(I - 1) + Hang(I) + Hang(I + 1);
					FVector2D BestReach(Reach[I], Reach[I + 1]);
					constexpr int32 Tries = 4;
					for (int32 K = 0; K <= Tries * Tries + 2 * Tries; ++K)
					{
						// Up to twice the overlap, each end on its own.
						Reach[I] = 2.0 * ShoreOverlap * (K % (Tries + 1)) / Tries;
						Reach[I + 1] = 2.0 * ShoreOverlap * (K / (Tries + 1)) / Tries;
						const double Cost = Hang(I - 1) + Hang(I) + Hang(I + 1);
						if (Cost < Best - 0.01)
						{
							Best = Cost;
							BestReach = FVector2D(Reach[I], Reach[I + 1]);
						}
					}
					Reach[I] = BestReach.X;
					Reach[I + 1] = BestReach.Y;
				}
			}
		}

		TArray<FVector2D> Edges[2];
		TArray<double> EdgeLevels[2];
		for (int32 SideIndex = 0; SideIndex < 2; ++SideIndex)
		{
			const double Sign = SideIndex == 0 ? 1.0 : -1.0;
			double Widest = 0.0;
			for (int32 I = 0; I < Points.Num(); ++I)
			{
				const double Offset = HalfWidths[I] + Reaches[SideIndex][I];
				Edges[SideIndex].Add(Points[I] + Normals[I] * (Sign * Offset));
				Widest = FMath::Max(Widest, Offset);
			}
			EdgeLevels[SideIndex] = Levels;
			RemoveEdgeLoops(Points, Widest * 4.0, Edges[SideIndex], EdgeLevels[SideIndex]);
		}

		// Left edge, centre and right edge per sample: the centre keeps the water's depth where an edge was moved.
		FSurfaceBuilder Builder;
		double Along = 0.0;
		FIndex3i Previous;
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			if (I > 0)
			{
				Along += FVector2D::Distance(Points[I - 1], Points[I]);
			}
			const float V = float(Along / FMath::Max(2.0 * (HalfWidths[I] + ShoreOverlap), 1.0));
			// Samples of a removed loop share one vertex: the bend is a closed fan.
			const auto AddEdgeVertex = [&](int32 SideIndex, int32 PreviousVertex)
			{
				const FVector2D& P = Edges[SideIndex][I];
				return I > 0 && P == Edges[SideIndex][I - 1] ? PreviousVertex : Builder.AddVertex(FVector3d(P.X, P.Y, EdgeLevels[SideIndex][I] - SurfaceOffset), FVector2f(float(SideIndex), V));
			};
			const int32 Left = AddEdgeVertex(0, Previous.A);
			const int32 Center = Builder.AddVertex(FVector3d(Points[I].X, Points[I].Y, Levels[I] - SurfaceOffset), FVector2f(0.5f, V));
			const int32 Right = AddEdgeVertex(1, Previous.C);
			if (I > 0)
			{
				Builder.AddTriangle(Previous.A, Previous.B, Center);
				Builder.AddTriangle(Previous.A, Center, Left);
				Builder.AddTriangle(Previous.B, Previous.C, Center);
				Builder.AddTriangle(Center, Previous.C, Right);
			}
			Previous = FIndex3i(Left, Center, Right);
		}
		Bodies.Add({ Builder.Mesh, RiverMaterial });
		Ctx.RequestAsset(RiverMaterial);
	}

	for (int32 L = 0; L < LakeOutlines.Num(); ++L)
	{
		const TArray<FVector2D>& Outline = LakeOutlines[L];
		const double Level = LakeLevels[L];
		const FVector2D Center = Geometry::Centroid(Outline);
		TArray<FVector2d> Expanded;
		for (int32 I = 0; I < Outline.Num(); ++I)
		{
			const FVector2D& A = Outline[I];
			const FVector2D& B = Outline[(I + 1) % Outline.Num()];
			const int32 Sub = FMath::Max(1, FMath::CeilToInt32(FVector2D::Distance(A, B) / FMath::Max(Heights.Grid.CellSize * 2.0, 1.0)));
			for (int32 S = 0; S < Sub; ++S)
			{
				const FVector2D P = FMath::Lerp(A, B, double(S) / Sub);
				const FVector2D Direction = (P - Center).GetSafeNormal();
				// At a river's mouth the river's own surface takes over.
				const bool bMouth = !Rivers.IsEmpty() && NodeUtil::DistanceToPathEdges(Rivers, P) <= 0.0;
				Expanded.Add(bMouth ? P : P + Direction * FindReach(P, Direction));
			}
		}
		TArray<FIndex3i> Triangles;
		PolygonTriangulation::TriangulateSimplePolygon<double>(Expanded, Triangles, /*bOrientAsHoleFill*/ false);
		if (Triangles.IsEmpty())
		{
			Ctx.Warning(TEXT("Could not triangulate a lake outline."));
			continue;
		}
		FSurfaceBuilder Builder;
		for (const FVector2d& P : Expanded)
		{
			Builder.AddVertex(FVector3d(P.X, P.Y, Level - SurfaceOffset), FVector2f(float(P.X / 400.0), float(P.Y / 400.0)));
		}
		for (const FIndex3i& T : Triangles)
		{
			Builder.AddTriangle(T.A, T.B, T.C);
		}
		Bodies.Add({ Builder.Mesh, LakeMaterial });
		Ctx.RequestAsset(LakeMaterial);
	}
	NextBody = 0;
}

EMapForgeApplyResult UMapForgeRealizer_Water::Apply(FMapForgeApplyContext& Ctx)
{
	while (Bodies.IsValidIndex(NextBody))
	{
		FBody& Body = Bodies[NextBody++];
		if (!Body.Mesh.IsValid() || Body.Mesh->TriangleCount() == 0)
		{
			continue;
		}
		UMaterialInterface* Material = Cast<UMaterialInterface>(Body.Material.ResolveObject());
		UDynamicMeshComponent* Component = CreateComponent<UDynamicMeshComponent>(Ctx);
		Component->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
		Component->SetCastShadow(false);
		Component->ConfigureMaterialSet({ Material ? Material : UMaterial::GetDefaultMaterial(MD_Surface) });
		Component->RegisterComponent();
		Component->SetMesh(MoveTemp(*Body.Mesh));
		Body.Mesh.Reset();
		if (Ctx.ShouldYield())
		{
			return Bodies.IsValidIndex(NextBody) ? EMapForgeApplyResult::Continue : EMapForgeApplyResult::Done;
		}
	}
	return EMapForgeApplyResult::Done;
}

double UMapForgeRealizer_Water::FindLakeLevel(const FMapLayout& Layout, TConstArrayView<FVector2D> Outline, const FGameplayTagContainer& RiverTypes)
{
	using namespace UE::MapForge;

	TArray<NodeUtil::FPathShape> Rivers;
	for (const FMapPath& Path : Layout.Paths)
	{
		if (!Path.bClosed && Path.Points.Num() >= 2 && NodeUtil::PassesTagFilter(Path.Type, RiverTypes, FGameplayTagContainer()))
		{
			Rivers.Add(NodeUtil::MakePathShape(Path));
		}
	}
	const FMapHeightField& HeightField = Layout.HeightField;
	return NodeUtil::LowestShoreHeight(Outline, Rivers, HeightField.CellSize, HeightField.CellSize, [&HeightField](const FVector2D& P) { return double(HeightField.SampleHeight(P)); });
}

void UMapForgeRealizer_Water::ResetPreparedData()
{
	Bodies.Reset();
	NextBody = 0;
}
