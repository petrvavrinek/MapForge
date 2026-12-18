#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"

#include "MapForgeSettings.generated.h"

class UUserWidget;

/** Project Settings > Plugins > MapForge: runtime sessions, slots and travel. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "MapForge"))
class MAPFORGE_API UMapForgeSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	static const UMapForgeSettings& Get() { return *GetDefault<UMapForgeSettings>(); }

	virtual FName GetCategoryName() const override { return TEXT("Plugins"); }

	/** Distance between instance slots, cm (default 20 km). Content of one instance must stay inside half of it. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Slots", meta = (ClampMin = "100000"))
	double SlotSpacing = 2000000.0;

	/** Slots per grid row. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Slots", meta = (ClampMin = "1", ClampMax = "64"))
	int32 SlotGridWidth = 4;

	/**
	 * Most instances alive at once (Generating, Active or Dormant).
	 * When full, the least recently used Dormant instance is unloaded; if none is Dormant, travel to a new instance is refused.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Slots", meta = (ClampMin = "1", ClampMax = "64"))
	int32 MaxLiveInstances = 4;

	/** How long an instance nobody is in stays loaded, seconds. Re-entering a Dormant instance is instant. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Lifecycle", meta = (ClampMin = "0"))
	float DormantTimeoutSeconds = 60.f;

	/** Game-thread milliseconds per frame for realizing instances at runtime. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Lifecycle", meta = (ClampMin = "0"))
	float RealizeBudgetMilliseconds = 12.f;

	/** Shown while travelling. Empty = a plain black screen with "Loading...". */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Travel")
	TSoftClassPtr<UUserWidget> LoadingScreenWidget;

	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Travel", meta = (ClampMin = "0"))
	float FadeSeconds = 0.35f;

	/** A travel whose destination is not ready by then is cancelled and the player stays where they were. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Travel", meta = (ClampMin = "1"))
	float TravelTimeoutSeconds = 30.f;

	/** How close a pawn must be to use a portal, cm. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Travel", meta = (ClampMin = "50"))
	float PortalUseRadius = 400.f;

	/**
	 * Portals show their state (destination, locked reason, sealed) as world text to local players in range.
	 * Off by default: games show their own prompt (AMapForgePortal::GetPromptText, UMapForgeTravelComponent::FindNearestPortalInRange).
	 */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Travel")
	bool bShowPortalPrompts = false;

	/** Seconds players have to answer a ready check (ReadyCheck travel policy) before it is cancelled. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Travel", meta = (ClampMin = "1"))
	float ReadyCheckTimeoutSeconds = 30.f;

	/**
	 * A local player this close to a portal starts loading the destination Map Type's theme assets (pre-warming), so the realization after the travel does not
	 * wait for them, cm. 0 = off.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Travel", meta = (ClampMin = "0"))
	float PrewarmRadius = 3000.f;

	/** Layout snapshots (hash mismatch fallback) are sent in reliable chunks of this many bytes... */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Network", meta = (ClampMin = "1024", ClampMax = "65536"))
	int32 SnapshotChunkBytes = 16384;

	/**
	 * ...with at most this many chunks not yet acknowledged by the client (the next chunk goes out only after an earlier one is acknowledged), so the reliable
	 * buffer never overflows.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Network", meta = (ClampMin = "1", ClampMax = "64"))
	int32 SnapshotChunksInFlight = 4;

	/** Client copies of instances the local player left are destroyed after this many seconds (and over MaxLiveInstances). */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Network", meta = (ClampMin = "0"))
	float ClientCopyTimeoutSeconds = 60.f;

	/**
	 * The NavMesh realizer also builds navigation on clients (e.g. for click-to-move pathing).
	 * Off by default: Mass enemy navigation runs on the server, and clients save the build time and memory.
	 * Clients also need Navigation System > Allow Client Side Navigation.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Navigation")
	bool bBuildNavMeshOnClients = false;

	/**
	 * Makes the textures of UMapForgeMinimapSubsystem: a picture of the map the local player is in, and its fog of war.
	 * Off by default: they cost memory and the game has to draw them.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Minimap")
	bool bEnableMinimap = false;

	/** Size of one pixel of the map picture, cm. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Minimap", meta = (ClampMin = "10"))
	float MinimapCellSize = 50.f;

	/** Most pixels on one side of the map picture. Larger maps get larger pixels. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Minimap", meta = (ClampMin = "64", ClampMax = "4096"))
	int32 MinimapMaxSize = 1024;

	/** Size of one fog cell, cm. Never smaller than a pixel of the map picture. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Minimap", meta = (ClampMin = "10"))
	float MinimapFogCellSize = 100.f;

	/** How far the player uncovers the map, cm. Walls block the view. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Minimap", meta = (ClampMin = "100"))
	float MinimapViewRadius = 2000.f;

	/** Seconds in which the fog opens and closes. */
	UPROPERTY(Config, EditAnywhere, Category = "MapForge|Minimap", meta = (ClampMin = "0"))
	float MinimapFogFadeSeconds = 0.5f;
};
