#include "Realization/MapForgeRealizer_Cliffs.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeRealizeUtil.h"
#include "Materials/MaterialInterface.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "Realization/MapForgeTheme.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"

UMapForgeRealizer_Cliffs::UMapForgeRealizer_Cliffs()
{
	PlateauTag = MapForgeTags::Theme_Cliff;
	RimTag = MapForgeTags::Theme_Cliff_Rim;
}

void UMapForgeRealizer_Cliffs::GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const
{
	OutDependencies.Add(UMapForgeRealizer_Terrain::StaticClass());
}

void UMapForgeRealizer_Cliffs::GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const
{
	// Plateau pieces stand in for missing rim pieces.
	OutEntries.Add({ EMapForgeThemeEntryKind::MeshSet, PlateauTag, /*bOptional*/ false });
	OutEntries.Add({ EMapForgeThemeEntryKind::MeshSet, RimTag, /*bOptional*/ true });
}

void UMapForgeRealizer_Cliffs::Prepare(FMapForgePrepareContext& Ctx)
{
	using namespace UE::MapForge;

	const FMapLayout& Layout = Ctx.Layout;
	const FMapHeightField& HF = Layout.HeightField;
	const FMapForgeThemeMeshSet* PlateauSet = Ctx.Theme ? Ctx.Theme->FindMeshSet(PlateauTag) : nullptr;
	const FMapForgeThemeMeshSet* RimSet = Ctx.Theme ? Ctx.Theme->FindMeshSet(RimTag) : nullptr;
	if (!RimSet)
	{
		RimSet = PlateauSet;
	}
	if (!PlateauSet && !RimSet)
	{
		Ctx.Warning(TEXT("The theme has no cliff pieces; nothing to place."));
		return;
	}
	const Realize::FHeightGrid Heights(HF);
	if (!Heights.IsValid())
	{
		return;
	}

	// Variants are registered on first use, so their order (and the ISM order) is deterministic.
	TMap<FString, int32> VariantIndex;
	auto GetVariant = [&](const FMapForgeThemeMeshSet& Set, int32 MeshIndex)
	{
		const FMapForgeThemeMesh& Mesh = Set.Meshes[MeshIndex];
		const FString Key = FString::Printf(TEXT("%s#%d"), *Set.Tag.ToString(), MeshIndex);
		if (const int32* Found = VariantIndex.Find(Key))
		{
			return *Found;
		}
		FVariant& Variant = Variants.AddDefaulted_GetRef();
		Variant.Mesh = Mesh.Mesh.ToSoftObjectPath();
		Ctx.RequestAsset(Variant.Mesh);
		for (const TSoftObjectPtr<UMaterialInterface>& Material : Mesh.OverrideMaterials)
		{
			Variant.Materials.Add(Material.ToSoftObjectPath());
			Ctx.RequestAsset(Material.ToSoftObjectPath());
		}
		return VariantIndex.Add(Key, Variants.Num() - 1);
	};
	const double ChunkSize = double(FMath::Max(HF.ChunkCells, 1)) * HF.CellSize;
	auto ChunkOf = [&](const FVector2D& P)
	{
		const int32 CX = FMath::Clamp(FMath::FloorToInt32((P.X - HF.Origin.X) / ChunkSize), 0, FMath::Max(HF.NumChunksX - 1, 0));
		const int32 CY = FMath::Clamp(FMath::FloorToInt32((P.Y - HF.Origin.Y) / ChunkSize), 0, FMath::Max(HF.NumChunksY - 1, 0));
		return CY * HF.NumChunksX + CX;
	};
	bool bCapped = false;
	auto AddPiece = [&](const FMapForgeThemeMeshSet& Set, float Random01, const FVector& Base, const FRotator& Rotation, const FVector& Size)
	{
		if (Pieces.Num() >= MaxPieces)
		{
			bCapped = true;
			return false;
		}
		const int32 MeshIndex = Set.PickVariant(Random01);
		if (MeshIndex == INDEX_NONE)
		{
			return false;
		}
		FPiece& Piece = Pieces.AddDefaulted_GetRef();
		Piece.Variant = GetVariant(Set, MeshIndex);
		Piece.Chunk = ChunkOf(FVector2D(Base.X, Base.Y));
		Piece.Base = Base;
		Piece.Rotation = Rotation;
		Piece.Size = Size;
		return true;
	};

	const FMapMask* CliffMask = CliffMaskName.IsNone() ? nullptr : Layout.FindMask(CliffMaskName);
	const FMapMask* Exclusion = ExclusionMaskName.IsNone() ? nullptr : Layout.FindMask(ExclusionMaskName);
	const TArray<FVector2D> Outline = Realize::GetPlayableOutline(Layout);
	const uint32 Seed = Realize::MakeSeed(Layout, TEXT("Cliffs"));
	auto Jitter = [&](int32 A, int32 B, uint32 Channel, double Amount) { return (Realize::Hash01(Seed, A, B, Channel) * 2.0 - 1.0) * Amount; };

	// --- Plateau risers --------------------------------------------------------------------------------------------
	if (PlateauSet && Layout.Header.Bounds.bIsValid)
	{
		const double MinSlope = FMath::Tan(FMath::DegreesToRadians(double(MinSlopeDegrees)));
		const double Spacing = PieceSpacing;
		const FBox2D& Bounds = Layout.Header.Bounds;
		const int32 NX = FMath::CeilToInt32(Bounds.GetSize().X / Spacing);
		const int32 NY = FMath::CeilToInt32(Bounds.GetSize().Y / Spacing);
		const double Search = 900.0;
		const double SearchStep = FMath::Max(HF.CellSize * 0.5, 25.0);
		for (int32 IY = 0; IY < NY && !Ctx.IsCancelled(); ++IY)
		{
			for (int32 IX = 0; IX < NX; ++IX)
			{
				const FVector2D P = Bounds.Min + FVector2D((IX + 0.5) * Spacing + Jitter(IX, IY, 0, 0.35 * Spacing), (IY + 0.5) * Spacing + Jitter(IX, IY, 1, 0.35 * Spacing));
				const FVector2D Gradient = Heights.Gradient(P);
				const double Slope = Gradient.Size();
				if (Slope < MinSlope)
				{
					continue;
				}
				if ((CliffMask && CliffMask->Sample(P) < 0.4f) || (Exclusion && Exclusion->Sample(P) >= 0.5f))
				{
					continue;
				}
				if (Outline.Num() >= 3 && !Geometry::IsPointInPolygon(Outline, P))
				{
					continue; // The rim pass covers the outside.
				}
				// Riser extent along the slope.
				const FVector2D Down = -Gradient / Slope;
				double Top = Heights.Sample(P);
				double Bottom = Top;
				for (double T = SearchStep; T <= Search; T += SearchStep)
				{
					Top = FMath::Max(Top, Heights.Sample(P - Down * T));
					Bottom = FMath::Min(Bottom, Heights.Sample(P + Down * T));
				}
				const double Riser = Top - Bottom;
				if (Riser < MinRiserHeight)
				{
					continue;
				}
				const double Scale = 0.85 + 0.3 * Realize::Hash01(Seed, IX, IY, 2);
				const FVector Size(
					FMath::Max(Riser * 0.6, 150.0) * Scale,
					Spacing * WidthFactor * Scale,
					Riser + BuryDepth + TopOffset);
				const FRotator Rotation(
					Jitter(IX, IY, 3, TiltJitter),
					FMath::RadiansToDegrees(FMath::Atan2(Down.Y, Down.X)) + Jitter(IX, IY, 4, YawJitter),
					Jitter(IX, IY, 5, TiltJitter));
				AddPiece(*PlateauSet, Realize::Hash01(Seed, IX, IY, 6), FVector(P.X, P.Y, Bottom - BuryDepth), Rotation, Size);
			}
		}
	}
	const int32 NumRiserPieces = Pieces.Num();

	// --- Rim along the boundary ------------------------------------------------------------------------------------
	if (bRim && RimSet && Outline.Num() >= 3)
	{
		const bool bCounterClockwise = Geometry::SignedArea(Outline) > 0.0;
		const int32 Num = Outline.Num();
		int32 SampleIndex = 0;
		for (int32 I = 0; I < Num && !Ctx.IsCancelled(); ++I)
		{
			const FVector2D A = Outline[I];
			const FVector2D B = Outline[(I + 1) % Num];
			const FVector2D Dir = (B - A).GetSafeNormal();
			if (Dir.IsNearlyZero())
			{
				continue;
			}
			// Outward = right of the edge for a counter-clockwise outline.
			const FVector2D Out = bCounterClockwise ? FVector2D(Dir.Y, -Dir.X) : FVector2D(-Dir.Y, Dir.X);
			const int32 Steps = FMath::Max(1, FMath::RoundToInt32(FVector2D::Distance(A, B) / RimSpacing));
			for (int32 S = 0; S < Steps; ++S, ++SampleIndex)
			{
				const FVector2D OnEdge = FMath::Lerp(A, B, (S + 0.5) / Steps);
				const bool bNearPortal = Layout.Portals.ContainsByPredicate([&](const FMapPortal& Portal)
				{
					return FVector2D::DistSquared(NodeUtil::Pos2D(Portal.Transform), OnEdge) < FMath::Square(PortalClearance);
				});
				if (bNearPortal || (Exclusion && Exclusion->Sample(OnEdge) >= 0.3f))
				{
					continue;
				}
				for (int32 Row = 0; Row < RimRows; ++Row)
				{
					const FVector2D P = OnEdge
						+ Out * (RimOffset + Row * RimRowSpacing + Jitter(SampleIndex, Row, 10, RimRowSpacing * 0.2))
						+ Dir * Jitter(SampleIndex, Row, 11, RimSpacing * 0.25);
					const double Scale = 0.85 + 0.35 * Realize::Hash01(Seed, SampleIndex, Row, 12);
					const double Ground = FMath::Min(Heights.Sample(P), Heights.Sample(OnEdge));
					const FVector Size(
						RimDepth * Scale,
						RimSpacing * 1.5 * Scale,
						(RimHeight * (1.0 + 0.35 * Row) + BuryDepth) * Scale);
					const FRotator Rotation(
						Jitter(SampleIndex, Row, 13, TiltJitter),
						FMath::RadiansToDegrees(FMath::Atan2(-Out.Y, -Out.X)) + Jitter(SampleIndex, Row, 14, YawJitter),
						Jitter(SampleIndex, Row, 15, TiltJitter));
					AddPiece(*RimSet, Realize::Hash01(Seed, SampleIndex, Row, 16), FVector(P.X, P.Y, Ground - BuryDepth), Rotation, Size);
				}
			}
		}
	}
	NumRimPieces = Pieces.Num() - NumRiserPieces;
	if (bCapped)
	{
		Ctx.Warning(FString::Printf(TEXT("Reached MaxPieces (%d); some cliff pieces were left out."), MaxPieces));
	}

	// One ISM per (variant, chunk). Stable sort keeps the generation order inside a group.
	Pieces.StableSort([](const FPiece& A, const FPiece& B) { return A.Variant != B.Variant ? A.Variant < B.Variant : A.Chunk < B.Chunk; });
	NextPiece = 0;
}

