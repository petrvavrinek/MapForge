#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Topology.generated.h"

UENUM(BlueprintType)
enum class EMapForgePortalPlacement : uint8
{
	/** On the organic boundary, moved inward by BoundaryInset. */
	Boundary,
	/** Inside a region with one of RegionTags. */
	Region,
	/**
	 * Caves: against a cave wall inside a region with one of RegionTags (e.g. a chamber), BoundaryInset from the wall, facing away from it.
	 * Needs a Domain with walls (Cave Chambers / Tunnels).
	 */
	Wall
};

/** One named portal slot of the map (entry, main exit, side exits...). */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgePortalSlot
{
	GENERATED_BODY()

	FMapForgePortalSlot();

	/** Identifies the slot for bindings, whatever its position in the list. */
	UPROPERTY()
	FGuid ElementId;

	/** Slot key. With Count > 1 the portals are named Key0, Key1... */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Portal")
	FName Key = TEXT("Entry");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Portal", meta = (Categories = "MapForge.Portal"))
	FGameplayTag Kind;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Portal")
	EMapForgePortalPlacement Placement = EMapForgePortalPlacement::Boundary;

	/** Bind this to an exposed variable for slots that side areas of a World asset use: they write their rolled count to it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Portal", meta = (ClampMin = "0"))
	int32 Count = 1;

	/** Region placement: allowed region tags (empty = any region inside the boundary). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Portal")
	FGameplayTagContainer RegionTags;

	/** Pick the candidate farthest from the portals placed so far (e.g. the main exit opposite the entry). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Portal")
	bool bFarFromOthers = true;

	/** Written to Link.TargetPortalKey: the portal of the destination map to arrive at. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Portal")
	FName TargetPortalKey;
};

/** Places the map's portal slots on the boundary or inside regions, keeping a minimum distance between portals. */
UCLASS(meta = (DisplayName = "Place Portals", MapForgeCategory = "Topology & POIs"))
class MAPFORGE_API UMapForgeNode_PlacePortals : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_PlacePortals();

	/** Placed in order: put the entry first. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Portals")
	TArray<FMapForgePortalSlot> Slots;

	/** cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Portals", meta = (ClampMin = "0"))
	float MinSpacing = 20000.f;

	/** Boundary placement: distance from the boundary into the map, cm. Region placement: smallest distance to it. In a cave: clearance from the walls. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Portals", meta = (ClampMin = "0"))
	float BoundaryInset = 1200.f;

	/** Random candidates evaluated per portal. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Portals", meta = (ClampMin = "1", ClampMax = "256"))
	int32 Candidates = 32;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
	virtual void GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots) const override;
};

/** One POI rule of Place POIs. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgePOIRule
{
	GENERATED_BODY()

	FMapForgePOIRule();

	/** Identifies the rule for bindings, whatever its position in the list. */
	UPROPERTY()
	FGuid ElementId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (Categories = "MapForge.POI"))
	FGameplayTag Type;

	/** Fewer than this fails validation. For an exact count bind Count Min and Count Max to the same variable. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (ClampMin = "0"))
	int32 CountMin = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (ClampMin = "0"))
	int32 CountMax = 2;

	/** Circular footprint radius, cm (flattening + exclusion). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (ClampMin = "100"))
	float FootprintRadius = 1500.f;

	/** Needs the Regions input. The POI centre must lie in a region with one of these tags (empty = any). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI")
	FGameplayTagContainer AllowedRegionTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI")
	FGameplayTagContainer ExcludedRegionTags;

	/** Gap between this POI's footprint and any other POI footprint, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (ClampMin = "0"))
	float MinSpacing = 6000.f;

	/** Gap between the footprint and any portal, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (ClampMin = "0"))
	float MinDistanceFromPortals = 6000.f;

	/** Gap between the footprint and the organic boundary or a cave wall, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (ClampMin = "0"))
	float BoundaryMargin = 1500.f;

	/** Progression band: distance from the entry as a fraction of the farthest boundary point (0 = at the entry, 1 = farthest). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (ClampMin = "0", ClampMax = "1"))
	float EntryBandMin = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (ClampMin = "0", ClampMax = "1"))
	float EntryBandMax = 1.f;

	/**
	 * Roads that continue to another POI or portal pass beside this one instead of running through it, and a short branch path leads in.
	 * The POI itself does not move; Route Paths places the road.
	 * Off = roads run to the POI's centre, so a POI in the middle of a route interrupts it.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI")
	bool bBesideRoad = false;

	/** Smallest gap between the footprint and the edge of a passing road, cm. No road comes closer unless there is no other way. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (ClampMin = "0", EditCondition = "bBesideRoad"))
	float RoadGapMin = 200.f;

	/** Largest gap between the footprint and the edge of the passing road where the branch path starts, cm (seeded per POI). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI", meta = (ClampMin = "0", EditCondition = "bBesideRoad"))
	float RoadGapMax = 800.f;

	/** Prefabs to pick from (seeded). Empty = resolved by the Theme through ContentTag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI")
	TArray<FMapPOIContent> ContentPool;

	/** Theme key used when ContentPool is empty. Empty = Type. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI")
	FGameplayTag ContentTag;

	/** Anchors placed relative to each POI by the POI Anchors node (camp centre, boss arena...). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI")
	TArray<FMapForgePOIAnchorSpec> Anchors;
};

/** Places POIs from a rule list: count, footprint, regions, spacing, progression band and content. */
UCLASS(meta = (DisplayName = "Place POIs", MapForgeCategory = "Topology & POIs"))
class MAPFORGE_API UMapForgeNode_PlacePOIs : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|POIs")
	TArray<FMapForgePOIRule> Rules;

	/** Portal key of the entry, for the progression band. */
	UPROPERTY(EditAnywhere, Category = "MapForge|POIs")
	FName EntryKey = TEXT("Entry");

	/** Random candidates tried per POI. */
	UPROPERTY(EditAnywhere, Category = "MapForge|POIs", meta = (ClampMin = "1", ClampMax = "4096"))
	int32 CandidatesPerPOI = 200;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Abstract connectivity over portals + POIs: minimum spanning tree plus K loop edges. */
