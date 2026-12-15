#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Layout/MapForgeLayout.h"

/** Helpers shared by the layout nodes. Pure functions, safe on any thread. */
namespace UE::MapForge::NodeUtil
{
	FORCEINLINE FVector2D Pos2D(const FTransform& Transform)
	{
		const FVector L = Transform.GetLocation();
		return FVector2D(L.X, L.Y);
	}

	FORCEINLINE FVector2D Forward2D(const FTransform& Transform)
	{
		const FVector F = Transform.GetRotation().GetForwardVector();
		return FVector2D(F.X, F.Y).GetSafeNormal();
	}

	/** Transform on the map plane (Z = 0) facing Direction. */
	MAPFORGE_API FTransform MakePlanarTransform(const FVector2D& Position, const FVector2D& Direction);

	MAPFORGE_API const FMapPortal* FindPortal(TConstArrayView<FMapPortal> Portals, FName Key);

	/**
	 * True if Tags passes the filter: it has any of AnyOf (or AnyOf is empty) and none of NoneOf.
	 * Matching is hierarchical (a parent tag in the filter matches its children).
	 */
	MAPFORGE_API bool PassesTagFilter(const FGameplayTagContainer& Tags, const FGameplayTagContainer& AnyOf, const FGameplayTagContainer& NoneOf);

	/** Same for a single tag (path types, POI types...). Empty AnyOf matches everything. */
	MAPFORGE_API bool PassesTagFilter(const FGameplayTag& Tag, const FGameplayTagContainer& AnyOf, const FGameplayTagContainer& NoneOf);

	/** Point -> region queries with bounding-box rejection. Keeps a reference to the regions. */
	class MAPFORGE_API FRegionLookup
	{
	public:
		explicit FRegionLookup(TConstArrayView<FMapRegion> InRegions);

		/** Index of the region containing P, or INDEX_NONE. The lowest index wins on shared edges. */
		int32 Find(const FVector2D& P) const;

		const FMapRegion* FindRegion(const FVector2D& P) const
		{
			const int32 Index = Find(P);
			return Index != INDEX_NONE ? &Regions[Index] : nullptr;
		}

		TConstArrayView<FMapRegion> GetRegions() const { return Regions; }

	private:
		TConstArrayView<FMapRegion> Regions;
		TArray<FBox2D> Boxes;
	};

	/** Polylines and half widths of paths, for distance and raster queries. */
	struct FPathShape
	{
		const FMapPath* Path = nullptr;
		TArray<FVector2D> Points;
		TArray<float> HalfWidths;
		FBox2D Box = FBox2D(ForceInit);
	};

	MAPFORGE_API FPathShape MakePathShape(const FMapPath& Path);

	/** Distance from P to the nearest path edge (centreline distance minus half width), and that path. */
	MAPFORGE_API double DistanceToPathEdges(TConstArrayView<FPathShape> Shapes, const FVector2D& P, const FMapPath** OutPath = nullptr);

	/**
	 * Water level of a lake: its lowest shore point, sampled every Step cm along the outline.
	 * Shore within RiverMargin cm of a river's edge is left out: that is the river's bed, not the lake's shore.
	 */
	MAPFORGE_API double LowestShoreHeight(TConstArrayView<FVector2D> Outline, TConstArrayView<FPathShape> Rivers, double Step, double RiverMargin, TFunctionRef<double(const FVector2D&)> Height);

	/** Uniform random point in a polygon (rejection sampling over its bounds). Falls back to the centroid. */
	MAPFORGE_API FVector2D RandomPointInPolygon(TConstArrayView<FVector2D> Polygon, FRandomStream& Random, int32 MaxTries = 32);

	/** Footprint radius of a POI (circle radius, or the polygon's max vertex distance). */
	MAPFORGE_API double FootprintRadius(const FMapFootprint& Footprint);

	/** Distance from P to the POI's footprint (0 inside). */
	MAPFORGE_API double DistanceToFootprint(const FMapPOI& POI, const FVector2D& P);

	/** Distance from P to the edge of the POI's footprint, negative inside. */
	MAPFORGE_API double SignedDistanceToFootprint(const FMapPOI& POI, const FVector2D& P);
}
