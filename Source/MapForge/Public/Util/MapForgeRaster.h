#pragma once

#include "CoreMinimal.h"

struct FMapHeightField;
struct FMapMask;

/**
 * Vertex-aligned raster grid (same convention as FMapHeightField and FMapMask): sample (X, Y) sits at Origin + (X, Y) * CellSize.
 */
struct MAPFORGE_API FMapForgeGrid
{
	FVector2D Origin = FVector2D::ZeroVector;
	double CellSize = 100.0;
	int32 SizeX = 0;
	int32 SizeY = 0;

	/** Covers Bounds with samples on both edges. */
	static FMapForgeGrid FromBounds(const FBox2D& Bounds, double CellSize);
	static FMapForgeGrid FromHeightField(const FMapHeightField& HeightField);
	static FMapForgeGrid FromMask(const FMapMask& Mask);

	bool IsValid() const { return SizeX > 0 && SizeY > 0 && CellSize > 0.0; }
	int32 Num() const { return SizeX * SizeY; }
	int32 Index(int32 X, int32 Y) const { return Y * SizeX + X; }
	bool Contains(int32 X, int32 Y) const { return X >= 0 && Y >= 0 && X < SizeX && Y < SizeY; }
	FVector2D Position(int32 X, int32 Y) const { return Origin + FVector2D(X, Y) * CellSize; }
	FVector2D Position(int32 Index) const { return Position(Index % SizeX, Index / SizeX); }

	/** Nearest sample, clamped to the grid. */
	FIntPoint NearestCell(const FVector2D& P) const
	{
		return FIntPoint(
			FMath::Clamp(FMath::RoundToInt32((P.X - Origin.X) / CellSize), 0, SizeX - 1),
			FMath::Clamp(FMath::RoundToInt32((P.Y - Origin.Y) / CellSize), 0, SizeY - 1));
	}

	/** Inclusive sample range covering a box (clamped). Returns false if it is empty. */
	bool CellRange(const FBox2D& Box, FIntPoint& OutMin, FIntPoint& OutMax) const;
};

/** Raster helpers shared by the mask, height and validation nodes. All functions are deterministic and thread-safe. */
namespace UE::MapForge::Raster
{
	/** Sets Values[i] = Value for every sample inside the polygon (scanline, even-odd). Values must have Grid.Num() entries. */
	MAPFORGE_API void FillPolygon(const FMapForgeGrid& Grid, TConstArrayView<FVector2D> Polygon, TArray<uint8>& Values, uint8 Value = 1);

	/** Sets every sample within Radius of Center. */
	MAPFORGE_API void FillCircle(const FMapForgeGrid& Grid, const FVector2D& Center, double Radius, TArray<uint8>& Values, uint8 Value = 1);

	/**
	 * Sets every sample within the polyline's half-width. HalfWidths is per point (interpolated along segments);
	 * pass a single value for a constant width.
	 */
	MAPFORGE_API void FillPolyline(const FMapForgeGrid& Grid, TConstArrayView<FVector2D> Points, TConstArrayView<float> HalfWidths, bool bClosed, TArray<uint8>& Values, uint8 Value = 1);

	/**
	 * Exact Euclidean distance (cm) from every sample to the nearest sample with a non-zero seed (Felzenszwalb-Huttenlocher).
	 * Samples are UE_BIG_NUMBER away if there are no seeds.
	 */
	MAPFORGE_API TArray<float> DistanceTransform(const FMapForgeGrid& Grid, TConstArrayView<uint8> Seeds);

	/** Builds a mask from a grid and values. */
	MAPFORGE_API FMapMask MakeMask(FName Name, const FMapForgeGrid& Grid, TArray<float>&& Values);

	/** Smoothstep 0 -> 1 between Edge0 and Edge1. */
	FORCEINLINE double SmoothStep(double Edge0, double Edge1, double X)
	{
		if (Edge1 <= Edge0)
		{
			return X < Edge0 ? 0.0 : 1.0;
		}
		const double T = FMath::Clamp((X - Edge0) / (Edge1 - Edge0), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	}
}
