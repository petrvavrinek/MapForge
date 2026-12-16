#include "Realization/MapForgeRealizer_Terrain.h"

#include "Async/ParallelFor.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/CollisionProfile.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeRealizeUtil.h"
#include "Materials/Material.h"
#include "PhysicsEngine/BodySetup.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeTheme.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgeNoise.h"
#include "Util/MapForgeRaster.h"

namespace UE::MapForge::TerrainRealizer
{
	using namespace UE::MapForge;

	/** Seeds (1 = on a path of the given types, within its half width). */
	TArray<uint8> RasterizePaths(const FMapLayout& Layout, const FMapForgeGrid& Grid, const FGameplayTagContainer& Types)
	{
		TArray<uint8> Seeds;
		if (Types.IsEmpty())
		{
			return Seeds;
		}
		for (const FMapPath& Path : Layout.Paths)
		{
			if (Path.Points.Num() < 2 || !NodeUtil::PassesTagFilter(Path.Type, Types, FGameplayTagContainer()))
			{
				continue;
			}
			if (Seeds.IsEmpty())
			{
				Seeds.SetNumZeroed(Grid.Num());
			}
			TArray<FVector2D> Points;
			TArray<float> HalfWidths;
			for (const FMapPathPoint& P : Path.Points)
			{
				Points.Add(P.Pos);
				HalfWidths.Add(P.Width * 0.5f);
			}
			if (Path.bClosed && Points.Num() >= 3)
			{
				Raster::FillPolygon(Grid, Points, Seeds);
			}
			Raster::FillPolyline(Grid, Points, HalfWidths, Path.bClosed, Seeds);
		}
		return Seeds;
	}

	/** Distance (cm) to the nearest seed, or empty if there are no seeds. */
	TArray<float> PathDistanceField(const FMapForgeGrid& Grid, const TArray<uint8>& Seeds)
	{
		return Seeds.IsEmpty() ? TArray<float>() : Raster::DistanceTransform(Grid, Seeds);
	}

	/** Separable box blur, Radius in samples. */
	void BoxBlur(TArray<float>& Values, int32 SizeX, int32 SizeY, int32 Radius)
	{
		if (Radius <= 0)
		{
			return;
		}
		TArray<float> Temp;
		Temp.SetNumUninitialized(Values.Num());
		const float Inv = 1.f / float(2 * Radius + 1);
		ParallelFor(SizeY, [&](int32 Y)
		{
			for (int32 X = 0; X < SizeX; ++X)
			{
				float Sum = 0.f;
				for (int32 K = -Radius; K <= Radius; ++K)
				{
					Sum += Values[Y * SizeX + FMath::Clamp(X + K, 0, SizeX - 1)];
				}
				Temp[Y * SizeX + X] = Sum * Inv;
			}
		});
		ParallelFor(SizeY, [&](int32 Y)
		{
			for (int32 X = 0; X < SizeX; ++X)
			{
				float Sum = 0.f;
				for (int32 K = -Radius; K <= Radius; ++K)
				{
					Sum += Temp[FMath::Clamp(Y + K, 0, SizeY - 1) * SizeX + X];
				}
				Values[Y * SizeX + X] = Sum * Inv;
			}
		});
	}

	/** Region layer weights (up to 4 channels) on a coarse grid, blurred across region borders. */
	struct FRegionWeights
	{
		FMapForgeGrid Grid;
		TArray<float> Channels[UMapForgeTheme::MaxTerrainRegionLayers];
		int32 NumLayers = 0;

		float Sample(int32 Channel, const FVector2D& P) const
		{
			const double FX = FMath::Clamp((P.X - Grid.Origin.X) / Grid.CellSize, 0.0, double(Grid.SizeX - 1));
			const double FY = FMath::Clamp((P.Y - Grid.Origin.Y) / Grid.CellSize, 0.0, double(Grid.SizeY - 1));
			const int32 X0 = FMath::Min(FMath::FloorToInt32(FX), FMath::Max(Grid.SizeX - 2, 0));
			const int32 Y0 = FMath::Min(FMath::FloorToInt32(FY), FMath::Max(Grid.SizeY - 2, 0));
			const int32 X1 = FMath::Min(X0 + 1, Grid.SizeX - 1);
			const int32 Y1 = FMath::Min(Y0 + 1, Grid.SizeY - 1);
			const float TX = float(FX - X0), TY = float(FY - Y0);
			const TArray<float>& V = Channels[Channel];
			return FMath::Lerp(FMath::Lerp(V[Grid.Index(X0, Y0)], V[Grid.Index(X1, Y0)], TX), FMath::Lerp(V[Grid.Index(X0, Y1)], V[Grid.Index(X1, Y1)], TX), TY);
		}
	};

