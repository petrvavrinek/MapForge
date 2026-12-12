#pragma once

#include "CoreMinimal.h"
#include "Debug/MapForgeOverlay.h"
#include "MapForgeSubsystem.h"

class AMapForgeInstance;
class APlayerController;

/**
 * What MapForge knows about one player, for runtime debugging (the "MapForge" Gameplay Debugger category).
 * Built on the machine that calls MakePlayerReport: the server's view on the server, the local copies' view on a client.
 */
struct MAPFORGE_API FMapForgePlayerDebugReport
{
	FString PlayerName;
	bool bHasPawn = false;
	FVector PawnLocation = FVector::ZeroVector;

	/** The player's instance (None when outside every instance). */
	FName Node;
	bool bHasInfo = false;
	FMapForgeInstanceInfo Info;
	FString MapTypeName;
	uint64 LayoutHash = 0;
	uint64 CollisionHash = 0;

	/** Realization phase and progress, e.g. "Applying 3/9 (Prefabs)" or "Done in 812 ms, 41 frames". */
	FString Realization;
	/** FMapForgeRealizationStats::ToLines of the instance. */
	TArray<FString> RealizerLines;
	/** "ready", "building" or empty (no NavMesh realizer). */
	FString NavMesh;

	/** Region under the pawn. */
	bool bInRegion = false;
	FMapForgeId RegionId;
	FString RegionTags;
	int32 RegionAreaLevel = 0;
	/** The region's outline in world space, on the terrain. */
	TArray<FVector> RegionOutline;

	/** Nearest portal of the layout to the pawn. */
	bool bHasPortal = false;
	FName PortalKey;
	FVector PortalLocation = FVector::ZeroVector;
	double PortalDistance = 0.0;
	/** "-> Node.Portal", or "sealed" without a link. */
	FString PortalLink;
	bool bPortalLocked = false;
	FString PortalLockReason;

	/** UMapForgeTravelComponent::GetDebugString, or empty. */
	FString Travel;

	/** Lines for a text display (no colour markup). */
	TArray<FString> ToLines() const;
};

namespace UE::MapForge::Debug
{
	/** Builds the report of Player from what this machine knows. */
	MAPFORGE_API FMapForgePlayerDebugReport MakePlayerReport(const UMapForgeSubsystem& Subsystem, const APlayerController& Player);

	/** MapForge.Debug.Overlay. */
	MAPFORGE_API bool IsOverlayEnabled();

	/** Overlay options from the MapForge.Debug.Overlay.* console variables. */
	MAPFORGE_API FMapForgeOverlayOptions GetOverlayOptions();

	/** Labels of the runtime overlay farther than this from the camera are not drawn, cm. */
	MAPFORGE_API float GetLabelDistance();

	/** The instance's layout bounds in world space (terrain height range), or an invalid box. */
	MAPFORGE_API FBox GetInstanceWorldBox(const AMapForgeInstance& Instance);
}
