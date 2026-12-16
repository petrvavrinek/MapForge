#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Graph/MapForgeDiagnostics.h"
#include "Graph/MapForgeVariables.h"

#include "MapForgeMapType.generated.h"

class UMapForgeAnchorHandlerSet;
class UMapForgeGraph;
class UMapForgeRealizer;
class UMapForgeTheme;
struct FMapForgeCompiledGraph;
struct FMapForgePortalSlotInfo;

/** One kind of map: a generation graph, values for its variables, a realizer stack and a theme. */
UCLASS(BlueprintType)
class MAPFORGE_API UMapForgeMapType : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|MapType")
	TObjectPtr<UMapForgeGraph> Graph;

	/** Values for the graph's exposed variables. Variables without one use the graph's default. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|MapType")
	FMapForgeVariableOverrides VariableOverrides;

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

	/** This Map Type's overrides with Extra (e.g. a world node's overrides) on top. */
	FMapForgeVariableOverrides CombineOverrides(const FMapForgeVariableOverrides& Extra) const;

	/**
	 * Compiles the graph with this Map Type's values and Extra on top.
	 * Game thread.
	 * Null if there is no graph or it has errors.
	 */
	TSharedPtr<const FMapForgeCompiledGraph> Compile(TArray<FMapForgeDiagnostic>& OutDiagnostics, const FMapForgeVariableOverrides& Extra = FMapForgeVariableOverrides()) const;

	/** Portal slots its graph declares (see UMapForgeNode::GetPortalSlots), with the counts these extra overrides give. */
	void GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots, const FMapForgeVariableOverrides& Extra = FMapForgeVariableOverrides()) const;

	/** Portal keys a layout of this Map Type has with these extra overrides ("Entry", "MainExit", "Side0"...), sorted. */
	void GetPortalKeys(const FMapForgeVariableOverrides& Extra, TArray<FName>& OutKeys) const;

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
