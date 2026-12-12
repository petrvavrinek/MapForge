#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Layout/MapForgeLayout.h"
#include "Util/MapForgeRaster.h"

class UMapForgeTheme;
class UMaterialInterface;

/** Helpers shared by the realizers. Pure functions unless noted; safe on worker threads. */
namespace UE::MapForge::Realize
{
	/** The heightfield as one row-major array, for fast random access while building meshes. */
	struct FHeightGrid
	{
		explicit FHeightGrid(const FMapHeightField& HeightField);

		bool IsValid() const { return Grid.IsValid() && Heights.Num() == Grid.Num(); }

		float At(int32 X, int32 Y) const
		{
			return Heights[Grid.Index(FMath::Clamp(X, 0, Grid.SizeX - 1), FMath::Clamp(Y, 0, Grid.SizeY - 1))];
		}

		/** Bilinear, clamped to the grid. */
		double Sample(const FVector2D& P) const;

		/** dH/dX, dH/dY (central differences, unitless rise/run). */
		FVector2D GradientAt(int32 X, int32 Y) const;

		/** Gradient at an arbitrary position (central differences of Sample over one cell). */
		FVector2D Gradient(const FVector2D& P) const;

		FVector3f NormalAt(int32 X, int32 Y) const
		{
			const FVector2D G = GradientAt(X, Y);
			return FVector3f(float(-G.X), float(-G.Y), 1.f).GetSafeNormal();
		}

		FMapForgeGrid Grid;
		TArray<float> Heights;
		/** Empty when the heightfield has no holes. */
		TArray<uint8> Holes;
	};

	/** Deterministic 32-bit seed for a realizer: the layout seed mixed with a salt name. */
	uint32 MakeSeed(const FMapLayout& Layout, const TCHAR* Salt);

	/** Cheap deterministic hash -> [0, 1). */
	FORCEINLINE float Hash01(uint32 Seed, int32 A, int32 B, uint32 Channel = 0)
	{
		uint32 H = Seed ^ (uint32(A) * 0x8da6b343u) ^ (uint32(B) * 0xd8163841u) ^ (Channel * 0xcb1ab31fu);
		H ^= H >> 16;
		H *= 0x7feb352du;
		H ^= H >> 15;
		H *= 0x846ca68bu;
		H ^= H >> 16;
		return float(H >> 8) * (1.f / 16777216.f);
	}

	/**
	 * The theme's material for Tag, else Fallback.
	 * Only reads soft pointers, so it is safe in Prepare.
	 * Returns a null path if neither is set.
	 */
	FSoftObjectPath FindMaterialPath(const UMapForgeTheme* Theme, const FGameplayTag& Tag, const TSoftObjectPtr<UMaterialInterface>& Fallback);

	/** Closed outline of the playable area (the boundary, or the bounds rectangle). */
	TArray<FVector2D> GetPlayableOutline(const FMapLayout& Layout);

	/** Resamples a polyline at roughly Step spacing (keeps the end points). Widths are interpolated alongside. */
	void ResamplePath(const FMapPath& Path, double Step, TArray<FVector2D>& OutPoints, TArray<float>& OutWidths);

	/** Per-point unit normals (left of the direction of travel) of an open polyline. */
	TArray<FVector2D> PolylineNormals(TConstArrayView<FVector2D> Points);
}
