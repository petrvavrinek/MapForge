#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "StructUtils/InstancedStruct.h"

#include "MapForgeRoomKit.generated.h"

class AActor;

/**
 * Room-kit dungeons.
 *
 * A room module is a hand-made room or corridor: a prefab actor for the visuals and collision, plus the data generation needs: the footprint polygon, the door
 * sockets and the anchor markers.
 * Module space: X/Y is the floor plane, Z = 0 is the floor, the origin is anywhere inside.
 * Generation only reads this data asset (never the prefab), so it stays pure.
 */

/** One problem module or kit validation found, with the item it is about (the editors highlight and select it). */
struct MAPFORGE_API FMapForgeRoomIssue
{
	enum class ESubject : uint8
	{
		/** The kit as a whole. */
		Kit,
		/** The module as a whole (tags, prefab, walls). */
		Module,
		/** Index: footprint point (edge Index goes from point Index to the next). */
		Footprint,
		/** Index: socket. */
		Socket,
		/** Index: marker. */
		Marker,
		/** Index: kit cap entry, or INDEX_NONE for a socket size without one. */
		Cap
	};

	ESubject Subject = ESubject::Module;
	/** Kit validation: the module entry the issue is about (INDEX_NONE for kit-level issues). */
	int32 Module = INDEX_NONE;
	int32 Index = INDEX_NONE;
	bool bError = true;
	FText Text;
};

/** A doorway on the footprint edge. Two sockets connect when their size tags match: they then face each other. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRoomSocket
{
	GENERATED_BODY()

	/** For messages and editor tools. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	FName Name;

	/** Centre of the doorway on the footprint edge, module space, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	FVector2D Location = FVector2D::ZeroVector;

	/** Direction the doorway faces, out of the room (degrees; 0 = +X). Must be perpendicular to its footprint edge. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	float Yaw = 0.f;

	/** Size class (MapForge.Socket.*): only sockets with the same tag connect, and caps are chosen by it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (Categories = "MapForge.Socket"))
	FGameplayTag SizeTag;

	/** Clear width of the doorway, cm (walkable mask, door and cap pieces). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (ClampMin = "50"))
	float Width = 300.f;

	FVector2D GetDirection() const
	{
		const double R = FMath::DegreesToRadians(double(Yaw));
		return FVector2D(FMath::Cos(R), FMath::Sin(R));
	}
};

/** A gameplay spot inside a module. Place Room Modules turns it into a layout anchor (enemy camp, chest, light...). */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRoomMarker
{
	GENERATED_BODY()

	/** Unique inside the module (anchor ids and messages use the marker's index, the name is for people). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (Categories = "MapForge.Anchor"))
	FGameplayTag Tag;

	/** Module space, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	FVector2D Location = FVector2D::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	float Yaw = 0.f;

	/** Anchor radius, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (ClampMin = "0"))
	float Radius = 300.f;

	/** Probability that the anchor exists in a placed copy of the module (rolled per room). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms", meta = (ClampMin = "0", ClampMax = "1"))
	float Chance = 1.f;

	/** Handler-specific data copied into FMapAnchor::Params. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Rooms")
	FInstancedStruct Params;
};

/** One hand-made room or corridor of a room kit. */
UCLASS(BlueprintType)
class MAPFORGE_API UMapForgeRoomModule : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** What the module can be used as (MapForge.Room.Chamber, Corridor, Entry, Exit, Boss, Treasure, DeadEnd...). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms", meta = (Categories = "MapForge.Room"))
	FGameplayTagContainer Tags;

	/**
	 * Outer outline of the module including its walls, module space, cm.
	 * Simple polygon (any winding); placed modules never overlap, but may touch.
	 * Sockets lie on its edges.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	TArray<FVector2D> Footprint;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms", meta = (TitleProperty = "Name"))
	TArray<FMapForgeRoomSocket> Sockets;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms", meta = (TitleProperty = "Name"))
	TArray<FMapForgeRoomMarker> Markers;

	/** Wall thickness along the footprint, cm: the walkable floor is the footprint shrunk by this. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms", meta = (ClampMin = "0"))
	float WallThickness = 50.f;

	/** Visuals and collision (Blueprint prefab or Packed Level Actor Blueprint), spawned at the room's transform. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	TSoftClassPtr<AActor> Prefab;

	/** Optional: the theme's prefab set for this tag replaces Prefab (reskins a kit per theme). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	FGameplayTag ThemeKey;

	/** Relative pick probability among the modules that fit a room. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms", meta = (ClampMin = "0"))
	float Weight = 1.f;

	/** Max copies in one dungeon (0 = unlimited). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms", meta = (ClampMin = "0"))
	int32 MaxCount = 0;

	/** Socket tolerance: distance from the footprint edge (cm) and angle to the edge normal (degrees). */
	static constexpr double SocketEdgeTolerance = 5.0;
	static constexpr double SocketAngleTolerance = 2.0;

	/** Checks footprint, sockets (on the footprint edge, facing out, fitting the edge) and markers (inside). */
	void ValidateModule(TArray<FText>& OutErrors, TArray<FText>& OutWarnings) const;

	/** ValidateModule, each message with the item it is about. */
	void CollectIssues(TArray<FMapForgeRoomIssue>& OutIssues) const;

	/**
	 * Nearest footprint edge to a point (module space): the edge index (from point Edge to the next), the parameter along it (0..1) and the distance.
	 * False if the footprint has fewer than 2 points.
	 */
	bool FindNearestEdge(const FVector2D& Point, int32& OutEdge, double& OutAlpha, double& OutDistance) const;

	/** Outward normal of a footprint edge (either winding). */
	FVector2D GetEdgeOutwardNormal(int32 Edge) const;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;

	/**
	 * Replaces Markers with the MapForge Anchor Markers of the Prefab (components of the Blueprint, at their relative transform from the actor root).
	 * Keeps the Chance of markers with the same name.
	 */
	UFUNCTION(CallInEditor, Category = "MapForge|Rooms")
	void RefreshMarkersFromPrefab();
#endif
};

/** Closes or frames a door socket of one size. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRoomCap
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms", meta = (Categories = "MapForge.Socket"))
	FGameplayTag SizeTag;

	/**
	 * Wall piece spawned in every unused socket of this size, at the socket transform (X points out of the room; the piece should fill the doorway inside the
	 * footprint, i.e. on -X).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	TSoftClassPtr<AActor> WallCap;

	/** Optional door frame spawned once per connection of this size, at the first room's socket transform. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	TSoftClassPtr<AActor> Door;
};

/** The modules a room-kit dungeon is assembled from, and the caps for its sockets. */
UCLASS(BlueprintType)
class MAPFORGE_API UMapForgeRoomKit : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	TArray<TObjectPtr<UMapForgeRoomModule>> Modules;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms", meta = (TitleProperty = "SizeTag"))
	TArray<FMapForgeRoomCap> Caps;

	/** Cap entry for a socket size (exact tag), or null. */
	const FMapForgeRoomCap* FindCap(const FGameplayTag& SizeTag) const;

	/** Validates every module, and that every socket size used has a wall cap. */
	void ValidateKit(TArray<FText>& OutErrors, TArray<FText>& OutWarnings) const;

	/** ValidateKit, each message with the item (and module entry) it is about. */
	void CollectIssues(TArray<FMapForgeRoomIssue>& OutIssues) const;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif
};
