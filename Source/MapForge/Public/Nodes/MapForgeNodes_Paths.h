#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Paths.generated.h"

/** Extra routing cost inside regions with a tag. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRegionCost
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cost")
	FGameplayTag Tag;

	/** Added to the cell cost (a flat cell costs BaseCost). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cost", meta = (ClampMin = "0"))
	float Cost = 4.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cost")
	bool bImpassable = false;
};

/** Routing cost from a mask connected to CostMasks. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeMaskCost
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cost")
	FName MaskName;

	/** Cost added per unit of mask value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cost", meta = (ClampMin = "0"))
	float Weight = 10.f;

	/** Cells with a mask value above this are impassable (> 1 = never). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cost")
	float BlockAbove = 2.f;
};

/** Width of a path type. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgePathWidth
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Path", meta = (Categories = "MapForge.Path"))
	FGameplayTag Type;

	/** Full width, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Path", meta = (ClampMin = "10"))
	float Width = 500.f;
};

/**
 * Routes every Graph edge with A* over a cost field (slope, cost masks, region costs, boundary).
 * Wider path types route first; later routes reuse their cells, and the shared stretches are emitted only once.
 * Routes pass beside POIs whose rule has Beside Road set, with a short branch path leading in.
 */
UCLASS(meta = (DisplayName = "Route Paths", MapForgeCategory = "Paths"))
class MAPFORGE_API UMapForgeNode_RoutePaths : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_RoutePaths();

	/** Routing grid spacing, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Route", meta = (ClampMin = "50"))
	float CellSize = 400.f;

	/** Cost of a flat, unremarkable cell. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Route", meta = (ClampMin = "1"))
	float BaseCost = 4.f;

	/** Cost added per unit slope (rise / run). Needs the HeightField input. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Route", meta = (ClampMin = "0"))
	float SlopeWeight = 40.f;

	/** Cells steeper than this (rise / run) are impassable. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Route", meta = (ClampMin = "0"))
	float MaxSlope = 0.9f;

	/** Cells closer than this to the organic boundary cost BoundaryCost extra, cm. Outside the boundary is impassable. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Route", meta = (ClampMin = "0"))
	float BoundaryMargin = 2000.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Route", meta = (ClampMin = "0"))
	float BoundaryCost = 12.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Route")
	TArray<FMapForgeRegionCost> RegionCosts;

	UPROPERTY(EditAnywhere, Category = "MapForge|Route")
	TArray<FMapForgeMaskCost> MaskCosts;

	/** Routes that do not end at a portal keep this distance from it unless there is no other way, cm (0 = off). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Route", meta = (ClampMin = "0"))
	float PortalClearance = 0.f;

	/** Cells used by an earlier route cost this fraction (min 1): routes merge into shared segments. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Route", meta = (ClampMin = "0", ClampMax = "1"))
	float ReuseFactor = 0.3f;

	/** Emit stretches already covered by an earlier route only once. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Route")
	bool bShareSegments = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|Route")
	TArray<FMapForgePathWidth> Widths;

	/** Width of edge types missing from Widths, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Route", meta = (ClampMin = "10"))
	float DefaultWidth = 400.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

UENUM(BlueprintType)
enum class EMapForgeRiverSource : uint8
{
	/** Enters at a random boundary point and heads inland. */
	MapEdge,
	/** Starts at a high point inside the map. */
	HighGround
};

/**
 * Rivers that follow the downhill gradient with meander noise and momentum, avoiding POIs and portals.
 * A river ends where it leaves the boundary, or in a lake where it would have to climb or run back into its own course.
 * Emits a bridge anchor wherever it crosses a road.
 */
UCLASS(meta = (DisplayName = "River", MapForgeCategory = "Paths"))
class MAPFORGE_API UMapForgeNode_River : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_River();

	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "0", ClampMax = "16"))
	int32 Count = 1;

	UPROPERTY(EditAnywhere, Category = "MapForge|River")
	EMapForgeRiverSource Source = EMapForgeRiverSource::MapEdge;

	/** Width at the source, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "50"))
	float Width = 800.f;

	/** Width added by the end of the river, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "0"))
	float WidthGrowth = 600.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "50"))
	float StepLength = 400.f;

	/** How strongly the river keeps its heading (0..1). */
	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "0", ClampMax = "1"))
	float Momentum = 0.85f;

	/** Pull towards the downhill direction. */
	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "0"))
	float DownhillWeight = 0.5f;

	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "0"))
	float MeanderStrength = 0.45f;

	/** cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "100"))
	float MeanderWavelength = 9000.f;

	/** Ends in a lake once the river would climb more than this above the lowest ground it passed, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "0"))
	float MaxClimb = 600.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "100"))
	float LakeRadius = 3000.f;

	/** Rivers shorter than this are rerolled (up to 8 sources), cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "0"))
	float MinLength = 30000.f;

	/** Clearance kept from POI footprints and portals, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|River", meta = (ClampMin = "0"))
	float AvoidMargin = 2500.f;

	/** Path types in the Roads input that get bridges (empty = all). */
	UPROPERTY(EditAnywhere, Category = "MapForge|River")
	FGameplayTagContainer BridgedPathTypes;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Chaikin corner cutting. Endpoints of open paths stay fixed (junctions keep connecting). */
