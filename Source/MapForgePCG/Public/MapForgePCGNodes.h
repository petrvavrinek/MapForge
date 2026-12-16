#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "PCGElement.h"
#include "PCGSettings.h"

#include "MapForgePCGNodes.generated.h"

/**
 * PCG nodes that read the MapForge layout of the map instance that owns the executing PCG component.
 * They only work on components created by the PCG Scatter realizer and clip their output to that component's chunk (or POI clearing).
 * Positions are world space; Z is the layout's ground height.
 * They are never cached: the same graph produces different output on every chunk and instance.
 */

/** Keeps a point only where a layout mask (or the clearing's footprint distance) lies in [Min, Max]. */
USTRUCT(BlueprintType)
struct MAPFORGEPCG_API FMapForgePCGMaskFilter
{
	GENERATED_BODY()

	/** A layout mask name, or FootprintDistance (POI clearings: 0 at the centre, 1 at the footprint edge). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|PCG")
	FName Channel;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|PCG")
	float Min = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|PCG")
	float Max = 1.f;
};

UCLASS(Abstract)
class MAPFORGEPCG_API UMapForgePCGSettingsBase : public UPCGSettings
{
	GENERATED_BODY()

public:
#if WITH_EDITOR
	virtual EPCGSettingsType GetType() const override { return EPCGSettingsType::Spatial; }
#endif

protected:
	virtual TArray<FPCGPinProperties> InputPinProperties() const override { return {}; }
};

/**
 * Get MapForge Mask: a jittered point grid over the component's area. Density = the mask's value (1 without a mask);
 * other masks are written as float attributes named after them.
 * Example: trees where ForestDensity > 0.5 and RoadDistance > 4 m = Mask ForestDensity + Density Filter 0.5..1 + filter RoadDistance (or an attribute filter).
 * The grid is aligned to the whole map, so neighbouring chunks continue it seamlessly.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural), meta = (DisplayName = "Get MapForge Mask"))
class MAPFORGEPCG_API UMapForgePCGGetMaskSettings : public UMapForgePCGSettingsBase
{
	GENERATED_BODY()

public:
	/** Mask that becomes the point density. None = density 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	FName MaskName = TEXT("ForestDensity");

	/** Grid spacing, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "25"))
	float PointSpacing = 400.f;

	/** Random offset of each point as a fraction of the spacing (0 = regular grid). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0", ClampMax = "1"))
	float Jitter = 0.8f;

	/** Points whose density is <= this are dropped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0", ClampMax = "1"))
	float MinDensity = 0.f;

	/** Further masks written as float attributes (attribute name = mask name; missing masks write 0). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TArray<FName> AttributeMasks;

	/** All must pass. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings")
	TArray<FMapForgePCGMaskFilter> Filters;

	/** Drop points outside the playable boundary (the rim beyond it stays bare) and inside cave rock (WallSDF > 0). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bOnlyPlayableArea = false;

	/** Point extents, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	FVector PointExtents = FVector(50.0);

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GetMapForgeMask"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return DefaultPointOutputPinProperties(); }
	virtual FPCGElementPtr CreateElement() const override;
};

/**
 * Get MapForge Exclusion: one point per excluded cell of the Exclusion mask (paths, POI footprints, portals) with the cell as its bounds.
 * Feed it into Difference (Differences pin) to keep scatter off roads, rivers and POIs.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural), meta = (DisplayName = "Get MapForge Exclusion"))
class MAPFORGEPCG_API UMapForgePCGGetExclusionSettings : public UMapForgePCGSettingsBase
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	FName MaskName = TEXT("Exclusion");

	/** Cells at or above this value are excluded. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0", ClampMax = "1"))
	float Threshold = 0.5f;

	/** Cell size of the output, cm (0 = the mask's own cell size). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float CellSize = 0.f;

	/** Height of the exclusion boxes, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "1"))
	float BoxHeight = 2000.f;

	/**
	 * How far past the chunk border the exclusion reaches, cm.
	 * A mask point belongs to the chunk of its grid cell but may be jittered across the border, by up to half its spacing: use at least half the widest
	 * spacing plus the point extents.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float Margin = 1000.f;

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GetMapForgeExclusion"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override { return DefaultPointOutputPinProperties(); }
	virtual FPCGElementPtr CreateElement() const override;
};

/**
 * Get MapForge Paths: the layout's paths as linear splines, cut to the component's area (one spline per piece).
 * Each spline is tagged with its path type (e.g. MapForge.Path.Road); control point scale Y = width / 100, so spline samplers and Difference see the path's
 * real width.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural), meta = (DisplayName = "Get MapForge Paths"))
class MAPFORGEPCG_API UMapForgePCGGetPathsSettings : public UMapForgePCGSettingsBase
{
	GENERATED_BODY()

public:
	/** Path types to output (children match). Empty = all. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (Categories = "MapForge.Path"))
	FGameplayTagContainer PathTypes;

	/** Grows the clip area, cm (so splines reach a little into the neighbouring chunks). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable, ClampMin = "0"))
	float ClipMargin = 0.f;

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GetMapForgePaths"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/**
 * Get MapForge Regions: the component's regions as closed linear splines (polygon outlines) cut to its area, tagged with the region's tags.
 * Use a Spline Sampler (Interior) to scatter inside them.
 */
UCLASS(BlueprintType, ClassGroup = (Procedural), meta = (DisplayName = "Get MapForge Regions"))
class MAPFORGEPCG_API UMapForgePCGGetRegionsSettings : public UMapForgePCGSettingsBase
{
	GENERATED_BODY()

public:
	/** Regions with any of these tags. Empty = all. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (Categories = "MapForge.Region"))
	FGameplayTagContainer RegionTags;

	/** Only the regions this component dresses (the theme gave them this graph). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Settings", meta = (PCG_Overridable))
	bool bOnlyComponentRegions = true;

#if WITH_EDITOR
	virtual FName GetDefaultNodeName() const override { return TEXT("GetMapForgeRegions"); }
	virtual FText GetDefaultNodeTitle() const override;
	virtual FText GetNodeTooltipText() const override;
#endif

protected:
	virtual TArray<FPCGPinProperties> OutputPinProperties() const override;
	virtual FPCGElementPtr CreateElement() const override;
};

/** Shared element behaviour: never cached, layout read through the component's MapForge source. */
class FMapForgePCGElementBase : public IPCGElement
{
public:
	virtual bool IsCacheable(const UPCGSettings* InSettings) const override { return false; }
};

class FMapForgePCGGetMaskElement : public FMapForgePCGElementBase
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

class FMapForgePCGGetExclusionElement : public FMapForgePCGElementBase
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

class FMapForgePCGGetPathsElement : public FMapForgePCGElementBase
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};

class FMapForgePCGGetRegionsElement : public FMapForgePCGElementBase
{
protected:
	virtual bool ExecuteInternal(FPCGContext* Context) const override;
};
