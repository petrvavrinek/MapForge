#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Layout/MapForgeLayout.h"
#include "Rooms/MapForgeRoomKit.h"

class UMapForgeRoomKit;

/**
 * Room-kit placement as plain data: a snapshot of a kit taken on the game thread at compile time, and the deterministic, thread-safe search that turns an
 * abstract room graph into placed modules.
 * Shared by the Place Room Modules node, the Room Kit realizer and the tests.
 */
namespace UE::MapForge::Rooms
{
	/** A pose on the floor plane: yaw (degrees) then translation. Multiples of 90 degrees rotate exactly. */
	struct MAPFORGE_API FPose
	{
		FVector2D Location = FVector2D::ZeroVector;
		double Yaw = 0.0;

		FPose() = default;
		FPose(const FVector2D& InLocation, double InYaw);

		FVector2D TransformPoint(const FVector2D& P) const { return Location + TransformVector(P); }
		FVector2D TransformVector(const FVector2D& V) const { return FVector2D(V.X * Cos - V.Y * Sin, V.X * Sin + V.Y * Cos); }
		FTransform ToTransform() const;
		static FPose FromTransform(const FTransform& Transform);

	private:
		double Cos = 1.0;
		double Sin = 0.0;
	};

	/** Yaw normalized to [0, 360), snapped to 1e-6 degrees (so poses built along different chains agree). */
	MAPFORGE_API double NormalizeYaw(double Yaw);

	struct FSocketData
	{
		FName Name;
		FVector2D Location = FVector2D::ZeroVector;
		double Yaw = 0.0;
		FGameplayTag SizeTag;
		double Width = 300.0;
	};

	/** One module as plain data. */
	struct FModuleData
	{
		FSoftObjectPath Path;
		FString Name;
		FGameplayTagContainer Tags;
		/** Counter-clockwise. */
		TArray<FVector2D> Footprint;
		FBox2D Bounds = FBox2D(ForceInit);
		/** The walkable point farthest from the walls (centre of the room for anchor rules). */
		FVector2D Center = FVector2D::ZeroVector;
		TArray<FSocketData> Sockets;
		TArray<FMapForgeRoomMarker> Markers;
		double WallThickness = 50.0;
		double Weight = 1.0;
		int32 MaxCount = 0;
	};

	/** A kit as plain data, safe to read on worker threads. */
	struct MAPFORGE_API FKitData
	{
		FSoftObjectPath Path;
		TArray<FModuleData> Modules;
		/** Socket sizes the kit has a wall cap for. */
		TArray<FGameplayTag> CappedSizes;

		/** Canonical text of everything that affects placement (part of the graph version). */
		FString ToVersionString() const;
	};

	/** Game thread. Copies the kit; reports what ValidateKit reports. False if there is nothing usable. */
	MAPFORGE_API bool SnapshotKit(const UMapForgeRoomKit& Kit, FKitData& OutData, TArray<FString>& OutErrors, TArray<FString>& OutWarnings);

	/** Module footprint placed in layout space (counter-clockwise). */
	MAPFORGE_API TArray<FVector2D> TransformPolygon(TConstArrayView<FVector2D> Polygon, const FPose& Pose);

	/**
	 * True if the interiors of two simple polygons intersect.
	 * Polygons that only touch (shared edges or corners, or less than Tolerance cm of overlap) do not count.
	 */
	MAPFORGE_API bool PolygonsOverlap(TConstArrayView<FVector2D> A, TConstArrayView<FVector2D> B, double Tolerance = 2.0);

	struct FPlaceSettings
	{
		/** Candidates tried before the search gives up (the graph then retries). */
		int32 MaxSteps = 4000;
		/** Largest side of the dungeon's bounding box, cm (0 = unlimited). */
		double MaxSize = 0.0;
		/** Rooms whose role no module has use modules with this tag instead. */
		FGameplayTag FallbackTag;
	};

	struct FPlaceStats
	{
		/** Candidates tried. */
		int32 Steps = 0;
		/** Times the search undid a placed room. */
		int32 Backtracks = 0;
	};

	enum class EPlaceResult : uint8
	{
		Success,
		/** No placement within the step budget: retry with another seed / attempt. */
		Fail,
		/** The kit cannot work for this graph (e.g. no module for a role). */
		Error
	};

	/** How many sockets room I needs: its parent, its children and its portal. */
	MAPFORGE_API int32 CountNeededSockets(const FMapRoomGraph& Graph, int32 Room);

	/**
	 * Chooses a module and pose for every room of Abstract (tree order: parents first): the root sits at the origin with a random 90-degree yaw; every other
	 * room connects one of its sockets to a free socket of its parent with the same size, without overlapping any placed footprint.
	 * Candidates are tried in a weighted random order; when a room has none left the search backtracks chronologically, within MaxSteps.
	 * On success OutPlaced holds the rooms with Module, Transform, UsedSockets and PortalSocket set, and Connections at socket level (parent first), in
	 * Abstract's order.
	 */
	MAPFORGE_API EPlaceResult PlaceRooms(const FMapRoomGraph& Abstract, const FKitData& Kit, const FPlaceSettings& Settings, FRandomStream& Random,
		FMapRoomGraph& OutPlaced, FPlaceStats& OutStats, FString& OutMessage);

	/** The module of a placed room, or null. */
	MAPFORGE_API const FModuleData* FindModule(const FKitData& Kit, const FSoftObjectPath& Path);

	/** World (layout space) position and outward direction of a placed room's socket. */
	MAPFORGE_API void GetSocketPose(const FModuleData& Module, const FTransform& RoomTransform, int32 Socket, FVector2D& OutLocation, FVector2D& OutDirection);
}
