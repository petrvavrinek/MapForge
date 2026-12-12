#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MapForgeTypes.h"
#include "StructUtils/InstancedStruct.h"

#include "MapForgeLayout.generated.h"

class AActor;
class UWorld;

/**
 * FMapLayout: the full output of generation.
 * Plain data only.
 * Coordinates are centimetres, local to the instance origin; X/Y is the map plane.
 */

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapLayoutHeader
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	int32 Seed = 0;

	/** Identifies the Map Type that produced the layout (its asset path). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	FName MapTypeId;

	/** Content hash of the compiled graph (nodes, settings, links, parameters). */
	UPROPERTY(VisibleAnywhere, Category = "MapForge|Layout")
	uint64 GraphVersion = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	FBox2D Bounds = FBox2D(ForceInit);

	/** Organic playable outline (closed polygon) inside Bounds. Empty = Bounds rectangle. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	TArray<FVector2D> Boundary;

	/** 0-based attempt that produced this layout (validation retries increment it). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	int32 Attempt = 0;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Layout")
	uint64 LayoutHash = 0;
};

/** One chunk of the heightfield. Owns a block of vertices, row-major. */
USTRUCT()
struct MAPFORGE_API FMapHeightFieldChunk
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<float> Heights;

	/** Optional, same size as Heights; non-zero = hole. Empty = no holes. */
	UPROPERTY()
	TArray<uint8> HoleMask;
};

/**
 * Heights on a regular vertex grid, stored in square chunks of ChunkCells x ChunkCells vertices.
 * Chunks own disjoint vertex blocks; chunks on the last row/column may be smaller.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapHeightField
{
	GENERATED_BODY()

	/** Local position of vertex (0, 0). */
	UPROPERTY(VisibleAnywhere, Category = "MapForge|HeightField")
	FVector2D Origin = FVector2D::ZeroVector;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|HeightField")
	float CellSize = 100.f;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|HeightField")
	int32 NumVertsX = 0;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|HeightField")
	int32 NumVertsY = 0;

	/** Vertices per chunk side. */
	UPROPERTY(VisibleAnywhere, Category = "MapForge|HeightField")
	int32 ChunkCells = 64;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|HeightField")
	int32 NumChunksX = 0;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|HeightField")
	int32 NumChunksY = 0;

	UPROPERTY()
	TArray<FMapHeightFieldChunk> Chunks;

	/** Allocates a zeroed grid. */
	void Init(const FVector2D& InOrigin, int32 InNumVertsX, int32 InNumVertsY, float InCellSize, int32 InChunkCells);

	bool IsValid() const { return NumVertsX > 1 && NumVertsY > 1 && Chunks.Num() == NumChunksX * NumChunksY; }

	int32 GetChunkWidth(int32 ChunkX) const { return FMath::Min(ChunkCells, NumVertsX - ChunkX * ChunkCells); }
	int32 GetChunkHeight(int32 ChunkY) const { return FMath::Min(ChunkCells, NumVertsY - ChunkY * ChunkCells); }

	float GetHeight(int32 X, int32 Y) const
	{
		const int32 CX = X / ChunkCells;
		const int32 CY = Y / ChunkCells;
		const FMapHeightFieldChunk& Chunk = Chunks[CY * NumChunksX + CX];
		return Chunk.Heights[(Y - CY * ChunkCells) * GetChunkWidth(CX) + (X - CX * ChunkCells)];
	}

	void SetHeight(int32 X, int32 Y, float Height)
	{
		const int32 CX = X / ChunkCells;
		const int32 CY = Y / ChunkCells;
		FMapHeightFieldChunk& Chunk = Chunks[CY * NumChunksX + CX];
		Chunk.Heights[(Y - CY * ChunkCells) * GetChunkWidth(CX) + (X - CX * ChunkCells)] = Height;
	}

	FVector2D GetVertexPosition(int32 X, int32 Y) const { return Origin + FVector2D(X, Y) * CellSize; }

	/** Bilinear height at a local position, clamped to the grid. Returns 0 for an invalid field. */
	float SampleHeight(const FVector2D& LocalPosition) const;

	/** Min/max height over all vertices. */
	FVector2f GetHeightRange() const;

	/** All heights as one row-major NumVertsX * NumVertsY array (independent of chunking). */
	void CopyToArray(TArray<float>& OutHeights) const;

	/** Inverse of CopyToArray. Heights must hold NumVertsX * NumVertsY values. */
	void SetFromArray(TConstArrayView<float> Heights);
};

