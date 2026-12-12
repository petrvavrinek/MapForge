#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Cave.generated.h"

/**
 * Organic caves.
 * The cave lives in the Domain: Cave Chambers and Tunnels output a Domain whose WallSDF marks solid rock, so the outdoor nodes downstream (Place Portals /
 * POIs, Scatter Anchors, Require Reachable, Player Start...) keep everything on the open floor without knowing about caves.
 * The same SDF goes out as the WallSDF mask, which the Cave Walls realizer extrudes into walls.
 */

/**
 * Cave chambers: a blob of metaballs around each point (a core ball plus a few lobes), warped by noise and smoothed by a cellular-automaton pass, become open
 * floor; everything else is solid rock.
 * Outputs the Domain with these walls, the WallSDF mask (signed distance to the walls, cm, negative = open) and one region per chamber (its Voronoi cell, so
 * the regions still cover the whole map).
 * Chambers are not connected to each other yet: Tunnels does that.
 */
UCLASS(meta = (DisplayName = "Cave Chambers", MapForgeCategory = "Dungeon"))
class MAPFORGE_API UMapForgeNode_CaveChambers : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_CaveChambers();

	/** Resolution of the wall SDF, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cave", meta = (ClampMin = "25"))
	float CellSize = 100.f;

	/** Radius of a chamber's core ball, cm (rolled per chamber). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cave", meta = (ClampMin = "100"))
	float RadiusMin = 1100.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Cave", meta = (ClampMin = "100"))
	float RadiusMax = 1900.f;

	/** Extra balls around the core that make the outline lumpy. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cave", meta = (ClampMin = "0", ClampMax = "12"))
	int32 LobesMin = 2;

	UPROPERTY(EditAnywhere, Category = "MapForge|Cave", meta = (ClampMin = "0", ClampMax = "12"))
	int32 LobesMax = 4;

	/** Relative noise on the metaball field (0 = smooth blobs). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cave", meta = (ClampMin = "0", ClampMax = "1"))
	float NoiseAmount = 0.35f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Cave", meta = (ClampMin = "100"))
	float NoiseWavelength = 1600.f;

	/** Cellular-automaton passes (majority of the 3 x 3 neighbourhood) that remove jaggies and specks. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cave", meta = (ClampMin = "0", ClampMax = "8"))
	int32 SmoothingPasses = 3;

	/** Solid rock kept between the cave and the map edge (bounds or organic boundary), cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cave", meta = (ClampMin = "0"))
	float EdgeMargin = 1500.f;

	/** Tags of the chamber regions. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cave")
	FGameplayTagContainer ChamberTags;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/**
 * Tunnels: routes every Graph edge (Connect) through the rock with A* (open floor is cheap, rock costs more, noise makes the route wander) and carves it into
 * the wall SDF with a width that varies along the tunnel.
 * Afterwards every pocket of
 * open floor that is still cut off (a chamber no edge passes through) gets a dead-end tunnel to the rest of the cave;
 * pockets smaller than MinPocketArea are filled with rock instead.
 * Outputs the carved Domain, the tunnels as paths and the final WallSDF mask.
 */
UCLASS(meta = (DisplayName = "Tunnels", MapForgeCategory = "Dungeon"))
class MAPFORGE_API UMapForgeNode_Tunnels : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_Tunnels();

	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (Categories = "MapForge.Path"))
	FGameplayTag PathType;

	/** Full tunnel width, cm (varies between min and max along the tunnel). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (ClampMin = "100"))
	float WidthMin = 380.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (ClampMin = "100"))
	float WidthMax = 700.f;

	/** Length over which the width swings once, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (ClampMin = "100"))
	float WidthWavelength = 2500.f;

	/** Routing grid spacing, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (ClampMin = "50"))
	float RouteCellSize = 200.f;

	/** Extra routing cost of rock cells relative to open floor (1). Higher = tunnels reuse chambers and other tunnels more. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (ClampMin = "0"))
	float RockCost = 5.f;

	/** Noise added to the rock cost (makes tunnels wander). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (ClampMin = "0"))
	float WanderCost = 6.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (ClampMin = "100"))
	float WanderWavelength = 3000.f;

	/** Corner-cutting passes on the routed centreline. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (ClampMin = "0", ClampMax = "6"))
	int32 SmoothingPasses = 3;

	/** Solid rock kept along the map edge, cm (tunnels never route closer). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (ClampMin = "0"))
	float EdgeMargin = 1000.f;

	/** Connect cut-off pockets of open floor to the rest of the cave with dead-end tunnels. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels")
	bool bConnectPockets = true;

	/** Pockets smaller than this are filled with rock instead of connected, m². */
	UPROPERTY(EditAnywhere, Category = "MapForge|Tunnels", meta = (ClampMin = "0"))
	float MinPocketArea = 40.f;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};

/**
 * Light anchors for caves: spots on the open floor a short distance from the walls (torches, glowing crystals), spaced evenly through chambers and tunnels,
 * plus one next to each portal.
 * The Anchor Lights realizer turns them into lights.
 */
UCLASS(meta = (DisplayName = "Cave Light Anchors", MapForgeCategory = "Dungeon"))
class MAPFORGE_API UMapForgeNode_CaveLightAnchors : public UMapForgeNode
{
	GENERATED_BODY()

public:
	UMapForgeNode_CaveLightAnchors();

	UPROPERTY(EditAnywhere, Category = "MapForge|Lights", meta = (Categories = "MapForge.Anchor"))
	FGameplayTag Tag;

	/** Distance between lights, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Lights", meta = (ClampMin = "100"))
	float Spacing = 1600.f;

	/** Lights stand this far from the wall, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Lights", meta = (ClampMin = "0"))
	float WallDistanceMin = 60.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Lights", meta = (ClampMin = "0"))
	float WallDistanceMax = 180.f;

	/** Anchor radius: the light's reach, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Lights", meta = (ClampMin = "0"))
	float LightRadius = 1400.f;

	/** One light next to each portal (Portals input). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Lights")
	bool bLightPortals = true;

	/** Keeps lights out of POI footprints (POIs input), cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Lights", meta = (ClampMin = "0"))
	float MinDistanceFromPOIs = 200.f;

	/** Safety cap. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Lights", meta = (ClampMin = "0"))
	int32 MaxLights = 128;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
