#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Masks.generated.h"

/** Distance (cm, or normalized) to the nearest connected path, POI footprint, portal or tagged region. */
UCLASS(meta = (DisplayName = "Distance To", MapForgeCategory = "Masks"))
class MAPFORGE_API UMapForgeNode_DistanceTo : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	FName MaskName = TEXT("RoadDistance");

	/** Mask resolution, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "25"))
	float CellSize = 200.f;

	/** Only these path types (empty = all). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	FGameplayTagContainer PathTypes;

	/** Measure from the path edge (half width) instead of the centreline. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	bool bFromPathEdge = true;

	/** Regions with one of these tags are sources (empty = regions are ignored). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	FGameplayTagContainer RegionTags;

	/** Portal source radius, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "0"))
	float PortalRadius = 900.f;

	/** Values are min(distance / MaxDistance, 1) when bNormalize, otherwise centimetres. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	bool bNormalize = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "1"))
	float MaxDistance = 5000.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Slope of the heightfield as a 0..1 mask (degrees / RangeDegrees). */
UCLASS(meta = (DisplayName = "Slope", MapForgeCategory = "Masks"))
class MAPFORGE_API UMapForgeNode_SlopeMask : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	FName MaskName = TEXT("Slope");

	/** Slope (degrees) that maps to 1. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "1", ClampMax = "90"))
	float RangeDegrees = 45.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** fBm noise in 0..1 over the domain. */
UCLASS(meta = (DisplayName = "Noise Mask", MapForgeCategory = "Masks"))
class MAPFORGE_API UMapForgeNode_NoiseMask : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	FName MaskName = TEXT("Noise");

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "25"))
	float CellSize = 200.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "100"))
	float Wavelength = 15000.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "1", ClampMax = "8"))
	int32 Octaves = 4;

	/** Multiplies the deviation from 0.5. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "0"))
	float Contrast = 1.5f;

	/** Added after the contrast. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	float Bias = 0.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

UENUM(BlueprintType)
enum class EMapForgeMaskOp : uint8
{
	Add,
	Subtract,
	Multiply,
	Min,
	Max,
	/** A only: [InMin, InMax] -> [OutMin, OutMax]. */
	Remap,
	/** A only: 1 - A. */
	Invert
};

/** Combines two masks (B is resampled onto A's grid) or remaps one. */
UCLASS(meta = (DisplayName = "Combine Masks", MapForgeCategory = "Masks"))
class MAPFORGE_API UMapForgeNode_CombineMasks : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	EMapForgeMaskOp Operation = EMapForgeMaskOp::Multiply;

	/** Use 1 - B. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	bool bInvertB = false;

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	float InMin = 0.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	float InMax = 1.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	float OutMin = 0.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	float OutMax = 1.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	bool bClamp01 = true;

	/** Name of the result (None = A's name). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	FName OutputName;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/**
 * 1 on paths, POI footprints, portals and anchor clearings (plus Margin), fading to 0 over Falloff.
 * Feeds scatter density.
 * Anchors (optional pin) clear a circle of their Radius, e.g. Scatter Anchors camps; anchors with Radius 0 add nothing.
 */
UCLASS(meta = (DisplayName = "Exclusion Mask", MapForgeCategory = "Masks"))
class MAPFORGE_API UMapForgeNode_ExclusionMask : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask")
	FName MaskName = TEXT("Exclusion");

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "25"))
	float CellSize = 200.f;

	/** Extra fully-excluded distance around every element, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "0"))
	float Margin = 200.f;

	/** cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "0"))
	float Falloff = 800.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Mask", meta = (ClampMin = "0"))
	float PortalRadius = 900.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
