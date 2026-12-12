#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Validation.generated.h"

/**
 * Floods the walkable mask (inside the boundary, not too steep, not blocked by masks or rivers except at bridges) from the entry portal.
 * Fails if a portal or POI cannot be reached.
 * Outputs the flood as a "Reachable" mask (1 = reached, 0.35 = walkable but cut off, 0 = blocked).
 */
UCLASS(meta = (DisplayName = "Require Reachable", MapForgeCategory = "Validation"))
class MAPFORGE_API UMapForgeNode_RequireReachable : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_RequireReachable();

	UPROPERTY(EditAnywhere, Category = "MapForge|Validation", meta = (ClampMin = "25"))
	float CellSize = 200.f;

	/** Rise / run. Needs the HeightField input. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Validation", meta = (ClampMin = "0"))
	float MaxWalkableSlope = 0.8f;

	/** Blocker masks block where their value exceeds this. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Validation")
	float MaskBlockThreshold = 0.5f;

	/** Path types on BlockerPaths that block (empty = all). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Validation")
	FGameplayTagContainer BlockerPathTypes;

	/** A target counts as reached if any reached cell lies within its radius plus this, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Validation", meta = (ClampMin = "0"))
	float TargetTolerance = 400.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Validation")
	FName EntryKey = TEXT("Entry");

	UPROPERTY(EditAnywhere, Category = "MapForge|Validation")
	bool bRequirePOIs = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|Validation")
	FName MaskName = TEXT("Reachable");

	virtual bool IsValidationNode() const override { return true; }
	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

UENUM(BlueprintType)
enum class EMapForgeElementType : uint8
{
	POI,
	Portal,
	Anchor,
	Path,
	Region
};

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeCountRule
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Validation")
	EMapForgeElementType Element = EMapForgeElementType::POI;

	/** POI type / portal kind / anchor tag / path type / region tag to count (empty = all). Hierarchical match. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Validation")
	FGameplayTag Tag;

	/** Portals only: key prefix (e.g. "Side" matches Side0, Side1). Empty = any. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Validation")
	FString PortalKeyPrefix;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Validation", meta = (ClampMin = "0"))
	int32 Min = 1;

	/** -1 = no maximum. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Validation", meta = (ClampMin = "-1"))
	int32 Max = -1;
};

/** Fails unless every rule's element count is within [Min, Max] (e.g. at least 1 exit, at least 3 camps). */
UCLASS(meta = (DisplayName = "Require Count", MapForgeCategory = "Validation"))
class MAPFORGE_API UMapForgeNode_RequireCount : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Validation")
	TArray<FMapForgeCountRule> Rules;

	virtual bool IsValidationNode() const override { return true; }
	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Fails if a POI footprint overlaps a blocking path (river, lake...), another POI or a portal. */
UCLASS(meta = (DisplayName = "Assert No Overlap", MapForgeCategory = "Validation"))
class MAPFORGE_API UMapForgeNode_AssertNoOverlap : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_AssertNoOverlap();

	/** Path types that must not touch a footprint (empty = all). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Validation")
	FGameplayTagContainer PathTypes;

	/** Paths that start or end at a POI may overlap it (roads leading in). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Validation")
	bool bIgnoreConnectedPaths = true;

	/** Extra clearance, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Validation", meta = (ClampMin = "0"))
	float Margin = 200.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Validation")
	bool bCheckPOIsAgainstEachOther = true;

	/** Portal pad radius for POI-vs-portal and path-vs-portal checks, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Validation", meta = (ClampMin = "0"))
	float PortalRadius = 900.f;

	virtual bool IsValidationNode() const override { return true; }
	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