	FRegionWeights BuildRegionWeights(const FMapLayout& Layout, const FMapForgeGrid& HeightGrid, TConstArrayView<FGameplayTag> LayerTags, double BlendDistance)
	{
		FRegionWeights Out;
		Out.NumLayers = FMath::Min(LayerTags.Num(), int32(UMapForgeTheme::MaxTerrainRegionLayers));
		if (Out.NumLayers == 0 || Layout.Regions.IsEmpty())
		{
			Out.NumLayers = 0;
			return Out;
		}
		const double Cell = FMath::Max(HeightGrid.CellSize * 2.0, 200.0);
		const FBox2D Box(HeightGrid.Origin, HeightGrid.Position(HeightGrid.SizeX - 1, HeightGrid.SizeY - 1));
		Out.Grid = FMapForgeGrid::FromBounds(Box, Cell);

		TArray<int8> LayerOfRegion;
		for (const FMapRegion& Region : Layout.Regions)
		{
			int8 Layer = -1;
			for (int32 L = 0; L < Out.NumLayers && Layer < 0; ++L)
			{
				if (LayerTags[L].IsValid() && Region.Tags.HasTag(LayerTags[L]))
				{
					Layer = int8(L);
				}
			}
			LayerOfRegion.Add(Layer);
		}

		for (int32 L = 0; L < Out.NumLayers; ++L)
		{
			Out.Channels[L].SetNumZeroed(Out.Grid.Num());
		}
		const NodeUtil::FRegionLookup Lookup(Layout.Regions);
		ParallelFor(Out.Grid.SizeY, [&](int32 Y)
		{
			for (int32 X = 0; X < Out.Grid.SizeX; ++X)
			{
				const int32 Region = Lookup.Find(Out.Grid.Position(X, Y));
				const int8 Layer = Region != INDEX_NONE ? LayerOfRegion[Region] : int8(-1);
				if (Layer >= 0)
				{
					Out.Channels[Layer][Out.Grid.Index(X, Y)] = 1.f;
				}
			}
		});
		const int32 Radius = FMath::RoundToInt32(BlendDistance * 0.5 / Cell);
		for (int32 L = 0; L < Out.NumLayers; ++L)
		{
			BoxBlur(Out.Channels[L], Out.Grid.SizeX, Out.Grid.SizeY, Radius);
		}
		return Out;
	}

	/** Per-vertex material weights for the whole heightfield. */
	struct FWeights
	{
		TArray<FVector4f> Colors;
		TArray<FVector4f> Regions;
	};
}

UMapForgeRealizer_Terrain::UMapForgeRealizer_Terrain()
{
	MaterialTag = MapForgeTags::Theme_Terrain;
	FallbackMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/MapForge/Materials/M_MapForge_Terrain.M_MapForge_Terrain")));
	RoadTypes.AddTag(MapForgeTags::Path_Road);
	TrailTypes.AddTag(MapForgeTags::Path_Trail);
	WaterTypes.AddTag(MapForgeTags::Path_River);
	WaterTypes.AddTag(MapForgeTags::Path_Lake);
}

void UMapForgeRealizer_Terrain::GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const
{
	OutEntries.Add({ EMapForgeThemeEntryKind::Material, MaterialTag, !FallbackMaterial.IsNull() });
}