UCLASS(meta = (DisplayName = "Connect", MapForgeCategory = "Topology & POIs"))
class MAPFORGE_API UMapForgeNode_Connect : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_Connect();

	/** Extra edges that close loops. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Connect", meta = (ClampMin = "0"))
	int32 LoopEdges = 2;

	/** Loop edges longer than this are never added, cm. Longer tree edges produce a warning. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Connect", meta = (ClampMin = "100"))
	float MaxEdgeLength = 40000.f;

	/** A loop edge is only added if the existing route between its ends is at least this many times longer. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Connect", meta = (ClampMin = "1"))
	float LoopMinDetour = 1.6f;

	/** Portal keys of the main route, in order. Tree edges on the route between them get MainEdgeType. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Connect")
	TArray<FName> MainRouteKeys;

	UPROPERTY(EditAnywhere, Category = "MapForge|Connect", meta = (Categories = "MapForge.Path"))
	FGameplayTag MainEdgeType;

	UPROPERTY(EditAnywhere, Category = "MapForge|Connect", meta = (Categories = "MapForge.Path"))
	FGameplayTag BranchEdgeType;

	/**
	 * Every portal is the end of one route, to its nearest POI, and no route continues through it.
	 * For portals inside the map, where they would otherwise become stops on the way.
	 * Without POIs this has no effect.
	 */
	UPROPERTY(EditAnywhere, Category = "MapForge|Connect")
	bool bPortalsEndRoutes = false;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Area level gradient from the entry to the exit portal, written to regions, POIs and anchors. */
UCLASS(meta = (DisplayName = "Assign Area Level", MapForgeCategory = "Topology & POIs"))
class MAPFORGE_API UMapForgeNode_AssignAreaLevel : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Level at the entry. */
	UPROPERTY(EditAnywhere, Category = "MapForge|AreaLevel")
	int32 BaseLevel = 1;

	/** Levels added between the entry and the exit. */
	UPROPERTY(EditAnywhere, Category = "MapForge|AreaLevel", meta = (ClampMin = "0"))
	int32 LevelSpan = 2;

	UPROPERTY(EditAnywhere, Category = "MapForge|AreaLevel")
	FName EntryKey = TEXT("Entry");

	/** Without an exit portal the gradient runs to the farthest element from the entry. */
	UPROPERTY(EditAnywhere, Category = "MapForge|AreaLevel")
	FName ExitKey = TEXT("MainExit");

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
