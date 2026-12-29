#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "World/MapForgeWorldAsset.h"

#include "MapForgePortal.generated.h"

class APawn;
class UMaterialInstanceDynamic;
class UStaticMesh;
class UMapForgeMapType;
class UStaticMeshComponent;
class UTextRenderComponent;

UENUM(BlueprintType)
enum class EMapForgePortalState : uint8
{
	/** Linked and every condition met. */
	Open,
	/** Linked, but a condition is not met. */
	Locked,
	/** No link in the rolled world: leads nowhere. */
	Sealed
};

/**
 * An interactable door/entrance generated from a layout portal.
 * Spawned by the Portals realizer on the server (or standalone) and replicated: its destination and locked/open state come from the server.
 * Players use it with the interact key (UMapForgeTravelComponent::UseNearestPortal); there is no walk-in trigger.
 * Local players in range see a prompt.
 *
 * For an own look, make a Blueprint child, add its components, and set it as the Portals realizer's Portal Class.
 * Show and hide its parts with Hidden In Game: the instance uses the visibility of its content.
 */
UCLASS(Blueprintable)
class MAPFORGE_API AMapForgePortal : public AActor
{
	GENERATED_BODY()

public:
	AMapForgePortal();

	/**
	 * Seconds between using the portal and the player leaving, so an effect (OnPortalUsed) can play first.
	 * The player stands still and cannot be hurt, then disappears and the screen fades out.
	 * The destination already loads meanwhile.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|Portal", meta = (ClampMin = "0", ClampMax = "10", Units = "s"))
	float DepartureDelay = 0.f;

	/** On every machine: the state to show, once when the portal appears and after every change. */
	UFUNCTION(BlueprintImplementableEvent, Category = "MapForge|Portal")
	void OnPortalStateChanged(EMapForgePortalState NewState);

	/** On every machine with the portal: somebody leaves through it now (with a ready check: after everyone accepted). */
	UFUNCTION(BlueprintImplementableEvent, Category = "MapForge|Portal")
	void OnPortalUsed();

	/** Server: shows the use on every machine. */
	UFUNCTION(NetMulticast, Unreliable)
	void MulticastPortalUsed();

	/** Server: sets identity and destination, then the mesh (null = engine placeholder). */
	void InitPortal(FName InWorldNode, FName InPortalKey, const FMapForgeRolledLink* Link, UStaticMesh* Mesh);

	/** Server: reads the destination from the session again, after another world was rolled around this map. */
	void RefreshLink();

	/** Server: re-evaluates the link conditions for display. */
	void RefreshState();

	UFUNCTION(BlueprintPure, Category = "MapForge|Portal")
	FName GetWorldNode() const { return WorldNode; }

	UFUNCTION(BlueprintPure, Category = "MapForge|Portal")
	FName GetPortalKey() const { return PortalKey; }

	UFUNCTION(BlueprintPure, Category = "MapForge|Portal")
	FName GetDestinationNode() const { return DestinationNode; }

	/** The destination as players read it (UMapForgeWorldAsset::DestinationFormat). Empty for a sealed portal. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Portal")
	FText GetDestinationText() const { return DestinationText; }

	/** Map Type of the destination (for pre-warming its assets on clients). */
	const UMapForgeMapType* GetDestinationMapType() const { return DestinationMapType; }

	UFUNCTION(BlueprintPure, Category = "MapForge|Portal")
	EMapForgePortalState GetPortalState() const { return State; }

	UFUNCTION(BlueprintPure, Category = "MapForge|Portal")
	EMapForgeTravelPolicy GetPolicy() const { return Policy; }

	/** Within the use radius of the portal (2D distance plus a height tolerance). */
	UFUNCTION(BlueprintPure, Category = "MapForge|Portal")
	bool IsInUseRange(const APawn* Pawn) const;

	/** Text describing its current state, for the game's prompt UI: the destination and policy, the locked reason, or sealed. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Portal")
	FText GetPromptText() const;

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UFUNCTION()
	void OnRep_State();

	void SetLink(const FMapForgeRolledLink* Link);
	void UpdateVisuals();
	void NotifyStateChanged();

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Portal")
	TObjectPtr<UStaticMeshComponent> Mesh;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Portal")
	TObjectPtr<UTextRenderComponent> Prompt;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> MeshMaterial;

	UPROPERTY(Replicated, VisibleInstanceOnly, Category = "MapForge|Portal")
	FName WorldNode;

	UPROPERTY(Replicated, VisibleInstanceOnly, Category = "MapForge|Portal")
	FName PortalKey;

	UPROPERTY(Replicated, VisibleInstanceOnly, Category = "MapForge|Portal")
	FName DestinationNode;

	UPROPERTY(Replicated, VisibleInstanceOnly, Category = "MapForge|Portal")
	FText DestinationText;

	UPROPERTY(Replicated)
	TObjectPtr<UMapForgeMapType> DestinationMapType;

	UPROPERTY(Replicated, VisibleInstanceOnly, Category = "MapForge|Portal")
	EMapForgeTravelPolicy Policy = EMapForgeTravelPolicy::Solo;

	UPROPERTY(ReplicatedUsing = OnRep_State, VisibleInstanceOnly, Category = "MapForge|Portal")
	EMapForgePortalState State = EMapForgePortalState::Sealed;

	UPROPERTY(ReplicatedUsing = OnRep_State, VisibleInstanceOnly, Category = "MapForge|Portal")
	FString LockedReason;

	/** The state OnPortalStateChanged last reported; not set before BeginPlay. */
	TOptional<EMapForgePortalState> NotifiedState;

	/** Replicated so clients show the theme mesh. */
	UPROPERTY(ReplicatedUsing = OnRep_State)
	TObjectPtr<UStaticMesh> PortalMesh;
};
