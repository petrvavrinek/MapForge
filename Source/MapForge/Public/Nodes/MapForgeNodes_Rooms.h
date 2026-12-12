#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"
#include "Rooms/MapForgeRoomPlacement.h"

#include "MapForgeNodes_Rooms.generated.h"

class UMapForgeRoomKit;

/**
 * Room-kit dungeons.
 * Room Grammar builds an abstract room graph (roles and a tree, no geometry); Place Room Modules realizes it with the modules of a kit and emits what every
 * other map has: portals, anchors, a Domain whose WallSDF marks everything outside the rooms as solid, a walkable mask and a flat heightfield, so Require
 * Reachable, Player Start, the masks and the NavMesh work unchanged.
 */

/** A special room (boss, treasure...) Room Grammar places by distance along the main path. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRoomSpecialRule
{
	GENERATED_BODY()

	/** The room's role (MapForge.Room.Boss, Treasure...): Place Room Modules picks a module with this tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (Categories = "MapForge.Room"))
	FGameplayTag Role;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "16"))
	int32 Count = 1;

	/**
	 * Off: replaces a chamber on the main path whose progress (0 = entry, 1 = exit) is in the band.
	 * On: the end of a branch leaving the main path within the band (a new one-room branch if no branch fits).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	bool bOnBranch = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "1"))
	float ProgressMin = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "1"))
	float ProgressMax = 1.f;
};

/**
 * Room Grammar: an abstract room graph.
 * A main path from the entry room to the exit room (its length in rooms is rolled), branches leaving it, single dead-end rooms, special rooms (boss,
 * treasure...) by distance along the main path, side exits at branch ends, and corridors inserted between connected rooms by chance.
 * Every room gets a role tag that Place Room Modules matches against module tags.
 * Portal slots: the entry room holds "Entry", the exit room "MainExit" (MainExitCount > 0) and side exits "Side0", "Side1"...
 */
UCLASS(meta = (DisplayName = "Room Grammar", MapForgeCategory = "Dungeon"))
class MAPFORGE_API UMapForgeNode_RoomGrammar : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_RoomGrammar();

	/** Rooms on the main path, entry and exit included (corridors not counted). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "1", ClampMax = "64"))
	int32 MainPathMin = 5;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "1", ClampMax = "64"))
	int32 MainPathMax = 8;

	/** Branches leaving the main path. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "32"))
	int32 BranchCountMin = 1;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "32"))
	int32 BranchCountMax = 2;

	/** Rooms per branch. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "1", ClampMax = "16"))
	int32 BranchLengthMin = 1;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "1", ClampMax = "16"))
	int32 BranchLengthMax = 2;

	/** Single dead-end rooms hanging off the main path or a branch. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "32"))
	int32 DeadEndCountMin = 1;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "32"))
	int32 DeadEndCountMax = 2;

	/** Extra rooms (branches, dead ends, side exits) one room may have hanging off it, besides the main path. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "8"))
	int32 MaxAttachmentsPerRoom = 2;

	/** Probability of a corridor between two connected rooms. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "1"))
	float CorridorChance = 0.5f;

	/** 0 = the main path ends in an ordinary room without an exit portal. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "1"))
	int32 MainExitCount = 1;

	/** Side exits ("Side0"...) at branch ends (new one-room branches if there are not enough). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "8"))
	int32 SideExitCount = 0;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms")
	TArray<FMapForgeRoomSpecialRule> SpecialRooms;

	/** Role tags. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms|Roles", meta = (Categories = "MapForge.Room"))
	FGameplayTag EntryRole;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms|Roles", meta = (Categories = "MapForge.Room"))
	FGameplayTag ExitRole;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms|Roles", meta = (Categories = "MapForge.Room"))
	FGameplayTag ChamberRole;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms|Roles", meta = (Categories = "MapForge.Room"))
	FGameplayTag CorridorRole;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms|Roles", meta = (Categories = "MapForge.Room"))
	FGameplayTag DeadEndRole;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
	virtual void GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots) const override;
};

/** An anchor Place Room Modules adds at the centre of every room that matches (besides the modules' own markers). */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRoomAnchorRule
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (Categories = "MapForge.Anchor"))
	FGameplayTag Tag;

	/** Rooms whose role or module has one of these tags (empty = every room). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	FGameplayTagContainer RoomTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	FGameplayTagContainer ExcludedRoomTags;

	/** Probability per matching room. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "1"))
	float Chance = 1.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (ClampMin = "0"))
	float Radius = 300.f;

	/** Skip rooms whose module already has a marker with this tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	bool bSkipIfModuleHasMarker = true;
};

/**
 * Place Room Modules: realizes the Room Grammar's abstract graph with the modules of a room kit.
 * Each room gets a module that has its role tag and enough door sockets; it connects to a free socket of its parent with a socket of the same size (the
 * doorways meet, facing each other), and footprints may not overlap.
 * The search backtracks within MaxSteps; if it fails the node returns Fail and the graph retries with the next attempt.
 *
 * Outputs: the placed RoomGraph (for the Room Kit realizer), one region per room (its footprint), portals in front of a free socket of each portal room (facing
 * into the room), anchors from the modules' markers and the anchor rules, a Domain whose WallSDF is negative on the rooms' walkable floor (footprints minus
 * walls, plus doorways), the same floor as the Walkable mask, and a flat heightfield at Z = 0.
 */
UCLASS(meta = (DisplayName = "Place Room Modules", MapForgeCategory = "Dungeon"))
class MAPFORGE_API UMapForgeNode_PlaceRoomModules : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_PlaceRoomModules();

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms")
	TObjectPtr<UMapForgeRoomKit> Kit;

	/** Rooms whose role no module has (with enough sockets) use modules with this tag. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (Categories = "MapForge.Room"))
	FGameplayTag FallbackRole;

	/** Candidates tried before giving up (the graph then retries). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "1"))
	int32 MaxSteps = 4000;

	/** Largest side of the dungeon, cm (0 = unlimited). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0"))
	float MaxSize = 30000.f;

	/** Solid space kept around the rooms inside the map bounds, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0"))
	float Margin = 2000.f;

	/** Resolution of the wall SDF and the walkable mask, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "10"))
	float CellSize = 50.f;

	/** Portals stand this far inside the room from their socket, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (ClampMin = "0"))
	float PortalInset = 250.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms", meta = (Categories = "MapForge.Portal"))
	FGameplayTag PortalKind;

	/** Added to every room region (besides the room's role and its module's tags). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms")
	FGameplayTagContainer RegionTags;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms")
	TArray<FMapForgeRoomAnchorRule> AnchorRules;

	UPROPERTY(EditAnywhere, Category = "MapForge|Rooms")
	FName WalkableMaskName = TEXT("Walkable");

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
	virtual void SnapshotReferencedAssets(FString& OutVersion, TArray<FString>& OutErrors, TArray<FString>& OutWarnings) override;

private:
	/** Set on the compiled snapshot only (SnapshotReferencedAssets). */
	TSharedPtr<const UE::MapForge::Rooms::FKitData> KitData;
};
