#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Regions.generated.h"

UENUM(BlueprintType)
enum class EMapForgeRegionTagMode : uint8
{
	/** Regions whose centroid noise value (0..1) is at least NoiseThreshold. */
	Noise,
	/** Regions whose centroid lies in [MinDistance, MaxDistance] from the entry portal. */
	DistanceFromEntry,
	/** A random number of regions in [CountMin, CountMax]. */
	Count
};

/** One rule of Assign Region Tags. Rules run in order. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRegionTagRule
{
	GENERATED_BODY()

	FMapForgeRegionTagRule();

	/** Tag added to the selected regions. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule")
	FGameplayTag Tag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule")
	EMapForgeRegionTagMode Mode = EMapForgeRegionTagMode::Count;

	/** Candidates must have one of these tags (empty = any). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule")
	FGameplayTagContainer RequiredTags;

	/** Candidates must have none of these tags. Defaults to the rim. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule")
	FGameplayTagContainer ExcludedTags;

	/** Skip regions that an earlier rule of this node already tagged. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule")
	bool bExclusive = true;

	/** Never the region containing the entry portal, nor its neighbours. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule")
	bool bNeverAdjacentToEntry = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule|Noise", meta = (ClampMin = "100"))
	float NoiseWavelength = 25000.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule|Noise", meta = (ClampMin = "0", ClampMax = "1"))
	float NoiseThreshold = 0.6f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule|Distance", meta = (ClampMin = "0"))
	float MinDistance = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule|Distance", meta = (ClampMin = "0"))
	float MaxDistance = 5000.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule|Count", meta = (ClampMin = "0"))
	int32 CountMin = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule|Count", meta = (ClampMin = "0"))
	int32 CountMax = 2;

	/** Count mode: picked regions are never neighbours of each other. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rule|Count")
	bool bSpreadOut = true;
};

/** Adds tags to regions by noise, distance from the entry portal or count rules ("1-2 swamp cells, never adjacent to entry"). */
UCLASS(meta = (DisplayName = "Assign Region Tags", MapForgeCategory = "Regions"))
class MAPFORGE_API UMapForgeNode_AssignRegionTags : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions")
	TArray<FMapForgeRegionTagRule> Rules;

	/** Portal key of the entry (needs the Portals input). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions")
	FName EntryKey = TEXT("Entry");

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Merges edge-adjacent regions that carry identical tags into one polygon. */
UCLASS(meta = (DisplayName = "Merge Regions", MapForgeCategory = "Regions"))
class MAPFORGE_API UMapForgeNode_MergeRegions : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Only regions with one of these tags are merged (empty = all). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions")
	FGameplayTagContainer TagsToMerge;

	/** Vertex matching tolerance, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions", meta = (ClampMin = "0.01"))
	float Tolerance = 1.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/**
 * Bends the borders between regions with noise so they look organic instead of straight Voronoi edges.
 * Shared borders bend identically on both sides (regions stay a seamless partition); the outer edge of the map stays straight and every corner where borders
 * meet stays in place.
 * Place it after Merge Regions.
 */
UCLASS(meta = (DisplayName = "Warp Region Borders", MapForgeCategory = "Regions"))
class MAPFORGE_API UMapForgeNode_WarpRegionBorders : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Largest sideways offset of a border, cm (also capped by MaxFractionOfEdge). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions", meta = (ClampMin = "0"))
	float Amplitude = 1500.f;

	/** Size of the largest bends, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions", meta = (ClampMin = "100"))
	float Wavelength = 5000.f;

	/** Noise detail: 1 = smooth curves, more = rougher, coastline-like borders. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions", meta = (ClampMin = "1", ClampMax = "6"))
	int32 Octaves = 3;

	/** Spacing of the new border vertices, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions", meta = (ClampMin = "25"))
	float SegmentLength = 250.f;

	/** The offset of an edge never exceeds this fraction of its length, so short edges cannot fold over. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions", meta = (ClampMin = "0", ClampMax = "0.4"))
	float MaxFractionOfEdge = 0.25f;

	/** Vertex matching tolerance, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Regions", meta = (ClampMin = "0.01"))
	float Tolerance = 1.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
