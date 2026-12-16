#pragma once

#include "CoreMinimal.h"
#include "Layout/MapForgeLayout.h"

#include "MapForgeDataTypes.generated.h"

/** Types of data that flow along graph pins. */
UENUM(BlueprintType)
enum class EMapForgeDataType : uint8
{
	None,
	/** Bounds + organic boundary outline. */
	Domain,
	/** Weighted 2D points with tags. */
	Points,
	/** Polygons with tags. */
	Regions,
	/** Abstract connectivity: nodes (POIs/portals) + edges. */
	Graph,
	/** Splines with width + type tag. */
	Paths,
	/** Chunked heights. */
	HeightField,
	/** Named scalar raster. */
	Mask,
	POIs,
	Portals,
	Anchors,
	/** Dungeon room-kit placement. */
	RoomGraph,
	/** The final aggregate. */
	Layout,
	/** A setting's value (value pins), known before generation starts. The type is in FMapForgePinDesc::ValueType. */
	Value UMETA(Hidden)
};

namespace UE::MapForge
{
	MAPFORGE_API FString DataTypeToString(EMapForgeDataType Type);
}

/**
 * Base of all pin data.
 * Pin data is immutable once a node has output it: it is shared between consumers as TSharedRef<const T>.
 * A node that "modifies" data copies it and outputs a new version.
 */
struct MAPFORGE_API FMapForgePinData
{
	virtual ~FMapForgePinData() = default;
	virtual EMapForgeDataType GetType() const = 0;
};

#define MAPFORGE_PIN_DATA_TYPE(TypeName) \
	static constexpr EMapForgeDataType StaticType = EMapForgeDataType::TypeName; \
	virtual EMapForgeDataType GetType() const override { return StaticType; }

struct FMapForgeGrid;

struct MAPFORGE_API FMapForgeDomainData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(Domain)

	FBox2D Bounds = FBox2D(ForceInit);
	/** Closed organic outline. Empty = the Bounds rectangle. */
	TArray<FVector2D> Boundary;

	/**
	 * Caves (Cave Chambers / Tunnels): signed distance to the cave walls, cm.
	 * Negative = open floor, positive = solid rock.
	 * Empty (no values) = no walls.
	 * Nodes that test IsInside / GetClearance / RasterizeInside respect it, so the outdoor nodes (portals, POIs, anchors, reachability) work unchanged inside a
	 * cave.
	 */
	FMapMask WallSDF;

	bool HasWalls() const { return WallSDF.SizeX > 0 && WallSDF.SizeY > 0 && WallSDF.Values.Num() == WallSDF.SizeX * WallSDF.SizeY; }

	/** Inside the bounds and the organic boundary, and not in rock. */
	bool IsInside(const FVector2D& Point) const;

	/**
	 * Distance from Point to the nearest edge of the playable area: the organic boundary or a cave wall, cm. 0 outside.
	 * UE_BIG_NUMBER inside a domain that has neither (the bounds rectangle is not an edge here, as before caves).
	 */
	double GetClearance(const FVector2D& Point) const;

	/** Distance to the nearest cave wall, cm (negative inside rock). UE_BIG_NUMBER without walls. */
	double GetWallDistance(const FVector2D& Point) const;

	/** Direction away from the nearest wall (unit, the negative SDF gradient). Zero without walls or on a plateau. */
	FVector2D GetWallNormal(const FVector2D& Point) const;

	/** Area of the playable floor, cm²: boundary (or bounds) area, minus rock. */
	double GetPlayableArea() const;

	/** Sets Values[i] = 1 for every grid sample inside (see IsInside), 0 elsewhere. Resizes Values to Grid.Num(). */
	void RasterizeInside(const FMapForgeGrid& Grid, TArray<uint8>& Values) const;
};

namespace UE::MapForge
{
	/** Name of the cave wall SDF mask (Cave Chambers / Tunnels output it; the Cave Walls realizer reads it). */
	MAPFORGE_API extern const FName WallSDFMaskName;
}

struct FMapForgePoint
{
	FVector2D Position = FVector2D::ZeroVector;
	float Weight = 1.f;
	FGameplayTagContainer Tags;
};

struct MAPFORGE_API FMapForgePointsData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(Points)

	TArray<FMapForgePoint> Points;
};

struct MAPFORGE_API FMapForgeRegionsData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(Regions)

	TArray<FMapRegion> Regions;
};

/** Keeps through roads beside a POI instead of running them through it. */
struct FMapForgeRoadside
{
	bool bBesideRoad = false;
	/** Gap between the footprint and the edge of a passing road, cm. */
	float GapMin = 0.f;
	float GapMax = 0.f;
};

struct MAPFORGE_API FMapForgeGraphData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(Graph)

	struct FNode
	{
		/** Id of the POI/portal this node stands for. */
		FMapForgeId Id;
		FVector2D Position = FVector2D::ZeroVector;
		/** Footprint radius (POIs) or pad radius (portals), cm. */
		float Radius = 0.f;
		bool bIsPortal = false;
		/** Portal slot key, None for POIs. */
		FName PortalKey;
		/** Where through roads pass this POI (see FMapForgePOIRule::bBesideRoad). */
		FMapForgeRoadside Roadside;
		/** Type of the short path that leads from a passing road to the POI. */
		FGameplayTag SpurType;
	};

	struct FEdge
	{
		FMapForgeId From;
		FMapForgeId To;
		/** Path type the edge should become (e.g. MapForge.Path.Road for the main route). */
		FGameplayTag Type;
	};

	const FNode* FindNode(const FMapForgeId& Id) const { return Nodes.FindByPredicate([&Id](const FNode& N) { return N.Id == Id; }); }

	TArray<FNode> Nodes;
	TArray<FEdge> Edges;
};

struct MAPFORGE_API FMapForgePathsData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(Paths)

	TArray<FMapPath> Paths;
};

struct MAPFORGE_API FMapForgeHeightFieldData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(HeightField)

	FMapHeightField HeightField;
};

struct MAPFORGE_API FMapForgeMaskData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(Mask)

	FMapMask Mask;
};

/** An anchor declared by a POI rule, placed relative to each POI of that rule by the POI Anchors node. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgePOIAnchorSpec
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Anchor", meta = (Categories = "MapForge.Anchor"))
	FGameplayTag Tag;

	/** Offset in the POI's local frame, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Anchor")
	FVector2D LocalOffset = FVector2D::ZeroVector;

	/** Anchor radius, cm. Negative = the POI footprint radius. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Anchor")
	float Radius = -1.f;
};

struct MAPFORGE_API FMapForgePOIsData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(POIs)

	TArray<FMapPOI> POIs;

	/** Anchors declared by the POI rules, parallel to POIs (or empty). Consumed by POI Anchors. */
	TArray<TArray<FMapForgePOIAnchorSpec>> PendingAnchors;

	/** Road placement declared by the POI rules, parallel to POIs (or empty). Read by Connect. */
	TArray<FMapForgeRoadside> Roadsides;
};

struct MAPFORGE_API FMapForgePortalsData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(Portals)

	TArray<FMapPortal> Portals;
};

struct MAPFORGE_API FMapForgeAnchorsData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(Anchors)

	TArray<FMapAnchor> Anchors;
};

struct MAPFORGE_API FMapForgeRoomGraphData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(RoomGraph)

	FMapRoomGraph RoomGraph;
};

struct MAPFORGE_API FMapForgeLayoutData final : FMapForgePinData
{
	MAPFORGE_PIN_DATA_TYPE(Layout)

	FMapLayout Layout;
};
