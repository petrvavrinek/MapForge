#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MapForgeTypes.h"
#include "Minimap/MapForgeMinimap.h"
#include "Subsystems/WorldSubsystem.h"
#include "Tasks/Task.h"

#include "MapForgeMinimapSubsystem.generated.h"

class AMapForgeInstance;
class APawn;
class APlayerController;
class APlayerState;
class UMapForgeMinimapMarkerComponent;
class UMaterialInstanceDynamic;
class UTexture2D;

/** Something on the shown map. It has no look: the game decides which tags it shows, and how. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeMinimapMarker
{
	GENERATED_BODY()

	/** The kind of a portal, the type of a POI, the tag of an anchor, or UMapForgeMinimapMarkerComponent::MarkerTag. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Minimap")
	FGameplayTag Tag;

	/** Id in the layout, for UMapForgeSubsystem::GetElementState. Invalid for actors. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Minimap")
	FMapForgeId Id;

	/** The actor of a marker component, or null. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Minimap")
	TObjectPtr<AActor> Actor;

	/** Map position, see UMapForgeMinimapSubsystem::WorldToMap. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Minimap")
	FVector2D Position = FVector2D::ZeroVector;

	/** Nothing left to do there, see AMapForgeInstance::SetElementDone. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Minimap")
	bool bDone = false;
};

/**
 * Data for a minimap of the map the local player is in: a texture of the layout, one of its ground colours and one of its fog of war,
 * and the markers the player may see.
 * It has no look and no widget; the game draws the textures with its own material (SetMaterialParameters).
 * Off until Project Settings > Plugins > MapForge > Enable Minimap is set.
 *
 * The fog belongs to the first local player of this machine and is kept for every map of the session.
 * Session saves contain the fog of the machine that saves (the host); remote clients keep theirs only while they are connected.
 */
UCLASS()
class MAPFORGE_API UMapForgeMinimapSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override;
	virtual TStatId GetStatId() const override;

	UFUNCTION(BlueprintPure, Category = "MapForge|Minimap")
	bool HasMap() const { return MapTexture != nullptr; }

	/** World node of the shown map, or None. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Minimap")
	FName GetMapNode() const { return HasMap() ? MapNode : NAME_None; }

	/** Channels: see FMapForgeMinimapImage. Linear, not sRGB. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Minimap")
	UTexture2D* GetMapTexture() const { return MapTexture; }

	/** The theme's colours of the regions, see FMapForgeMinimapGround. sRGB. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Minimap")
	UTexture2D* GetGroundTexture() const { return GroundTexture; }

	/** Red: explored. Green: visible now. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Minimap")
	UTexture2D* GetFogTexture() const { return FogTexture; }

	/** Instance of the shown map, or null. */
	AMapForgeInstance* GetMapInstance() const { return HasMap() ? MapInstance.Get() : nullptr; }

	/** World location to map position: layout coordinates, cm. X is world X, Y is world Y. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Minimap")
	FVector2D WorldToMap(const FVector& WorldLocation) const;

	UFUNCTION(BlueprintPure, Category = "MapForge|Minimap")
	bool IsExplored(const FVector& WorldLocation) const;

	/**
	 * While paused, the player uncovers nothing and sees nothing now; what was explored stays shown.
	 * For a player who only watches, such as a dead one. Applies to this machine and is not saved.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Minimap")
	void SetExplorationPaused(bool bPaused) { bExplorationPaused = bPaused; }

	UFUNCTION(BlueprintPure, Category = "MapForge|Minimap")
	bool IsExplorationPaused() const { return bExplorationPaused; }

	/**
	 * What the player may see on the shown map: its explored portals, POIs and anchors (also those of prefabs), and actors with a marker component.
	 * Most anchors mean nothing to a player, so show only the tags you have a symbol for.
	 */
	UFUNCTION(BlueprintPure, Category = "MapForge|Minimap")
	TArray<FMapForgeMinimapMarker> GetMarkers() const;

	/**
	 * Map position of every other player in the shown map.
	 * Exact for pawns this machine knows. For those too far away to be replicated it is refreshed about once a second.
	 */
	UFUNCTION(BlueprintPure, Category = "MapForge|Minimap")
	TMap<APlayerState*, FVector2D> GetOtherPlayers() const;

	/**
	 * Sets the texture parameters MapTexture, GroundTexture and FogTexture and the vector parameters MapTransform, GroundTransform and FogTransform.
	 * The transforms turn a map position into a texture coordinate: UV = Position * Transform.zw + Transform.xy.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Minimap")
	void SetMaterialParameters(UMaterialInstanceDynamic* Material) const;

	/** Another map is shown, or none. */
	DECLARE_MULTICAST_DELEGATE(FOnMapChanged);
	FOnMapChanged OnMapChanged;

	/** Called by marker components. */
	void RegisterMarker(UMapForgeMinimapMarkerComponent& Marker);
	void UnregisterMarker(UMapForgeMinimapMarkerComponent& Marker);

	// Saving (called by UMapForgeSubsystem)

	void ExportExploration(TArray<FMapForgeSavedExploration>& Out) const;
	void ImportExploration(const TArray<FMapForgeSavedExploration>& Saved);

	/** Forgets everything explored. */
	void ResetExploration();

	/** Forgets everything explored except in these world nodes. */
	void KeepExploration(TConstArrayView<FName> WorldNodes);

private:
	/** The realized map the player is in, or null. */
	AMapForgeInstance* FindPlayerMap(const APlayerController& Player, FName& OutNode) const;

	/** The server's instance actor of the shown map, which carries its replicated data. On a client that is not MapInstance, its own copy. */
	const AMapForgeInstance* GetServerInstance() const;

	void ShowMap(AMapForgeInstance* Instance, FName Node);
	void CloseMap();
	void FinishMap();
	void StoreExploration();
	void UploadFog(const FIntRect& Rect) const;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> MapTexture;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> GroundTexture;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> FogTexture;

	TWeakObjectPtr<AMapForgeInstance> MapInstance;
	mutable TWeakObjectPtr<const AMapForgeInstance> ServerInstance;
	FName MapNode;
	uint64 MapLayoutHash = 0;

	struct FPictures
	{
		FMapForgeMinimapImage Image;
		FMapForgeMinimapGround Ground;
	};
	/** Set while the pictures of a new map are being made. */
	UE::Tasks::TTask<FPictures> BuildTask;

	FMapForgeMinimapImage Image;
	FMapForgeGrid GroundGrid;
	FMapForgeMinimapFog Fog;

	/** Everything in the layout of the shown map, explored or not. */
	TArray<FMapForgeMinimapMarker> LayoutMarkers;
	TArray<TWeakObjectPtr<UMapForgeMinimapMarkerComponent>> ActorMarkers;
	TOptional<FVector2D> LastLook;

	/** Every other map of the session that was visited. */
	TMap<FName, FMapForgeSavedExploration> Explorations;

	bool bExplorationPaused = false;
};
