#include "Realization/MapForgeRealizer_CaveWalls.h"

#include "Async/ParallelFor.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeRealizeUtil.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "PhysicsEngine/BodySetup.h"
#include "Realization/MapForgeCutawayComponent.h"
#include "Realization/MapForgeInstance.h"
#include "Util/MapForgeNoise.h"
#include "Util/MapForgeRaster.h"

int32 FMapForgeCaveWallMesh::CountTriangles(bool bCapTriangles) const
{
	int32 Count = 0;
	for (const bool bIsCap : bCap)
	{
		Count += bIsCap == bCapTriangles ? 1 : 0;
	}
	return Count;
}

namespace UE::MapForge::CaveWallsRealizer
{
	using namespace UE::Geometry;

	/** Edge crossings stay this far from the cell corners, so no two contour vertices of a cell coincide. */
	constexpr double MinEdgeT = 0.05;

	/** One item of a marching-squares cell boundary: a corner sample or an edge crossing. */
	struct FCellItem
	{
		int32 Vertex = INDEX_NONE;
		bool bEdge = false;
	};

	/** Area-weighted normal accumulation; front faces of (A, B, C) are clockwise seen from the front (Unreal). */
	void AccumulateNormal(TArray<FVector3f>& Normals, const TArray<FVector3d>& Positions, const FIndex3i& Tri)
	{
		const FVector3d& A = Positions[Tri.A];
		const FVector3d& B = Positions[Tri.B];
		const FVector3d& C = Positions[Tri.C];
		const FVector3f N = FVector3f((C - A).Cross(B - A));
		Normals[Tri.A] += N;
		Normals[Tri.B] += N;
		Normals[Tri.C] += N;
	}
}

UMapForgeRealizer_CaveWalls::UMapForgeRealizer_CaveWalls()
{
	MaterialTag = MapForgeTags::Theme_CaveWall;
	FallbackMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/MapForge/Materials/M_MapForge_CaveWall.M_MapForge_CaveWall")));
}

