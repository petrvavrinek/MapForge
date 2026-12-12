#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeDiagnostics.h"

struct FMapForgeId;
struct FMapForgePinData;

namespace UE::MapForge::Inspect
{
	/** Debug-shape category of node output shapes captured for editor inspection. */
	inline const FName ShapeCategory = TEXT("Inspect");

	/** Short size description of pin data, e.g. "312 points" or "mask 'Cliff' 129x129". Pure and thread-safe. */
	FString Describe(const FMapForgePinData& Data);

	/** Converts pin data to debug shapes (category Inspect). Pure and thread-safe; rasters are subsampled. */
	void MakeShapes(const FMapForgePinData& Data, const FGuid& SourceNode, TArray<FMapForgeDebugShape>& OutShapes);

	/** Calls Visit for the id of every layout element in the data (regions, paths, POIs, portals, anchors, rooms). */
	void ForEachElementId(const FMapForgePinData& Data, TFunctionRef<void(const FMapForgeId&)> Visit);
}
