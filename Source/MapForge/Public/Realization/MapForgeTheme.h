#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Layout/MapForgeLayout.h"

#include "MapForgeTheme.generated.h"

class UMaterialInterface;
class UStaticMesh;

/** A material the theme provides for a tag. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeThemeMaterial
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (Categories = "MapForge.Theme"))
	FGameplayTag Tag;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme")
	TSoftObjectPtr<UMaterialInterface> Material;
};

/** One mesh variant of a mesh set. Realizers scale it to the size they need from its bounds. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeThemeMesh
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme")
	TSoftObjectPtr<UStaticMesh> Mesh;

	/** Replaces the mesh's materials by slot index (empty entries keep the mesh's own). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme")
	TArray<TSoftObjectPtr<UMaterialInterface>> OverrideMaterials;

	/** Relative pick probability inside its set. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (ClampMin = "0"))
	float Weight = 1.f;
};

/** Mesh variants the theme provides for a tag (cliff pieces, path edge pieces...). */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeThemeMeshSet
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (Categories = "MapForge.Theme"))
	FGameplayTag Tag;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme")
	TArray<FMapForgeThemeMesh> Meshes;

	/** Picks a variant by weight from a uniform random value in [0, 1). INDEX_NONE if the set has no usable mesh. */
	int32 PickVariant(float Random01) const;
};

/** One prefab variant of a POI prefab set. Set PrefabActor or PrefabLevel (PrefabActor wins if both are set). */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeThemePrefab
{
	GENERATED_BODY()

	/** Blueprint prefab actor or Packed Level Actor Blueprint. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme")
	TSoftClassPtr<AActor> PrefabActor;

	/** Level streamed in as a Level Instance (large POIs; static/cosmetic content only). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme")
	TSoftObjectPtr<UWorld> PrefabLevel;

	/** Optional PCG graph dressing the POI clearing (MapForgePCG). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (AllowedClasses = "/Script/PCG.PCGGraphInterface"))
	TSoftObjectPtr<UObject> PCGGraph;

	/** Relative pick probability inside its set. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (ClampMin = "0"))
	float Weight = 1.f;

	bool HasContent() const { return !PrefabActor.IsNull() || !PrefabLevel.IsNull() || !PCGGraph.IsNull(); }
};

/** POI prefab variants for a tag (a POI's content ThemeKey, usually its type such as MapForge.POI.Camp). */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeThemePrefabSet
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme")
	FGameplayTag Tag;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme")
	TArray<FMapForgeThemePrefab> Variants;

	/** Picks a variant by weight from a uniform random value in [0, 1). INDEX_NONE if no variant has content. */
	int32 PickVariant(float Random01) const;
};

/**
 * The PCG scatter graph for a region tag (MapForge.Region.DenseForest...).
 * Use MapForge.Theme.Scatter for the default graph of regions that match no other entry.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeThemeScatterGraph
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme")
	FGameplayTag Tag;

	/** None = no scatter in these regions. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (AllowedClasses = "/Script/PCG.PCGGraphInterface"))
	TSoftObjectPtr<UObject> Graph;
};

/** Colour of the ground on the minimap for a region tag. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeThemeMinimapColor
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Theme", meta = (Categories = "MapForge.Region"))
	FGameplayTag Tag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Theme", meta = (HideAlphaChannel))
	FLinearColor Color = FLinearColor::Gray;
};

/**
 * Assets by gameplay tag: lets one generation graph be reskinned.
 * Realizers ask for a tag such as MapForge.Theme.Cliff.Rim; the most specific entry whose tag matches wins, so a theme can provide just MapForge.Theme.Cliff
 * and have it used for the rim as well.
 * Lookups only read the arrays and never load anything, so they are safe in a realizer's Prepare.
 */
UCLASS(BlueprintType)
class MAPFORGE_API UMapForgeTheme : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (TitleProperty = "Tag"))
	TArray<FMapForgeThemeMaterial> Materials;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (TitleProperty = "Tag"))
	TArray<FMapForgeThemeMeshSet> MeshSets;

	/**
	 * Region tags shown by the terrain material's region layers 1-4 (in this order).
	 * Vertices in a region with one of these tags get that layer's weight (UV1.x, UV1.y, UV2.x, UV2.y).
	 * Other regions show the base layer.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (Categories = "MapForge.Region"))
	TArray<FGameplayTag> TerrainRegionLayers;

	/** POI prefabs by content tag (see ResolvePOIContent). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (TitleProperty = "Tag"))
	TArray<FMapForgeThemePrefabSet> Prefabs;

	/** PCG scatter graphs by region tag (MapForgePCG). MapForge.Theme.Scatter = default for other regions. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Theme", meta = (TitleProperty = "Tag"))
	TArray<FMapForgeThemeScatterGraph> ScatterGraphs;

	/**
	 * Ground colours of UMapForgeMinimapSubsystem's ground texture, by region tag. The first entry whose tag a region has wins.
	 * Ground without an entry is left to the material that draws the minimap, for example the floor of a cave.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Theme", meta = (TitleProperty = "Tag"))
	TArray<FMapForgeThemeMinimapColor> MinimapGroundColors;

	/** Most specific material entry matching Tag (exact tag, else the closest parent), or null. */
	const FMapForgeThemeMaterial* FindMaterial(const FGameplayTag& Tag) const;

	/** Most specific mesh set matching Tag that has at least one mesh, or null. */
	const FMapForgeThemeMeshSet* FindMeshSet(const FGameplayTag& Tag) const;

	/** Most specific prefab set matching Tag that has at least one variant with content, or null. */
	const FMapForgeThemePrefabSet* FindPrefabSet(const FGameplayTag& Tag) const;

	/**
	 * Scatter graph of a region: the most specific entry matching any of its tags, else the MapForge.Theme.Scatter default, else null.
	 * An entry with an empty graph means "no scatter" and is returned as well.
	 */
	const FMapForgeThemeScatterGraph* FindScatterGraph(const FGameplayTagContainer& RegionTags) const;

	/**
	 * What fills a POI.
	 * Content set on the POI itself wins (actor / level, and its PCG graph); otherwise the variant of the theme's prefab set for the POI's ThemeKey (or its
	 * Type) is picked deterministically from the POI id.
	 * Theme may be null.
	 * Only reads soft pointers: safe in Prepare.
	 * Returns false if the POI has no content at all.
	 */
	static bool ResolvePOIContent(const UMapForgeTheme* Theme, const FMapPOI& POI, FMapPOIContent& OutContent);

	static constexpr int32 MaxTerrainRegionLayers = 4;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif
};