/** Named scalar raster (ForestDensity, RoadDistance, Wetness...). */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapMask
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Mask")
	FName Name;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Mask")
	FVector2D Origin = FVector2D::ZeroVector;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Mask")
	float CellSize = 100.f;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Mask")
	int32 SizeX = 0;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Mask")
	int32 SizeY = 0;

	/** Row-major, SizeX * SizeY. */
	UPROPERTY()
	TArray<float> Values;

	/** Bilinear value at a local position, clamped. Returns 0 for an empty mask. */
	float Sample(const FVector2D& LocalPosition) const;
};

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapRegion
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Region")
	FMapForgeId Id;

	/** Closed polygon, counter-clockwise. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Region")
	TArray<FVector2D> Polygon;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Region")
	FGameplayTagContainer Tags;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Region")
	int32 AreaLevel = 0;
};

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapPathPoint
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Path")
	FVector2D Pos = FVector2D::ZeroVector;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Path")
	float Width = 0.f;
};

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapPath
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Path")
	FMapForgeId Id;

	/** Road, Trail, River... */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Path")
	FGameplayTag Type;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Path")
	TArray<FMapPathPoint> Points;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Path")
	FMapForgeId FromNode;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Path")
	FMapForgeId ToNode;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Path")
	bool bClosed = false;
};

UENUM(BlueprintType)
enum class EMapFootprintShape : uint8
{
	Circle,
	Polygon
};

/** POI footprint, used for flattening and exclusion. Local to the POI transform. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapFootprint
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|POI")
	EMapFootprintShape Shape = EMapFootprintShape::Circle;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|POI")
	float Radius = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|POI")
	TArray<FVector2D> Polygon;
};

/** What fills a POI. Editable because POI rules author it; in a layout it is output data. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapPOIContent
{
	GENERATED_BODY()

	/** Level Instance / Packed Level source. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI")
	TSoftObjectPtr<UWorld> PrefabLevel;

	/** Blueprint prefab alternative. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI")
	TSoftClassPtr<AActor> PrefabActor;

	/** Clearing dressing, resolved by MapForgePCG. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI")
	TSoftObjectPtr<UObject> PCGGraph;

	/** Or resolved via the Theme by tag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|POI")
	FGameplayTag ThemeKey;
};

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapPOI
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|POI")
	FMapForgeId Id;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|POI")
	FGameplayTag Type;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|POI")
	FTransform Transform;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|POI")
	FMapFootprint Footprint;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|POI")
	FMapPOIContent Content;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|POI")
	TArray<FMapForgeId> Anchors;

	/** Written by Assign Area Level. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|POI")
	int32 AreaLevel = 0;
};

/** Which slot a portal leads to. The world/session layer resolves the concrete destination instance. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeLink
{
	GENERATED_BODY()

	/** Target node in the World asset (authored or rolled side area). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Portal")
	FName WorldNodeId;

	/** Portal in the target map to arrive at (e.g. "Entry"). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Portal")
	FName TargetPortalKey;
};

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapPortal
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Portal")
	FMapForgeId Id;

	/** Named portal slot of this map ("Entry", "MainExit", "Side0"...). World edges and arrivals refer to it. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Portal")
	FName Key;

	/** Location on the map plane (Z = 0, the heightfield gives the ground). Forward (X) points into the map. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Portal")
	FTransform Transform;

	/** Door, CaveMouth, Stairs... */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Portal")
	FGameplayTag Kind;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Portal")
	FMapForgeLink Link;
};

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapAnchor
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor")
	FMapForgeId Id;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor")
	FGameplayTag Tag;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor")
	FTransform Transform;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor")
	float Radius = 0.f;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor")
	int32 AreaLevel = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor")
	FInstancedStruct Params;
};

