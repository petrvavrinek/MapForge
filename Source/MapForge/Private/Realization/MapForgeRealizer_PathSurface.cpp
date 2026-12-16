#include "Realization/MapForgeRealizer_PathSurface.h"

#include "Components/SplineMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeRealizeUtil.h"
#include "Materials/MaterialInterface.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "Realization/MapForgeTheme.h"
#include "Util/MapForgeNodeUtil.h"

namespace UE::MapForge::PathSurfaceRealizer
{
	/** Pieces are left out this close to a portal, cm (the path runs into the portal pad). */
	constexpr double PortalClearance = 1200.0;
}

UMapForgeRealizer_PathSurface::UMapForgeRealizer_PathSurface()
{
	FMapForgePathEdgeRule& Road = Edges.AddDefaulted_GetRef();
	Road.PathType = MapForgeTags::Path_Road;
	Road.ThemeTag = MapForgeTags::Theme_PathEdge_Road;

	FMapForgePathEdgeRule& Trail = Edges.AddDefaulted_GetRef();
	Trail.PathType = MapForgeTags::Path_Trail;
	Trail.ThemeTag = MapForgeTags::Theme_PathEdge_Trail;
	Trail.GapChance = 0.3f;

	WaterTypes.AddTag(MapForgeTags::Path_River);
	WaterTypes.AddTag(MapForgeTags::Path_Lake);
}

void UMapForgeRealizer_PathSurface::GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const
{
	OutDependencies.Add(UMapForgeRealizer_Terrain::StaticClass());
}

void UMapForgeRealizer_PathSurface::GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const
{
	for (const FMapForgePathEdgeRule& Rule : Edges)
	{
		OutEntries.Add({ EMapForgeThemeEntryKind::MeshSet, Rule.ThemeTag, /*bOptional*/ true });
	}
}

