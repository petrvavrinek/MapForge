#pragma once

#include "CoreMinimal.h"
#include "Layout/MapForgeLayout.h"

class AMapForgeInstance;
class UPCGComponent;

/**
 * What one PCG component of a map instance covers: a heightfield chunk (optionally only some of its regions, when the theme gives those regions their own
 * graph) or one POI clearing.
 * The MapForge PCG nodes read the layout through it and clip their output to it.
 * Immutable once registered; safe to read on any thread.
 */
struct MAPFORGEPCG_API FMapForgePCGSource
{
	/** The layout of the instance that owns the component. */
	TSharedPtr<const FMapLayout> Layout;

	/** Instance (slot origin) transform: layout-local -> world. */
	FTransform InstanceTransform;

	TWeakObjectPtr<AMapForgeInstance> Instance;

	/** Clip rectangle, layout-local: [Min, Max). */
	FBox2D Bounds = FBox2D(ForceInit);

	/** Heightfield chunk index, or INDEX_NONE for a POI clearing. */
	int32 ChunkIndex = INDEX_NONE;

	/** Indices into Layout->Regions this component dresses (sorted). Empty = every region in Bounds. */
	TArray<int32> RegionFilter;

	/** With a RegionFilter: points test region membership at a random offset up to this distance (soft borders), cm. */
	double RegionBlend = 0.0;

	/** Index into Layout->POIs of the clearing this component dresses, or INDEX_NONE. */
	int32 POIIndex = INDEX_NONE;

	/** The component's PCG seed (instance seed + chunk / POI id). */
	int32 Seed = 0;

	/** True if a layout-local position belongs to this component (bounds, region filter, POI footprint). */
	bool Contains(const FVector2D& P) const { return InBounds(P) && InRegionFilter(P) && InFootprint(P); }

	/** True without a region filter, else if P lies in one of the filter's regions. */
	bool InRegionFilter(const FVector2D& P) const;

	/** True for chunk components, else if P lies inside the POI's footprint. */
	bool InFootprint(const FVector2D& P) const;

	/** True if P lies inside Bounds ([Min, Max) so neighbouring chunks never share a point). */
	bool InBounds(const FVector2D& P) const
	{
		return P.X >= Bounds.Min.X && P.Y >= Bounds.Min.Y && P.X < Bounds.Max.X && P.Y < Bounds.Max.Y;
	}

	/** On a POI clearing: distance from the POI centre relative to its footprint radius (0 centre, 1 edge). Else 0. */
	float FootprintDistance(const FVector2D& P) const;

	/** Layout-local position on the ground -> world. */
	FVector ToWorld(const FVector2D& P) const;

	const FMapPOI* GetPOI() const { return Layout && Layout->POIs.IsValidIndex(POIIndex) ? &Layout->POIs[POIIndex] : nullptr; }
};

namespace UE::MapForge::PCG
{
	/** Called by the PCG Scatter realizer on the game thread when it creates / destroys a component. */
	MAPFORGEPCG_API void RegisterSource(const UPCGComponent* Component, TSharedRef<const FMapForgePCGSource> Source);
	MAPFORGEPCG_API void UnregisterSource(const UPCGComponent* Component);

	/** The source of a PCG execution source object (a UPCGComponent), or null if MapForge did not create it. Any thread. */
	MAPFORGEPCG_API TSharedPtr<const FMapForgePCGSource> FindSource(const UObject* ExecutionSource);
}