FMapForgeCaveWallMesh UMapForgeRealizer_CaveWalls::BuildWallMesh(const FMapLayout& Layout) const
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::CaveWallsRealizer;
	using namespace UE::Geometry;

	FMapForgeCaveWallMesh Out;
	const FMapMask* Sdf = Layout.FindMask(MaskName);
	if (!Sdf || Sdf->SizeX < 2 || Sdf->SizeY < 2 || Sdf->Values.Num() != Sdf->SizeX * Sdf->SizeY)
	{
		return Out;
	}
	const FMapForgeGrid Grid = FMapForgeGrid::FromMask(*Sdf);
	const TArray<float>& V = Sdf->Values;
	TOptional<Realize::FHeightGrid> Heights;
	if (Layout.HeightField.IsValid())
	{
		Heights.Emplace(Layout.HeightField);
	}
	auto FloorZ = [&](const FVector2D& P) { return Heights ? Heights->Sample(P) : 0.0; };

	const uint32 Seed = Realize::MakeSeed(Layout, TEXT("CaveWalls"));
	const double HeightFrequency = 1.0 / FMath::Max<double>(HeightNoiseWavelength, 100.0);
	const double RoughFrequency = 1.0 / FMath::Max<double>(RoughnessWavelength, 50.0);
	const Noise::FFbmSettings Fbm{ 3, 2.0, 0.5, false };
	const int32 NumRows = FMath::Clamp(Rows, 1, 12);

	// Top of the rock at P (wall top edge and cap): floor + WallHeight + noise, domed a little away from the walls.
	auto TopZ = [&](const FVector2D& P, double SdfValue)
	{
		const double N = Noise::Fbm2D(P.X * HeightFrequency, P.Y * HeightFrequency, Seed, Fbm);
		return FloorZ(P) + WallHeight + HeightNoise * N + FMath::Clamp(SdfValue, 0.0, 600.0) * 0.25;
	};

	// Unit direction from the rock into the open cave at P (the negative SDF gradient).
	auto OpenDirection = [&](const FVector2D& P)
	{
		const double H = Grid.CellSize * 0.5;
		const FVector2D G(Sdf->Sample(P + FVector2D(H, 0.0)) - Sdf->Sample(P - FVector2D(H, 0.0)), Sdf->Sample(P + FVector2D(0.0, H)) - Sdf->Sample(P - FVector2D(0.0, H)));
		return (-G).GetSafeNormal();
	};

	auto AddVertex = [&](const FVector3d& Position, uint8 Row)
	{
		Out.MaxZ = Out.Positions.IsEmpty() ? Position.Z : FMath::Max(Out.MaxZ, Position.Z);
		Out.VertexRows.Add(Row);
		return Out.Positions.Add(Position);
	};

	// Corner (cap) vertices, created on first use.
	TArray<int32> CornerVertex;
	CornerVertex.Init(INDEX_NONE, Grid.Num());
	auto Corner = [&](int32 X, int32 Y)
	{
		int32& Vertex = CornerVertex[Grid.Index(X, Y)];
		if (Vertex == INDEX_NONE)
		{
			const FVector2D P = Grid.Position(X, Y);
			Vertex = AddVertex(FVector3d(P.X, P.Y, TopZ(P, V[Grid.Index(X, Y)])), FMapForgeCaveWallMesh::CapRow);
		}
		return Vertex;
	};

	// Edge crossings: the wall's top-edge vertex plus the wall rows below it. Keyed by grid edge.
	struct FEdgeVertices
	{
		int32 Top = INDEX_NONE;
		int32 FirstRow = INDEX_NONE; // Rows 0 .. NumRows - 1 are FirstRow + Row.
	};
	TArray<FEdgeVertices> HorizontalEdges; // (X, Y) - (X + 1, Y)
	TArray<FEdgeVertices> VerticalEdges;   // (X, Y) - (X, Y + 1)
	HorizontalEdges.SetNum(Grid.Num());
	VerticalEdges.SetNum(Grid.Num());
	auto Crossing = [&](int32 X0, int32 Y0, int32 X1, int32 Y1) -> const FEdgeVertices&
	{
		FEdgeVertices& Edge = (Y0 == Y1 ? HorizontalEdges : VerticalEdges)[Grid.Index(FMath::Min(X0, X1), FMath::Min(Y0, Y1))];
		if (Edge.Top != INDEX_NONE)
		{
			return Edge;
		}
		const double A = V[Grid.Index(X0, Y0)];
		const double B = V[Grid.Index(X1, Y1)];
		const double T = FMath::Clamp(A / (A - B), MinEdgeT, 1.0 - MinEdgeT);
		const FVector2D P = FMath::Lerp(Grid.Position(X0, Y0), Grid.Position(X1, Y1), T);
		const FVector2D Open = OpenDirection(P);
		const double Top = TopZ(P, 0.0);
		const double Bottom = FloorZ(P + Open * BaseFlare) - BuryDepth;
		Edge.FirstRow = Out.Positions.Num();
		for (int32 Row = 0; Row < NumRows; ++Row)
		{
			const double T01 = double(Row) / NumRows;
			const double Flare = BaseFlare * FMath::Square(1.0 - T01);
			// Bulges fade out towards the top edge, which must stay on the contour (it is shared with the cap).
			const double Bulge = Roughness * FMath::Min(1.0, 2.0 * (1.0 - T01)) * Noise::Gradient2D(P.X * RoughFrequency + T01 * 1.7, P.Y * RoughFrequency, Seed + 17u);
			const FVector2D Q = P + Open * (Flare + Bulge);
			AddVertex(FVector3d(Q.X, Q.Y, FMath::Lerp(Bottom, Top, T01)), uint8(Row));
		}
		Edge.Top = AddVertex(FVector3d(P.X, P.Y, Top), uint8(NumRows));
		return Edge;
	};
	auto RowVertex = [&](const FEdgeVertices& Edge, int32 Row) { return Row >= NumRows ? Edge.Top : Edge.FirstRow + Row; };

	auto AddTriangle = [&](int32 A, int32 B, int32 C, bool bIsCap)
	{
		Out.Triangles.Add(FIndex3i(A, B, C));
		Out.bCap.Add(bIsCap);
	};

	// --- Marching squares: per cell, the rock polygon(s) become cap fans, their contour sides become wall strips ----
	TArray<FCellItem, TInlineAllocator<8>> Items;
	TArray<FCellItem, TInlineAllocator<8>> Polygon;
	TArray<const FEdgeVertices*, TInlineAllocator<8>> ItemEdges;
	TArray<const FEdgeVertices*, TInlineAllocator<8>> PolygonEdges;
	auto EmitPolygon = [&]()
	{
		if (Polygon.Num() < 3)
		{
			return;
		}
		/**
		 * The items are in counter-clockwise order (seen from +Z in X/Y): rock lies to the left of every side.
		 * Cap: a fan, wound clockwise for Unreal's front faces (up).
		 * Start at a corner when there is one.
		 */
		int32 Start = 0;
		for (int32 I = 0; I < Polygon.Num(); ++I)
		{
			if (!Polygon[I].bEdge) { Start = I; break; }
		}
		for (int32 K = 1; K + 1 < Polygon.Num(); ++K)
		{
			AddTriangle(Polygon[Start].Vertex, Polygon[(Start + K + 1) % Polygon.Num()].Vertex, Polygon[(Start + K) % Polygon.Num()].Vertex, true);
		}
		// Walls: each side between two crossings is a piece of the contour (rock on its left, open cave on its right).
		for (int32 I = 0; I < Polygon.Num(); ++I)
		{
			const int32 J = (I + 1) % Polygon.Num();
			if (!Polygon[I].bEdge || !Polygon[J].bEdge)
			{
				continue;
			}
			const FEdgeVertices& EA = *PolygonEdges[I];
			const FEdgeVertices& EB = *PolygonEdges[J];
			for (int32 Row = 0; Row < NumRows; ++Row)
			{
				const int32 A0 = RowVertex(EA, Row), A1 = RowVertex(EA, Row + 1);
				const int32 B0 = RowVertex(EB, Row), B1 = RowVertex(EB, Row + 1);
				// Faces point into the open cave (to the right of A -> B).
				AddTriangle(A0, B1, B0, false);
				AddTriangle(A0, A1, B1, false);
			}
		}
	};

	for (int32 Y = 0; Y + 1 < Grid.SizeY; ++Y)
	{
		for (int32 X = 0; X + 1 < Grid.SizeX; ++X)
		{
			// Corners counter-clockwise: (X, Y), (X + 1, Y), (X + 1, Y + 1), (X, Y + 1).
			const FIntPoint C[4] = { { X, Y }, { X + 1, Y }, { X + 1, Y + 1 }, { X, Y + 1 } };
			bool bRock[4];
			int32 NumRock = 0;
			for (int32 K = 0; K < 4; ++K)
			{
				bRock[K] = V[Grid.Index(C[K].X, C[K].Y)] > 0.f;
				NumRock += bRock[K] ? 1 : 0;
			}
			if (NumRock == 0)
			{
				continue;
			}

			// Boundary walk: corner K, then the crossing on the side K -> K + 1 if the side changes sign.
			Items.Reset();
			ItemEdges.Reset();
			for (int32 K = 0; K < 4; ++K)
			{
				const int32 N = (K + 1) % 4;
				if (bRock[K])
				{
					Items.Add({ Corner(C[K].X, C[K].Y), false });
					ItemEdges.Add(nullptr);
				}
				if (bRock[K] != bRock[N])
				{
					const FEdgeVertices& Edge = Crossing(C[K].X, C[K].Y, C[N].X, C[N].Y);
					Items.Add({ Edge.Top, true });
					ItemEdges.Add(&Edge);
				}
			}

			const bool bSaddle = NumRock == 2 && bRock[0] == bRock[2];
			const float Centre = 0.25f * (V[Grid.Index(C[0].X, C[0].Y)] + V[Grid.Index(C[1].X, C[1].Y)] + V[Grid.Index(C[2].X, C[2].Y)] + V[Grid.Index(C[3].X, C[3].Y)]);
			if (bSaddle && Centre <= 0.f)
			{
				// Two separate rock corners: one triangle each (crossing before, corner, crossing after).
				for (int32 I = 0; I < Items.Num(); ++I)
				{
					if (Items[I].bEdge)
					{
						continue;
					}
					const int32 Prev = (I + Items.Num() - 1) % Items.Num();
					const int32 Next = (I + 1) % Items.Num();
					Polygon = { Items[Prev], Items[I], Items[Next] };
					PolygonEdges = { ItemEdges[Prev], ItemEdges[I], ItemEdges[Next] };
					EmitPolygon();
				}
			}
			else
			{
				// One rock polygon (for a saddle with a rock centre: the cell minus the two open corners).
				Polygon = Items;
				PolygonEdges = ItemEdges;
				EmitPolygon();
			}
		}
	}

	// --- Normals (area-weighted, separately for walls and cap: the shared top edge is a hard crease) ---------------
	Out.WallNormals.SetNumZeroed(Out.Positions.Num());
	Out.CapNormals.SetNumZeroed(Out.Positions.Num());
	for (int32 T = 0; T < Out.Triangles.Num(); ++T)
	{
		AccumulateNormal(Out.bCap[T] ? Out.CapNormals : Out.WallNormals, Out.Positions, Out.Triangles[T]);
	}
	for (FVector3f& N : Out.WallNormals) { N = N.GetSafeNormal(); }
	for (FVector3f& N : Out.CapNormals) { N = N.GetSafeNormal(UE_SMALL_NUMBER, FVector3f::UpVector); }

	// --- Chunks: the heightfield's chunk grid when there is one -----------------------------------------------------
	const FMapHeightField& HF = Layout.HeightField;
	Out.MaskBounds = FBox2D(Grid.Origin, Grid.Position(Grid.SizeX - 1, Grid.SizeY - 1));
	Out.ChunkOrigin = HF.IsValid() ? HF.Origin : Grid.Origin;
	Out.ChunkSize = HF.IsValid() ? FMath::Max(double(HF.ChunkCells) * HF.CellSize, 1000.0) : 6400.0;
	const FVector2D Extent = Out.MaskBounds.Max - Out.ChunkOrigin;
	Out.NumChunksX = FMath::Max(1, FMath::CeilToInt32(Extent.X / Out.ChunkSize));
	Out.NumChunksY = FMath::Max(1, FMath::CeilToInt32(Extent.Y / Out.ChunkSize));
	Out.Chunks.SetNumUninitialized(Out.Triangles.Num());
	for (int32 T = 0; T < Out.Triangles.Num(); ++T)
	{
		const FIndex3i& Tri = Out.Triangles[T];
		const FVector3d Centroid = (Out.Positions[Tri.A] + Out.Positions[Tri.B] + Out.Positions[Tri.C]) / 3.0;
		const int32 CX = FMath::Clamp(FMath::FloorToInt32((Centroid.X - Out.ChunkOrigin.X) / Out.ChunkSize), 0, Out.NumChunksX - 1);
		const int32 CY = FMath::Clamp(FMath::FloorToInt32((Centroid.Y - Out.ChunkOrigin.Y) / Out.ChunkSize), 0, Out.NumChunksY - 1);
		Out.Chunks[T] = CY * Out.NumChunksX + CX;
	}
	return Out;
}