void UMapForgeRealizer_Terrain::Prepare(FMapForgePrepareContext& Ctx)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::TerrainRealizer;
	using namespace UE::Geometry;

	const FMapLayout& Layout = Ctx.Layout;
	const FMapHeightField& HF = Layout.HeightField;
	if (!HF.IsValid())
	{
		Ctx.Warning(TEXT("Layout has no heightfield."));
		return;
	}

	MaterialPath = Realize::FindMaterialPath(Ctx.Theme, MaterialTag, FallbackMaterial);
	Ctx.RequestAsset(MaterialPath);

	const Realize::FHeightGrid Heights(HF);
	const FMapForgeGrid& Grid = Heights.Grid;

	// --- Weight fields over the whole map ----------------------------------------------------------------------
	const TArray<float> RoadDist = PathDistanceField(Grid, RasterizePaths(Layout, Grid, RoadTypes));
	const TArray<float> TrailDist = PathDistanceField(Grid, RasterizePaths(Layout, Grid, TrailTypes));
	const TArray<float> WaterDist = PathDistanceField(Grid, RasterizePaths(Layout, Grid, WaterTypes));
	if (Ctx.IsCancelled())
	{
		return;
	}
	TArray<FGameplayTag> LayerTags;
	if (Ctx.Theme)
	{
		LayerTags = Ctx.Theme->TerrainRegionLayers;
	}
	const FRegionWeights RegionWeights = BuildRegionWeights(Layout, Grid, LayerTags, RegionBlendDistance);

	const FMapMask* WallSdf = WallMaskName.IsNone() || WallRockBand <= 0.f ? nullptr : Layout.FindMask(WallMaskName);
	const uint32 NoiseSeed = Realize::MakeSeed(Layout, TEXT("TerrainEdges"));
	const double Soft = FMath::Max<double>(PathEdgeSoftness, 1.0);
	const double SlopeStart = FMath::Tan(FMath::DegreesToRadians(double(FMath::Min(RockSlopeStart, RockSlopeFull))));
	const double SlopeFull = FMath::Tan(FMath::DegreesToRadians(double(FMath::Max(RockSlopeStart, RockSlopeFull))));

	FWeights Weights;
	Weights.Colors.SetNumUninitialized(Grid.Num());
	if (RegionWeights.NumLayers > 0)
	{
		Weights.Regions.SetNumUninitialized(Grid.Num());
	}
	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const int32 Index = Grid.Index(X, Y);
			const FVector2D P = Grid.Position(X, Y);
			// Ragged edges: noise grows from 0 at the path edge to full strength one softness width outside it.
			const double EdgeNoise = PathEdgeNoise * Noise::Gradient2D(P.X / 600.0, P.Y / 600.0, NoiseSeed);
			auto PathWeight = [&](const TArray<float>& Dist)
			{
				if (Dist.IsEmpty())
				{
					return 0.f;
				}
				const double D = Dist[Index];
				return float(1.0 - Raster::SmoothStep(0.0, Soft, D + EdgeNoise * FMath::Min(D / Soft, 1.0)));
			};
			const float Road = PathWeight(RoadDist);
			const float Trail = PathWeight(TrailDist);
			const float Bank = WaterDist.IsEmpty() ? 0.f : float(1.0 - Raster::SmoothStep(BankWidth * 0.5, FMath::Max<double>(BankWidth, 1.0), WaterDist[Index] + EdgeNoise));
			const double Slope = Heights.GradientAt(X, Y).Size();
			float Rock = float(Raster::SmoothStep(SlopeStart, SlopeFull, Slope));
			if (WallSdf)
			{
				// Caves: the floor turns to rock towards the walls (and under them).
				Rock = FMath::Max(Rock, float(Raster::SmoothStep(-double(WallRockBand), 0.0, WallSdf->Sample(P))));
			}
			Weights.Colors[Index] = FVector4f(Road, Trail, Bank, Rock);
			if (RegionWeights.NumLayers > 0)
			{
				FVector4f R(0.f, 0.f, 0.f, 0.f);
				for (int32 L = 0; L < RegionWeights.NumLayers; ++L)
				{
					R[L] = RegionWeights.Sample(L, P);
				}
				Weights.Regions[Index] = R;
			}
		}
	});
	if (Ctx.IsCancelled())
	{
		return;
	}

	// --- Chunk meshes, in parallel ---------------------------------------------------------------------------------
	const int32 ChunkCells = FMath::Max(HF.ChunkCells, 1);
	const int32 NumChunksX = HF.NumChunksX;
	const int32 NumChunksY = HF.NumChunksY;
	Chunks.SetNum(NumChunksX * NumChunksY);
	ParallelFor(Chunks.Num(), [&](int32 ChunkIndex)
	{
		if (Ctx.IsCancelled())
		{
			return;
		}
		const int32 CX = ChunkIndex % NumChunksX;
		const int32 CY = ChunkIndex / NumChunksX;
		// A chunk owns ChunkCells vertices per side and borrows its neighbour's first row/column to close the seam.
		const int32 X0 = CX * ChunkCells, Y0 = CY * ChunkCells;
		const int32 X1 = FMath::Min(X0 + ChunkCells, Grid.SizeX - 1);
		const int32 Y1 = FMath::Min(Y0 + ChunkCells, Grid.SizeY - 1);
		const int32 NX = X1 - X0 + 1, NY = Y1 - Y0 + 1;
		FChunk& Chunk = Chunks[ChunkIndex];
		const FVector2D Origin2D = Grid.Position(X0, Y0);
		Chunk.Origin = FVector(Origin2D.X, Origin2D.Y, 0.0);
		if (NX < 2 || NY < 2)
		{
			return;
		}

		TSharedPtr<FDynamicMesh3> Mesh = MakeShared<FDynamicMesh3>();
		Mesh->EnableAttributes();
		FDynamicMeshAttributeSet* Attributes = Mesh->Attributes();
		Attributes->SetNumUVLayers(3);
		Attributes->EnablePrimaryColors();
		FDynamicMeshNormalOverlay* Normals = Attributes->PrimaryNormals();
		FDynamicMeshColorOverlay* Colors = Attributes->PrimaryColors();
		FDynamicMeshUVOverlay* UV0 = Attributes->GetUVLayer(0);
		FDynamicMeshUVOverlay* UV1 = Attributes->GetUVLayer(1);
		FDynamicMeshUVOverlay* UV2 = Attributes->GetUVLayer(2);

		// Vertex i and element i of every overlay are the same grid sample.
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			for (int32 X = X0; X <= X1; ++X)
			{
				const int32 Index = Grid.Index(X, Y);
				const FVector2D P = Grid.Position(X, Y);
				Mesh->AppendVertex(FVector3d(P.X - Origin2D.X, P.Y - Origin2D.Y, Heights.Heights[Index]));
				Normals->AppendElement(Heights.NormalAt(X, Y));
				Colors->AppendElement(Weights.Colors[Index]);
				UV0->AppendElement(FVector2f(float(P.X / 100.0), float(P.Y / 100.0)));
				const FVector4f R = Weights.Regions.IsEmpty() ? FVector4f(0.f, 0.f, 0.f, 0.f) : Weights.Regions[Index];
				UV1->AppendElement(FVector2f(R.X, R.Y));
				UV2->AppendElement(FVector2f(R.Z, R.W));
			}
		}

		auto IsHole = [&](int32 LX, int32 LY) { return !Heights.Holes.IsEmpty() && Heights.Holes[Grid.Index(X0 + LX, Y0 + LY)] != 0; };
		auto AddTriangle = [&](int32 A, int32 B, int32 C)
		{
			const int32 Tri = Mesh->AppendTriangle(A, B, C);
			if (Tri >= 0)
			{
				const FIndex3i Elements(A, B, C);
				Normals->SetTriangle(Tri, Elements);
				Colors->SetTriangle(Tri, Elements);
				UV0->SetTriangle(Tri, Elements);
				UV1->SetTriangle(Tri, Elements);
				UV2->SetTriangle(Tri, Elements);
			}
		};
		for (int32 LY = 0; LY + 1 < NY; ++LY)
		{
			for (int32 LX = 0; LX + 1 < NX; ++LX)
			{
				if (IsHole(LX, LY) || IsHole(LX + 1, LY) || IsHole(LX, LY + 1) || IsHole(LX + 1, LY + 1))
				{
					continue;
				}
				const int32 I00 = LY * NX + LX;
				const int32 I10 = I00 + 1;
				const int32 I01 = I00 + NX;
				const int32 I11 = I01 + 1;
				// Wound so the faces point up (+Z) in Unreal's left-handed convention.
				AddTriangle(I00, I11, I10);
				AddTriangle(I00, I01, I11);
			}
		}
		Chunk.NumTriangles = Mesh->TriangleCount();
		Chunk.Mesh = MoveTemp(Mesh);
	});
	NextChunk = 0;
}

