#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Height.generated.h"

/**
 * Terraces (Diablo-like plateaus) where a coverage noise allows them.
 * Outputs a Cliff mask (1 = riser steeper than CliffSlope) that Route Paths and Require Reachable use as a blocker.
 */
UCLASS(meta = (DisplayName = "Plateaus / Cliffs", MapForgeCategory = "Height"))
class MAPFORGE_API UMapForgeNode_Plateaus : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Height of one terrace step, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Plateaus", meta = (ClampMin = "10"))
	float StepHeight = 500.f;

	/** Fraction of each step's height range used by its riser (small = sharp cliffs). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Plateaus", meta = (ClampMin = "0.01", ClampMax = "1"))
	float RiserFraction = 0.15f;

	/** 0 = no change, 1 = full terraces where covered. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Plateaus", meta = (ClampMin = "0", ClampMax = "1"))
	float Strength = 1.f;

	/** Terraces only where coverage noise (0..1) exceeds this (0 = everywhere). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Plateaus", meta = (ClampMin = "0", ClampMax = "1"))
	float CoverageThreshold = 0.5f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Plateaus", meta = (ClampMin = "100"))
	float CoverageWavelength = 30000.f;

	/** Coverage noise range over which terraces fade in. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Plateaus", meta = (ClampMin = "0.001", ClampMax = "1"))
	float CoverageBlend = 0.08f;

	/** Rise / run above which the Cliff mask is 1. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Plateaus", meta = (ClampMin = "0.05"))
	float CliffSlope = 0.9f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Plateaus")
	FName CliffMaskName = TEXT("Cliff");

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

UENUM(BlueprintType)
enum class EMapForgeCarveMode : uint8
{
	/** Level the ground across the path to its smoothed height profile (roads). */
	Flatten,
	/** Cut a channel with a bank profile; the water line never rises along the flow or above either bank (rivers, lakes). */
	Channel
};

/** How Carve Paths treats one path type. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeCarveProfile
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Carve", meta = (Categories = "MapForge.Path"))
	FGameplayTag Type;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Carve")
	EMapForgeCarveMode Mode = EMapForgeCarveMode::Flatten;

	/** Flatten: blend from the path edge back to the terrain, cm. Channel: bank width, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Carve", meta = (ClampMin = "0"))
	float BlendDistance = 800.f;

	/** Channel: bed depth below the water line, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Carve", meta = (ClampMin = "0"))
	float Depth = 250.f;

	/** Length of the moving average applied to the height profile along the path, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Carve", meta = (ClampMin = "0"))
	float ProfileSmoothing = 2500.f;

	/** Lower first. Rivers usually carve after roads so the river wins at crossings (bridges). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Carve")
	int32 Priority = 0;
};

/** Flattens roads and carves riverbeds/lakes into the heightfield. */
UCLASS(meta = (DisplayName = "Carve Paths", MapForgeCategory = "Height"))
class MAPFORGE_API UMapForgeNode_CarvePaths : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_CarvePaths();

	/** Paths whose type has no profile are not carved. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Carve")
	TArray<FMapForgeCarveProfile> Profiles;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Flat pads under POI footprints and portals, blended into the terrain. */
UCLASS(meta = (DisplayName = "Flatten Footprints", MapForgeCategory = "Height"))
class MAPFORGE_API UMapForgeNode_FlattenFootprints : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Flatten", meta = (ClampMin = "0"))
	float BlendRadius = 1500.f;

	/** Pad radius around each portal, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Flatten", meta = (ClampMin = "0"))
	float PortalRadius = 900.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Raises (or lowers) the ground outside the organic boundary to frame the playable area. */
UCLASS(meta = (DisplayName = "Edge Rim", MapForgeCategory = "Height"))
class MAPFORGE_API UMapForgeNode_EdgeRim : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Offset at full rim, cm. Negative lowers (cliff drop). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rim")
	float RimHeight = 2500.f;

	/** Distance outside the boundary at which the full offset is reached, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rim", meta = (ClampMin = "1"))
	float RimWidth = 3000.f;

	/** The rise starts this far inside the boundary, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rim", meta = (ClampMin = "0"))
	float InnerFalloff = 300.f;

	/** Relative noise on the offset (0..1). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rim", meta = (ClampMin = "0", ClampMax = "1"))
	float NoiseAmount = 0.35f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rim", meta = (ClampMin = "100"))
	float NoiseWavelength = 5000.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
