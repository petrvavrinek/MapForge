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
	for (const FMapPath& Path : Layout.Paths)
	{
		if (Path.bClosed && Path.Points.Num() >= 3 && NodeUtil::PassesTagFilter(Path.Type, LakeTypes, None))
		{
			TArray<FVector2D>& Outline = LakeOutlines.AddDefaulted_GetRef();
			for (const FMapPathPoint& P : Path.Points)
			{
				Outline.Add(P.Pos);
			}
		}
	}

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
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			if (LakeOutlines.ContainsByPredicate([&](const TArray<FVector2D>& Outline) { return Geometry::IsPointInPolygon(Outline, Points[I]); }))
			{
				// Keep one sample inside so the ribbon tucks under the lake surface.
				Points.SetNum(FMath::Min(I + 1, Points.Num()));
				Widths.SetNum(Points.Num());
				break;
			}
		}
		if (Points.Num() < 2)
		{
			continue;
		}

		const TArray<FVector2D> Normals = Realize::PolylineNormals(Points);
		TArray<double> Levels;
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			const double HalfWidth = Widths[I] * 0.5;
			Levels.Add(FMath::Min(Heights.Sample(Points[I] + Normals[I] * HalfWidth), Heights.Sample(Points[I] - Normals[I] * HalfWidth)));
		}
		MovingAverage(Levels, FMath::RoundToInt32(LevelSmoothing * 0.5 / FMath::Max(RiverStep, 1.f)));
		for (int32 I = 1; I < Levels.Num(); ++I)
		{
			Levels[I] = FMath::Min(Levels[I], Levels[I - 1]); // Never flows uphill.
		}

		FSurfaceBuilder Builder;
		double Along = 0.0;
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			if (I > 0)
			{
				Along += FVector2D::Distance(Points[I - 1], Points[I]);
			}
			const double HalfWidth = Widths[I] * 0.5 + ShoreOverlap;
			const double Z = Levels[I] - SurfaceOffset;
			const float V = float(Along / FMath::Max(2.0 * HalfWidth, 1.0));
			const FVector2D Left = Points[I] + Normals[I] * HalfWidth;
			const FVector2D Right = Points[I] - Normals[I] * HalfWidth;
			Builder.AddVertex(FVector3d(Left.X, Left.Y, Z), FVector2f(0.f, V));
			Builder.AddVertex(FVector3d(Right.X, Right.Y, Z), FVector2f(1.f, V));
			if (I > 0)
			{
				const int32 L0 = 2 * (I - 1), R0 = L0 + 1, L1 = 2 * I, R1 = L1 + 1;
				Builder.AddTriangle(L0, R0, R1);
				Builder.AddTriangle(L0, R1, L1);
			}
		}
		Bodies.Add({ Builder.Mesh, RiverMaterial });
		Ctx.RequestAsset(RiverMaterial);
	}

	for (const TArray<FVector2D>& Outline : LakeOutlines)
	{
		double Level = UE_BIG_NUMBER;
		for (const FVector2D& P : Outline)
		{
			Level = FMath::Min(Level, Heights.Sample(P));
		}
		const FVector2D Center = Geometry::Centroid(Outline);
		TArray<FVector2d> Expanded;
		for (const FVector2D& P : Outline)
		{
			Expanded.Add(P + (P - Center).GetSafeNormal() * ShoreOverlap);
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

void UMapForgeRealizer_Water::ResetPreparedData()
{
	Bodies.Reset();
	NextBody = 0;
}