UCLASS(meta = (DisplayName = "Smooth Paths", MapForgeCategory = "Paths"))
class MAPFORGE_API UMapForgeNode_SmoothPaths : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths", meta = (ClampMin = "0", ClampMax = "6"))
	int32 Iterations = 2;

	/** Only these path types (empty = all). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths")
	FGameplayTagContainer Types;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/** Douglas-Peucker simplification. Endpoints stay fixed. */
UCLASS(meta = (DisplayName = "Simplify Paths", MapForgeCategory = "Paths"))
class MAPFORGE_API UMapForgeNode_SimplifyPaths : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Max deviation, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths", meta = (ClampMin = "0"))
	float Tolerance = 150.f;

	/** Only these path types (empty = all). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths")
	FGameplayTagContainer Types;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/**
 * Turns roads that end near another road into proper junctions, and roads that cross into crossroads.
 * Run it after Simplify / Smooth Paths: they move each road on its own, so a branch no longer ends exactly on the road it joins.
 * A branch end within SnapDistance of another road is bent onto it (over BlendLength) and a shared vertex is added to both; crossing roads get a shared vertex
 * at the crossing.
 * Every meeting point becomes a Junction anchor.
 */
UCLASS(meta = (DisplayName = "Path Junctions", MapForgeCategory = "Paths"))
class MAPFORGE_API UMapForgeNode_PathJunctions : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_PathJunctions();

	/** Path types that join each other (others pass through unchanged). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Junctions")
	FGameplayTagContainer Types;

	/** A path end this close to another path joins it, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Junctions", meta = (ClampMin = "0"))
	float SnapDistance = 1200.f;

	/** The last stretch of a joining path bends gradually over this length, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Junctions", meta = (ClampMin = "0"))
	float BlendLength = 2000.f;

	/** Also add junctions where two paths cross. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Junctions")
	bool bSplitCrossings = true;

	/** Meeting points closer than this become one junction, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Junctions", meta = (ClampMin = "0"))
	float MergeDistance = 600.f;

	/** Junction anchor radius = widest meeting path width * this. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Junctions", meta = (ClampMin = "0"))
	float RadiusScale = 1.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Junctions", meta = (Categories = "MapForge.Anchor"))
	FGameplayTag JunctionTag;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/**
 * Roads are routed to POI centres; this stops them just inside each POI's footprint instead, so they lead up to a camp or shrine rather than running through
 * it.
 * Only path ends inside a footprint are cut.
 */
UCLASS(meta = (DisplayName = "Clip Paths To POIs", MapForgeCategory = "Paths"))
class MAPFORGE_API UMapForgeNode_ClipPathsToPOIs : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_ClipPathsToPOIs();

	/** Path types to clip (others pass through unchanged). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths")
	FGameplayTagContainer Types;

	/** How far past the footprint edge a path still reaches into the POI, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths", meta = (ClampMin = "0"))
	float EndInset = 200.f;

	/** POIs with one of these tags keep paths running to their centre. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths")
	FGameplayTagContainer ExcludedPOITypes;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/**
 * Turns portals to face along the path that reaches them, so a road runs straight into a portal instead of meeting it at an angle.
 * Portals without a path keep the direction they were placed with.
 * Run it after the last node that moves paths, and connect its output to the nodes that read a portal's direction (Player Start / Portal Arrival, Layout Output).
 */
UCLASS(meta = (DisplayName = "Align Portals To Paths", MapForgeCategory = "Paths"))
class MAPFORGE_API UMapForgeNode_AlignPortalsToPaths : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_AlignPortalsToPaths();

	/** Path types that turn a portal (others are ignored). Empty = all. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths")
	FGameplayTagContainer Types;

	/** A path reaches a portal if it comes this close to the portal's position, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths", meta = (ClampMin = "0"))
	float MaxDistance = 300.f;

	/** The portal faces the point this far along the path, cm. Larger values ignore small bends right at the portal. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths", meta = (ClampMin = "50"))
	float LookAhead = 600.f;

	/** Portals of these kinds keep the direction they were placed with. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Paths")
	FGameplayTagContainer ExcludedKinds;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