void UMapForgeRealizer_CaveWalls::GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const
{
	OutEntries.Add({ EMapForgeThemeEntryKind::Material, MaterialTag, !FallbackMaterial.IsNull() });
}

void UMapForgeRealizer_CaveWalls::Prepare(FMapForgePrepareContext& Ctx)
{
	using namespace UE::MapForge;
	using namespace UE::Geometry;

	if (!Ctx.Layout.FindMask(MaskName))
	{
		Ctx.Warning(FString::Printf(TEXT("Layout has no '%s' mask: no cave walls."), *MaskName.ToString()));
		return;
	}
	MaterialPath = Realize::FindMaterialPath(Ctx.Theme, MaterialTag, FallbackMaterial);
	Ctx.RequestAsset(MaterialPath);

	const FMapForgeCaveWallMesh Mesh = BuildWallMesh(Ctx.Layout);
	if (Ctx.IsCancelled() || Mesh.IsEmpty())
	{
		return;
	}
	NumPreparedTriangles = Mesh.Triangles.Num();
	CeilingBox = FBox(FVector(Mesh.MaskBounds.Min.X, Mesh.MaskBounds.Min.Y, Mesh.MaxZ + CeilingOffset), FVector(Mesh.MaskBounds.Max.X, Mesh.MaskBounds.Max.Y, Mesh.MaxZ + CeilingOffset));
	CutawayBounds = Ctx.Layout.Header.Bounds.bIsValid ? Ctx.Layout.Header.Bounds : Mesh.MaskBounds;

	// Triangles per chunk (in triangle order, so every chunk mesh is deterministic).
	const int32 NumChunks = Mesh.NumChunksX * Mesh.NumChunksY;
	TArray<TArray<int32>> ChunkTriangles;
	ChunkTriangles.SetNum(NumChunks);
	for (int32 T = 0; T < Mesh.Triangles.Num(); ++T)
	{
		ChunkTriangles[Mesh.Chunks[T]].Add(T);
	}

	ChunkMeshes.SetNum(NumChunks);
	ParallelFor(NumChunks, [&](int32 ChunkIndex)
	{
		if (Ctx.IsCancelled() || ChunkTriangles[ChunkIndex].IsEmpty())
		{
			return;
		}
		FChunkMesh& Chunk = ChunkMeshes[ChunkIndex];
		const int32 CX = ChunkIndex % Mesh.NumChunksX;
		const int32 CY = ChunkIndex / Mesh.NumChunksX;
		Chunk.Origin = FVector(Mesh.ChunkOrigin.X + CX * Mesh.ChunkSize, Mesh.ChunkOrigin.Y + CY * Mesh.ChunkSize, 0.0);

		for (const bool bIsCap : { false, true })
		{
			TSharedPtr<FDynamicMesh3> Part = MakeShared<FDynamicMesh3>();
			Part->EnableAttributes();
			FDynamicMeshNormalOverlay* Normals = Part->Attributes()->PrimaryNormals();
			FDynamicMeshUVOverlay* UV0 = Part->Attributes()->GetUVLayer(0);
			TMap<int32, int32> Remap;
			auto Local = [&](int32 Vertex)
			{
				if (const int32* Found = Remap.Find(Vertex))
				{
					return *Found;
				}
				const FVector3d& P = Mesh.Positions[Vertex];
				const int32 New = Part->AppendVertex(P - FVector3d(Chunk.Origin));
				Normals->AppendElement(bIsCap ? Mesh.CapNormals[Vertex] : Mesh.WallNormals[Vertex]);
				// World-space planar UVs (1 unit per metre); walls run along X + Y, the material may use world-aligned mapping instead.
				UV0->AppendElement(bIsCap ? FVector2f(float(P.X / 100.0), float(P.Y / 100.0)) : FVector2f(float((P.X + P.Y) / 141.4), float(-P.Z / 100.0)));
				Remap.Add(Vertex, New);
				return New;
			};
			for (const int32 T : ChunkTriangles[ChunkIndex])
			{
				if (Mesh.bCap[T] != bIsCap)
				{
					continue;
				}
				const FIndex3i& Tri = Mesh.Triangles[T];
				const FIndex3i L(Local(Tri.A), Local(Tri.B), Local(Tri.C));
				const int32 NewTri = Part->AppendTriangle(L);
				if (NewTri >= 0)
				{
					Normals->SetTriangle(NewTri, L);
					UV0->SetTriangle(NewTri, L);
				}
			}
			if (Part->TriangleCount() > 0)
			{
				(bIsCap ? Chunk.Cap : Chunk.Walls) = MoveTemp(Part);
			}
		}
	});
	NextChunk = 0;
	bCeilingDone = false;
}

