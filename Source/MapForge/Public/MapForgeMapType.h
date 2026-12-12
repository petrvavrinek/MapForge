#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Graph/MapForgeDiagnostics.h"

#include "MapForgeMapType.generated.h"

class UMapForgeAnchorHandlerSet;
class UMapForgeGraph;
class UMapForgeRealizer;
class UMapForgeTheme;
struct FMapForgePortalSlotInfo;

/** One kind of map: a generation graph, parameter overrides, a realizer stack and a theme. */
UCLASS(BlueprintType)
class MAPFORGE_API UMapForgeMapType : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|MapType")
	TObjectPtr<UMapForgeGraph> Graph;

	/** Overrides graph parameters by name. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|MapType")
	TArray<FMapForgeParameter> ParameterOverrides;

	/** Validation retries before generation gives up. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|MapType", meta = (ClampMin = "1", ClampMax = "64"))
	int32 MaxAttempts = 8;

	/** Assets by tag (materials, meshes...) the realizers use. Optional: realizers fall back to plugin defaults. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|MapType")
	TObjectPtr<UMapForgeTheme> Theme;

	/**
	 * Realization steps, applied in this order (a realizer's declared dependencies can move it later).
	 * Each run duplicates them into its AMapForgeInstance.
	 */
	UPROPERTY(EditAnywhere, Instanced, BlueprintReadOnly, Category = "MapForge|MapType")
	TArray<TObjectPtr<UMapForgeRealizer>> Realizers;

	/**
	 * Anchor tag -> handler table used by the Anchors realizer for this Map Type.
	 * Takes precedence over handlers registered in code on UMapForgeSubsystem.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|MapType")
	TObjectPtr<UMapForgeAnchorHandlerSet> AnchorHandlers;

	/**
	 * Replaces Realizers with the default outdoor stack: Terrain, Water, Path Surface, Cliffs, Prefabs, Portals, Anchors, plus PCG Scatter when the MapForgePCG
	 * module is loaded (realizers declaring a GetDefaultStackOrder).
	 */
	UFUNCTION(BlueprintCallable, CallInEditor, Category = "MapForge|MapType")
	void ResetToDefaultRealizers();

	// Later: fallback graph used when every attempt fails; not implemented yet.

	/** Portal slots its graph declares (see UMapForgeNode::GetPortalSlots). */
	void GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots) const;

	/**
	 * Graph defaults, then this Map Type's overrides, then Extra (e.g. a world node's overrides): the values a generation would see, later entries winning.
	 */
	TArray<FMapForgeParameter> GetEffectiveParameters(TConstArrayView<FMapForgeParameter> Extra = {}) const;

	/**
	 * Portal keys a layout of this Map Type has with these extra parameter overrides ("Entry", "MainExit", "Side0"...), sorted.
	 * Counts come from the slots' count parameters.
	 */
	void GetPortalKeys(TConstArrayView<FMapForgeParameter> Extra, TArray<FName>& OutKeys) const;

	/**
	 * Assets a realization of this Map Type may load, for pre-warming: every soft reference reachable from the Map Type through its graph nodes, realizers,
	 * theme, anchor handlers and data assets they hold (room kits, enemy tables...), plus what realizers add (UMapForgeRealizer::GatherPrewarmAssets).
	 * Soft-referenced data assets are not loaded here, so their own references are missing until they are (call again after loading).
	 * Sorted.
	 * Game thread.
	 */
	void GatherPrewarmAssets(TArray<FSoftObjectPath>& OutPaths) const;

	/** Id written into FMapLayoutHeader::MapTypeId. */
	FName GetMapTypeId() const { return FName(*GetPathName()); }
};