void UMapForgeRealizer_PathSurface::Prepare(FMapForgePrepareContext& Ctx)
{
	using namespace UE::MapForge;

	const FMapLayout& Layout = Ctx.Layout;
	if (!Ctx.Theme)
	{
		return; // Edge pieces come only from a theme.
	}
	const Realize::FHeightGrid Heights(Layout.HeightField);
	if (!Heights.IsValid())
	{
		return;
	}

	TArray<NodeUtil::FPathShape> WaterShapes;
	for (const FMapPath& Path : Layout.Paths)
	{
		if (NodeUtil::PassesTagFilter(Path.Type, WaterTypes, FGameplayTagContainer()))
		{
			WaterShapes.Add(NodeUtil::MakePathShape(Path));
		}
	}
	auto IsClear = [&](const FVector2D& P)
	{
		if (!WaterShapes.IsEmpty() && NodeUtil::DistanceToPathEdges(WaterShapes, P) < WaterClearance)
		{
			return false;
		}
		return !Layout.Portals.ContainsByPredicate([&P](const FMapPortal& Portal)
		{
			return FVector2D::DistSquared(NodeUtil::Pos2D(Portal.Transform), P) < FMath::Square(PathSurfaceRealizer::PortalClearance);
		});
	};

	const uint32 Seed = Realize::MakeSeed(Layout, TEXT("PathEdges"));
	for (const FMapForgePathEdgeRule& Rule : Edges)
	{
		const FMapForgeThemeMeshSet* Set = Ctx.Theme->FindMeshSet(Rule.ThemeTag);
		if (!Set || !Rule.PathType.IsValid())
		{
			continue;
		}
		for (int32 PathIndex = 0; PathIndex < Layout.Paths.Num(); ++PathIndex)
		{
			const FMapPath& Path = Layout.Paths[PathIndex];
			if (Path.bClosed || Path.Points.Num() < 2 || !Path.Type.MatchesTag(Rule.PathType))
			{
				continue;
			}
			TArray<FVector2D> Points;
			TArray<float> Widths;
			Realize::ResamplePath(Path, Rule.SegmentLength, Points, Widths);
			const TArray<FVector2D> Normals = Realize::PolylineNormals(Points);
			const int32 Num = Points.Num();

			for (int32 Side = 0; Side < 2; ++Side)
			{
				const double Sign = Side == 0 ? 1.0 : -1.0;
				TArray<FVector> Edge;
				for (int32 I = 0; I < Num; ++I)
				{
					const FVector2D Q = Points[I] + Normals[I] * Sign * (Widths[I] * 0.5 + Rule.EdgeOffset);
					Edge.Add(FVector(Q.X, Q.Y, Heights.Sample(Q) + Rule.HeightOffset));
				}
				for (int32 I = 0; I + 1 < Num; ++I)
				{
					const FVector2D A(Edge[I].X, Edge[I].Y), B(Edge[I + 1].X, Edge[I + 1].Y);
					if (!IsClear(A) || !IsClear(B) || !IsClear((A + B) * 0.5))
					{
						continue;
					}
					const int32 Key = PathIndex * 2 + Side;
					if (Realize::Hash01(Seed, Key, I, 1) < Rule.GapChance)
					{
						continue;
					}
					const int32 Variant = Set->PickVariant(Realize::Hash01(Seed, Key, I, 2));
					if (Variant == INDEX_NONE)
					{
						continue;
					}
					const FMapForgeThemeMesh& Mesh = Set->Meshes[Variant];
					FPiece& Piece = Pieces.AddDefaulted_GetRef();
					Piece.Start = Edge[I];
					Piece.End = Edge[I + 1];
					// Central-difference tangents so consecutive pieces join smoothly.
					const double Length = FVector::Dist(Piece.Start, Piece.End);
					Piece.StartTangent = (Edge[I + 1] - Edge[FMath::Max(I - 1, 0)]).GetSafeNormal() * Length;
					Piece.EndTangent = (Edge[FMath::Min(I + 2, Num - 1)] - Edge[I]).GetSafeNormal() * Length;
					Piece.Mesh = Mesh.Mesh.ToSoftObjectPath();
					Ctx.RequestAsset(Piece.Mesh);
					for (const TSoftObjectPtr<UMaterialInterface>& Material : Mesh.OverrideMaterials)
					{
						Piece.Materials.Add(Material.ToSoftObjectPath());
						Ctx.RequestAsset(Material.ToSoftObjectPath());
					}
				}
			}
		}
	}
	NextPiece = 0;
}

EMapForgeApplyResult UMapForgeRealizer_PathSurface::Apply(FMapForgeApplyContext& Ctx)
{
	while (Pieces.IsValidIndex(NextPiece))
	{
		const FPiece& Piece = Pieces[NextPiece++];
		UStaticMesh* Mesh = Cast<UStaticMesh>(Piece.Mesh.ResolveObject());
		if (!Mesh)
		{
			continue;
		}
		USplineMeshComponent* Component = CreateComponent<USplineMeshComponent>(Ctx);
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetStaticMesh(Mesh);
		Component->SetStartAndEnd(Piece.Start, Piece.StartTangent, Piece.End, Piece.EndTangent, /*bUpdateMesh*/ false);
		for (int32 Slot = 0; Slot < Piece.Materials.Num(); ++Slot)
		{
			if (UMaterialInterface* Material = Cast<UMaterialInterface>(Piece.Materials[Slot].ResolveObject()))
			{
				Component->SetMaterial(Slot, Material);
			}
		}
		Component->SetCollisionProfileName(bCollision ? UCollisionProfile::BlockAll_ProfileName : UCollisionProfile::NoCollision_ProfileName);
		Component->RegisterComponent();
		if (Ctx.ShouldYield())
		{
			return Pieces.IsValidIndex(NextPiece) ? EMapForgeApplyResult::Continue : EMapForgeApplyResult::Done;
		}
	}
	return EMapForgeApplyResult::Done;
}

void UMapForgeRealizer_PathSurface::ResetPreparedData()
{
	Pieces.Reset();
	NextPiece = 0;
}