EMapForgeApplyResult UMapForgeRealizer_Cliffs::Apply(FMapForgeApplyContext& Ctx)
{
	TArray<FTransform> Transforms;
	while (Pieces.IsValidIndex(NextPiece))
	{
		const int32 First = NextPiece;
		const FPiece& Head = Pieces[First];
		int32 End = First;
		while (Pieces.IsValidIndex(End) && Pieces[End].Variant == Head.Variant && Pieces[End].Chunk == Head.Chunk)
		{
			++End;
		}
		NextPiece = End;

		const FVariant& Variant = Variants[Head.Variant];
		UStaticMesh* Mesh = Cast<UStaticMesh>(Variant.Mesh.ResolveObject());
		if (!Mesh)
		{
			continue;
		}
		// Scale each piece from the mesh bounds; its bottom centre goes to Base.
		const FBox Box = Mesh->GetBoundingBox();
		const FVector MeshSize = Box.GetSize().ComponentMax(FVector(1.0));
		const FVector BottomCenter(Box.GetCenter().X, Box.GetCenter().Y, Box.Min.Z);
		Transforms.Reset(End - First);
		for (int32 I = First; I < End; ++I)
		{
			const FPiece& Piece = Pieces[I];
			const FVector Scale = Piece.Size / MeshSize;
			const FQuat Rotation = Piece.Rotation.Quaternion();
			Transforms.Emplace(Rotation, Piece.Base - Rotation.RotateVector(BottomCenter * Scale), Scale);
		}

		UInstancedStaticMeshComponent* Component = CreateComponent<UInstancedStaticMeshComponent>(Ctx);
		Component->SetStaticMesh(Mesh);
		for (int32 Slot = 0; Slot < Variant.Materials.Num(); ++Slot)
		{
			if (UMaterialInterface* Material = Cast<UMaterialInterface>(Variant.Materials[Slot].ResolveObject()))
			{
				Component->SetMaterial(Slot, Material);
			}
		}
		Component->SetCollisionProfileName(bCollision ? UCollisionProfile::BlockAll_ProfileName : UCollisionProfile::NoCollision_ProfileName);
		Component->RegisterComponent();
		Component->AddInstances(Transforms, /*bShouldReturnIndices*/ false, /*bWorldSpace*/ false);

		if (Ctx.ShouldYield())
		{
			return Pieces.IsValidIndex(NextPiece) ? EMapForgeApplyResult::Continue : EMapForgeApplyResult::Done;
		}
	}
	return EMapForgeApplyResult::Done;
}

void UMapForgeRealizer_Cliffs::ResetPreparedData()
{
	Variants.Reset();
	Pieces.Reset();
	NumRimPieces = 0;
	NextPiece = 0;
}
