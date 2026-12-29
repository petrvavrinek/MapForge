#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Anchors.generated.h"

struct FMapForgeAnchorsData;

/**
 * Scatters tagged anchors (e.g. enemy camps) by count or density, away from portals, the entry, POIs and paths, preferring some regions.
 * Area level comes from the region under the anchor.
 */
UCLASS(meta = (DisplayName = "Scatter Anchors", MapForgeCategory = "Anchors"))
class MAPFORGE_API UMapForgeNode_ScatterAnchors : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_ScatterAnchors();

	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (Categories = "MapForge.Anchor"))
	FGameplayTag Tag;

	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	int32 Count = 6;

	/** Anchors per km² of playable area. > 0 replaces Count. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	float DensityPerKm2 = 0.f;

	/** Anchor radius, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	float Radius = 1200.f;

	/** Between anchors of this node, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	float MinSpacing = 8000.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	float MinDistanceFromPortals = 8000.f;

	/** Extra keep-out around the entry portal, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	float MinDistanceFromEntry = 20000.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors")
	FName EntryKey = TEXT("Entry");

	/** Gap to POI footprints, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	float MinDistanceFromPOIs = 3000.f;

	/** Hard gap from path edges, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	float MinDistanceFromPaths = 1200.f;

	/** Off-road preference: the score grows with path distance up to this, cm (0 = no preference). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	float PreferredPathDistance = 5000.f;

	/** Gap from the organic boundary, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	float BoundaryMargin = 2000.f;

	/** Score bonus inside regions with one of these tags. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors")
	FGameplayTagContainer PreferredRegionTags;

	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "0"))
	float RegionPreference = 1.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors")
	FGameplayTagContainer ExcludedRegionTags;

	/** Random candidates scored per anchor. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Anchors", meta = (ClampMin = "1", ClampMax = "512"))
	int32 CandidatesPerAnchor = 32;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;

protected:
	/**
	 * Subclasses can add to or change the scattered anchors before they are output, e.g. companion anchors beside each one.
	 * Use Ctx's random stream and ids (with a salt of your own) so the result stays deterministic.
	 */
	virtual void PostScatter(FMapForgeNodeContext& Ctx, FMapForgeAnchorsData& Anchors) const {}
};

/** Places the anchors declared in the POI rules relative to each POI and links them to it. */
UCLASS(meta = (DisplayName = "POI Anchors", MapForgeCategory = "Anchors"))
class MAPFORGE_API UMapForgeNode_POIAnchors : public UMapForgeNode
{
	GENERATED_BODY()

public:
	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Arrival transform next to each portal, plus a group of player starts at the entry. */
UCLASS(meta = (DisplayName = "Player Start / Portal Arrival", MapForgeCategory = "Anchors"))
class MAPFORGE_API UMapForgeNode_PlayerStart : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** In front of the portal (into the map), cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Arrival", meta = (ClampMin = "0"))
	float ArrivalDistance = 600.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Arrival", meta = (ClampMin = "0"))
	float ArrivalRadius = 300.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Arrival")
	FName EntryKey = TEXT("Entry");

	/** Player starts at the entry (co-op party). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Arrival", meta = (ClampMin = "0", ClampMax = "16"))
	int32 PlayerStartCount = 4;

	/** cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Arrival", meta = (ClampMin = "0"))
	float PlayerStartSpacing = 250.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