/** FMapAnchor::Params of PortalArrival / PlayerStart anchors: the portal they belong to. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgePortalAnchorParams
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor")
	FName PortalKey;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Anchor")
	FMapForgeId PortalId;
};

/**
 * One room of a room-kit dungeon.
 * Room Grammar outputs abstract rooms (role and tree position only); Place Room Modules fills in the module, its transform and the sockets.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapRoomPlacement
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	FMapForgeId Id;

	/** What the room is (a MapForge.Room tag): the module must have this tag. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	FGameplayTag Role;

	/** Index of the room this one hangs off (the abstract graph is a tree rooted at the entry). INDEX_NONE for the root. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	int32 Parent = INDEX_NONE;

	/** Position on the main path (0 = entry), INDEX_NONE for corridors and rooms on branches. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	int32 MainPathIndex = INDEX_NONE;

	/** 0..1 along the main path: of the room itself, or of the main-path room its branch leaves from. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	float Progress = 0.f;

	/** Portal slot this room holds ("Entry", "MainExit", "Side0"...), None if it has none. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	FName PortalKey;

	/** Placed: the module asset (UMapForgeRoomModule). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	FSoftObjectPath Module;

	/** Placed: module space -> layout space (yaw only, Z = 0). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	FTransform Transform;

	/** Placed: module socket indices connected to another room (sorted). Every other socket is capped. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	TArray<int32> UsedSockets;

	/** Placed: the unused socket the room's portal stands in front of (it is capped behind the portal), or INDEX_NONE. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	int32 PortalSocket = INDEX_NONE;
};

/** Two door sockets joined: socket SocketA of room RoomA meets socket SocketB of room RoomB. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapRoomConnection
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	int32 RoomA = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	int32 SocketA = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	int32 RoomB = INDEX_NONE;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	int32 SocketB = INDEX_NONE;
};

/**
 * Dungeon room-kit placement: nodes are room placements, edges are connected door sockets.
 * Abstract (from Room Grammar) until Place Room Modules sets Kit, the modules and the transforms.
 * Rooms are in tree order: a room's Parent always comes before it.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapRoomGraph
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	TArray<FMapRoomPlacement> Rooms;

	/** Abstract graph: parent -> child with sockets INDEX_NONE. Placed: the joined sockets. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	TArray<FMapRoomConnection> Connections;

	/** Placed: the room kit (UMapForgeRoomKit) the modules came from; the Room Kit realizer reads its caps. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	FSoftObjectPath Kit;

	/** Statistics of the placement search (candidates tried, steps undone). Not part of the layout hash. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	int32 PlacementSteps = 0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Rooms")
	int32 PlacementBacktracks = 0;

	bool IsEmpty() const { return Rooms.IsEmpty(); }
	bool IsPlaced() const { return !Rooms.IsEmpty() && Kit.IsValid(); }
};

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapLayout
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	FMapLayoutHeader Header;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	FMapHeightField HeightField;

	/** Sorted by name, names unique. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	TArray<FMapMask> Masks;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	TArray<FMapRegion> Regions;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	TArray<FMapPath> Paths;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	TArray<FMapPOI> POIs;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	TArray<FMapPortal> Portals;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	TArray<FMapAnchor> Anchors;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	FMapRoomGraph Rooms;

	/** Project-specific data. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Layout")
	TArray<FInstancedStruct> Extensions;

	const FMapMask* FindMask(FName Name) const;
};

namespace UE::MapForge
{
	/**
	 * Generated layouts are quantized as the last generation step (before the layout hash): heights to 1 cm, mask values to 1/1024.
	 * Rounding removes float noise that could differ between machines, and quantized values compress losslessly as integers (network layout snapshots).
	 * Scales are powers of two, so a quantized float times the scale is always an exact integer.
	 */
	constexpr double HeightQuantizationScale = 1.0;
	constexpr double MaskQuantizationScale = 1024.0;

	/** Nearest multiple of 1/Scale, as float. Idempotent. */
	inline float QuantizeValue(float Value, double Scale)
	{
		return float(double(FMath::RoundToInt64(double(Value) * Scale)) / Scale);
	}

	/** Quantizes the heightfield and all masks in place. */
	MAPFORGE_API void QuantizeLayout(FMapLayout& Layout);
}