EMapForgeApplyResult UMapForgeRealizer_CaveWalls::Apply(FMapForgeApplyContext& Ctx)
{
	if (!WallMaterial)
	{
		UMaterialInterface* Material = Cast<UMaterialInterface>(MaterialPath.ResolveObject());
		if (!Material)
		{
			Material = UMaterial::GetDefaultMaterial(MD_Surface);
		}
		WallMaterial = Material;
		const UWorld* World = Ctx.Instance.GetWorld();
		if (bCutaway && World && World->IsGameWorld() && World->GetNetMode() != NM_DedicatedServer && !ChunkMeshes.IsEmpty())
		{
			UMaterialInstanceDynamic* Dynamic = UMaterialInstanceDynamic::Create(Material, this);
			WallMaterial = Dynamic;
			Cutaway = CreateComponent<UMapForgeCutawayComponent>(Ctx);
			Cutaway->Materials.Add(Dynamic);
			Cutaway->Radius = CutawayRadius;
			Cutaway->Height = CutawayHeight;
			Cutaway->Softness = CutawaySoftness;
			Cutaway->CameraOffset = CutawayCameraOffset;
			Cutaway->FadeTime = CutawayFadeTime;
			const FTransform& ToWorld = Ctx.Instance.GetActorTransform();
			FBox2D WorldBounds(ForceInit);
			for (const FVector2D& Corner : { CutawayBounds.Min, CutawayBounds.Max, FVector2D(CutawayBounds.Min.X, CutawayBounds.Max.Y), FVector2D(CutawayBounds.Max.X, CutawayBounds.Min.Y) })
			{
				const FVector P = ToWorld.TransformPosition(FVector(Corner.X, Corner.Y, 0.0));
				WorldBounds += FVector2D(P.X, P.Y);
			}
			Cutaway->Bounds = WorldBounds;
			Cutaway->RegisterComponent();
			Cutaway->ClearCut();
		}
	}

	auto MakeComponent = [&](const FVector& Origin, bool bWithCollision)
	{
		UDynamicMeshComponent* Component = CreateComponent<UDynamicMeshComponent>(Ctx);
		Component->SetRelativeLocation(Origin);
		Component->SetCastShadow(bCastShadows);
		Component->bUseAsyncCooking = bAsyncCooking;
		Component->SetComplexAsSimpleCollisionEnabled(bWithCollision, /*bImmediateUpdate*/ false);
		Component->SetCollisionProfileName(bWithCollision ? UCollisionProfile::BlockAll_ProfileName : UCollisionProfile::NoCollision_ProfileName);
		Component->SetCanEverAffectNavigation(bWithCollision);
		Component->ConfigureMaterialSet({ WallMaterial.Get() });
		return Component;
	};

	while (ChunkMeshes.IsValidIndex(NextChunk))
	{
		FChunkMesh& Chunk = ChunkMeshes[NextChunk++];
		if (Chunk.Walls.IsValid())
		{
			UDynamicMeshComponent* Component = MakeComponent(Chunk.Origin, bCollision);
			// Register while empty, then set the mesh (see the Terrain realizer: avoids a synchronous collision cook).
			Component->RegisterComponent();
			Component->SetMesh(MoveTemp(*Chunk.Walls));
			Chunk.Walls.Reset();
			WallComponents.Add(Component);
			if (Cutaway && bCollision)
			{
				Cutaway->Occluders.Add(Component); // The walls decide when the view is blocked.
			}
		}
		if (Chunk.Cap.IsValid())
		{
			// No collision: nothing walks on the rock, and the navmesh must not find islands up there.
			UDynamicMeshComponent* Component = MakeComponent(Chunk.Origin, false);
			Component->RegisterComponent();
			Component->SetMesh(MoveTemp(*Chunk.Cap));
			Chunk.Cap.Reset();
			CapComponents.Add(Component);
		}
		if (Ctx.ShouldYield())
		{
			return EMapForgeApplyResult::Continue;
		}
	}

	if (!bCeilingDone)
	{
		bCeilingDone = true;
		if (Ceiling != EMapForgeCaveCeiling::None && CeilingBox.IsValid)
		{
			using namespace UE::Geometry;
			FDynamicMesh3 Slab;
			Slab.EnableAttributes();
			FDynamicMeshNormalOverlay* Normals = Slab.Attributes()->PrimaryNormals();
			const FVector3d Min = CeilingBox.Min;
			const FVector3d Max = CeilingBox.Max;
			const FVector3d Corners[4] = { { Min.X, Min.Y, Min.Z }, { Max.X, Min.Y, Min.Z }, { Max.X, Max.Y, Min.Z }, { Min.X, Max.Y, Min.Z } };
			// Two faces: down (seen from the cave) and up (casts the sun's shadow whatever the shadow settings).
			for (const bool bUp : { false, true })
			{
				int32 Vertex[4];
				for (int32 K = 0; K < 4; ++K)
				{
					Vertex[K] = Slab.AppendVertex(Corners[K]);
					Normals->AppendElement(bUp ? FVector3f::UpVector : -FVector3f::UpVector);
				}
				const FIndex3i T0 = bUp ? FIndex3i(Vertex[0], Vertex[2], Vertex[1]) : FIndex3i(Vertex[0], Vertex[1], Vertex[2]);
				const FIndex3i T1 = bUp ? FIndex3i(Vertex[0], Vertex[3], Vertex[2]) : FIndex3i(Vertex[0], Vertex[2], Vertex[3]);
				for (const FIndex3i& T : { T0, T1 })
				{
					const int32 Tri = Slab.AppendTriangle(T);
					Normals->SetTriangle(Tri, T);
				}
			}
			UDynamicMeshComponent* Component = MakeComponent(FVector::ZeroVector, false);
			if (Ceiling == EMapForgeCaveCeiling::ShadowOnly)
			{
				Component->SetHiddenInGame(true);
				Component->bCastHiddenShadow = true;
				const UWorld* World = Ctx.Instance.GetWorld();
				if (!World || !World->IsGameWorld())
				{
					Component->SetVisibility(false); // Editor previews: HiddenInGame does not apply there and it would hide the cave.
				}
			}
			Component->RegisterComponent();
			Component->SetMesh(MoveTemp(Slab));
			CapComponents.Add(Component);
		}
	}
	return EMapForgeApplyResult::Done;
}

bool UMapForgeRealizer_CaveWalls::IsAsyncWorkPending() const
{
	if (!bCollision)
	{
		return false;
	}
	for (UDynamicMeshComponent* Component : WallComponents)
	{
		if (IsValid(Component))
		{
			const UBodySetup* Body = Component->GetBodySetup();
			if (!Body || Body->TriMeshGeometries.IsEmpty())
			{
				return true;
			}
		}
	}
	return false;
}

void UMapForgeRealizer_CaveWalls::ResetPreparedData()
{
	ChunkMeshes.Reset();
	NextChunk = 0;
	bCeilingDone = false;
	CeilingBox = FBox(ForceInit);
	CutawayBounds = FBox2D(ForceInit);
	NumPreparedTriangles = 0;
	WallComponents.Reset();
	CapComponents.Reset();
	WallMaterial = nullptr;
	Cutaway = nullptr;
}
