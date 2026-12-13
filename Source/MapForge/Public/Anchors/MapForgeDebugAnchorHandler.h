#pragma once

#include "CoreMinimal.h"
#include "Anchors/MapForgeAnchorHandler.h"
#include "GameFramework/Actor.h"
#include "MapForgeTypes.h"

#include "MapForgeDebugAnchorHandler.generated.h"

class UMaterialInstanceDynamic;
class USphereComponent;
class UStaticMeshComponent;
class UTextRenderComponent;

/** Session state the debug marker writes for its anchor. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeDebugMarkerState
{
	GENERATED_BODY()

	UPROPERTY(SaveGame, BlueprintReadOnly, Category = "MapForge|Debug")
	bool bVisited = false;
};

/**
 * A labelled marker for one anchor.
 * Turns green when a player walks into it and remembers that in the instance's session state, so it is still green after leaving the map and coming back (also
 * after the instance was unloaded).
 */
UCLASS(NotPlaceable, NotBlueprintable)
class MAPFORGE_API AMapForgeDebugMarker : public AActor
{
	GENERATED_BODY()

public:
	AMapForgeDebugMarker();

	/** Server: called right after spawning. */
	void InitMarker(FName InWorldNode, const FMapAnchor& Anchor, bool bInVisited, FName InFlagOnVisit);

	/** Server: the session flag a visit sets (None = none). */
	FName GetFlagOnVisit() const { return FlagOnVisit; }

	bool IsVisited() const { return bVisited; }

	/** Server: marks it visited (what walking into it does). */
	void Visit();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UFUNCTION()
	void OnOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor, UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	UFUNCTION()
	void OnRep_Visited();

	void UpdateVisuals();

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Debug")
	TObjectPtr<USphereComponent> Trigger;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Debug")
	TObjectPtr<UStaticMeshComponent> Mesh;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Debug")
	TObjectPtr<UTextRenderComponent> Label;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Material;

	UPROPERTY(ReplicatedUsing = OnRep_Visited)
	bool bVisited = false;

	UPROPERTY(ReplicatedUsing = OnRep_Visited)
	FString LabelText;

	FName WorldNode;
	FMapForgeId AnchorId;
	FName FlagOnVisit;
};

/** Debug anchor handler: spawns an AMapForgeDebugMarker per anchor. Use it in a handler set to test the state overlay. */
UCLASS(EditInlineNew, DefaultToInstanced, CollapseCategories, meta = (DisplayName = "Debug Marker Handler"))
class MAPFORGE_API UMapForgeDebugAnchorHandler : public UObject, public IMapForgeAnchorHandler
{
	GENERATED_BODY()

public:
	/** Also sets this node flag when a marker is visited (e.g. to unlock a link condition). None = no flag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Debug")
	FName FlagOnVisit;

	virtual void SpawnForAnchor_Implementation(const FMapForgeAnchorContext& Context, TArray<AActor*>& OutSpawned) override;
	virtual void TeardownForAnchor_Implementation(const FMapForgeAnchorContext& Context, const TArray<AActor*>& Spawned) override;
};