EMapForgeApplyResult UMapForgeRealizer_Terrain::Apply(FMapForgeApplyContext& Ctx)
{
	UMaterialInterface* Material = Cast<UMaterialInterface>(MaterialPath.ResolveObject());
	if (!Material)
	{
		Material = UMaterial::GetDefaultMaterial(MD_Surface);
	}

	while (Chunks.IsValidIndex(NextChunk))
	{
		FChunk& Chunk = Chunks[NextChunk++];
		if (!Chunk.Mesh.IsValid() || Chunk.NumTriangles == 0)
		{
			continue;
		}
		UDynamicMeshComponent* Component = CreateComponent<UDynamicMeshComponent>(Ctx);
		Component->SetRelativeLocation(Chunk.Origin);
		Component->SetCastShadow(bCastShadows);
		Component->bUseAsyncCooking = bAsyncCooking;
		Component->SetComplexAsSimpleCollisionEnabled(bCollision, /*bImmediateUpdate*/ false);
		Component->SetCollisionProfileName(bCollision ? UCollisionProfile::BlockAll_ProfileName : UCollisionProfile::NoCollision_ProfileName);
		Component->ConfigureMaterialSet({ Material });
		// Register while empty, then set the mesh: registering a mesh with triangles would cook its collision synchronously while creating the physics state.
		Component->RegisterComponent();
		Component->SetMesh(MoveTemp(*Chunk.Mesh));
		Chunk.Mesh.Reset();
		ChunkComponents.Add(Component);

		if (Ctx.ShouldYield())
		{
			return Chunks.IsValidIndex(NextChunk) ? EMapForgeApplyResult::Continue : EMapForgeApplyResult::Done;
		}
	}
	return EMapForgeApplyResult::Done;
}

bool UMapForgeRealizer_Terrain::IsAsyncWorkPending() const
{
	if (!bCollision)
	{
		return false;
	}
	for (UDynamicMeshComponent* Component : ChunkComponents)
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

void UMapForgeRealizer_Terrain::ResetPreparedData()
{
	Chunks.Reset();
	NextChunk = 0;
	ChunkComponents.Reset();
}
