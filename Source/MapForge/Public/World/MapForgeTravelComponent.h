#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/NetSerialization.h"
#include "World/MapForgeNetTypes.h"

#include "MapForgeTravelComponent.generated.h"

class AMapForgeInstance;
class AMapForgePortal;
class APawn;
class APlayerController;
class UUserWidget;

/**
 * Lives on every player controller of a MapForge session (added by UMapForgeSubsystem).
 * Handles the travel of its player:
 *
 *   use portal -> server validates -> pawn frozen, destination kept alive -> portal's departure delay -> pawn hidden, fade out + loading screen ->
 *   destination generated/realized -> teleport to the arrival anchor -> fade in.
 *
 * Remote clients: ServerUsePortal -> ClientBeginTravel(instance inputs) -> the client generates and realizes its own copy in parallel with the server ->
 * ServerReady(layout hash, collision hash) -> on a layout mismatch the server streams a compressed layout snapshot (throttled chunks) and the client realizes
 * that -> ClientEndTravel(arrival).
 * Meanwhile the frozen pawn waits at the arrival point on the server, so the destination's actors become relevant.
 *
 * MapForge binds no input and shows no UI: the game calls UseNearestPortal (or FindNearestPortalInRange + UsePortal) from its own interact input, answers ready
 * checks with AnswerReadyCheck, and shows OnTravelMessage and OnReadyCheckPrompt its own way.
 */
UCLASS(ClassGroup = (MapForge), meta = (BlueprintSpawnableComponent))
class MAPFORGE_API UMapForgeTravelComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UMapForgeTravelComponent();

	/** Local player: uses the nearest portal in range. Returns false if there is none. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Travel")
	bool UseNearestPortal();

	/** Local player: asks the server to use Portal. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Travel")
	void UsePortal(AMapForgePortal* Portal);

	/** Nearest portal the local pawn is in range of, or null. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Travel")
	AMapForgePortal* FindNearestPortalInRange() const;

	/**
	 * Server: starts travelling to ArrivalPortal of WorldNode (None = the node's PlayerStart anchors, ArrivalIndex picks one).
	 * DepartureDelay: seconds the frozen pawn stays visible before the screen fades out (a portal effect plays).
	 * Returns false if already travelling.
	 */
	bool StartTravel(FName WorldNode, FName ArrivalPortal, int32 ArrivalIndex, float DepartureDelay = 0.f);

	/**
	 * Server: starts travelling to WorldNode, arriving with the pawn at LocalLocation and LocalYaw (relative to the instance actor), e.g. a loaded save.
	 * Arrives at the node's PlayerStart anchors (ArrivalIndex picks one) instead if the node's layout changed since the save.
	 * Returns false if already travelling.
	 */
	bool StartTravelToLocation(FName WorldNode, const FVector& LocalLocation, float LocalYaw, int32 ArrivalIndex);

	UFUNCTION(BlueprintPure, Category = "MapForge|Travel")
	bool IsTravelling() const { return bTravelling; }

	/** Destination while travelling, else None. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Travel")
	FName GetTravelDestination() const { return bTravelling ? Destination : NAME_None; }

	/** Broadcast on the server when a travel ends: arrived (true) or cancelled/failed (false, with a reason). */
	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnTravelFinished, UMapForgeTravelComponent* /*Component*/, bool /*bArrived*/, const FString& /*Reason*/);
	FOnTravelFinished OnTravelFinished;

	/** Local player: answers the running ready check. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Travel")
	void AnswerReadyCheck(bool bAccept);

	UFUNCTION(BlueprintPure, Category = "MapForge|Travel")
	bool IsReadyCheckPending() const { return bReadyCheckPending; }

	/** One line on the travel state of this machine's side, for debugging (Gameplay Debugger, MapForge category). */
	FString GetDebugString() const;

	/** Broadcast on the owning client when a ready check asks it (prompt, seconds to answer). Answer with AnswerReadyCheck. */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnReadyCheck, const FText& /*Prompt*/, float /*TimeoutSeconds*/);
	FOnReadyCheck OnReadyCheckPrompt;

	// --- RPCs -------------------------------------------------------------------------------------------------------

	/** PawnLocation and InTravelId: see ServerSyncPawnLocation. */
	UFUNCTION(Server, Reliable)
	void ServerUsePortal(AMapForgePortal* Portal, FVector_NetQuantize PawnLocation, int32 InTravelId);

	/**
	 * Owning client of a pawn whose movement does not replicate to the server (DefaultPawn / FloatingPawnMovement, any movement without network prediction):
	 * where the pawn is, so the server's copy follows it (portal range, anchor overlaps, instance relevancy).
	 * Ignored while travelling and when InTravelId is not the current travel (a stale position from before the last arrival).
	 */
	UFUNCTION(Server, Unreliable)
	void ServerSyncPawnLocation(FVector_NetQuantize PawnLocation, float Yaw, int32 InTravelId);

	UFUNCTION(Server, Reliable)
	void ServerAnswerReadyCheck(bool bAccept);

	/** The client got ClientBeginTravel (the server resends it until then: a just-joined client may miss the first). */
	UFUNCTION(Server, Reliable)
	void ServerAckBeginTravel(int32 InTravelId);

	/** The client's copy of the destination is realized and its screen is black. */
	UFUNCTION(Server, Reliable)
	void ServerReady(int32 InTravelId, uint64 LayoutHash, uint64 CollisionHash);

	/** The client received one snapshot chunk: the server may send the next. */
	UFUNCTION(Server, Reliable)
	void ServerAckSnapshotChunk(int32 InTravelId);

	UFUNCTION(Client, Reliable)
	void ClientBeginTravel(int32 InTravelId, const FMapForgeInstanceNetInfo& Info, FName FromNode, float DepartureDelay);

	UFUNCTION(Client, Reliable)
	void ClientSnapshotChunk(int32 InTravelId, int32 RawSize, int32 TotalSize, const TArray<uint8>& Data);

	UFUNCTION(Client, Reliable)
	void ClientEndTravel(int32 InTravelId, bool bArrived, const FString& Reason, FName Node, FVector_NetQuantize Location, FRotator Rotation);

	UFUNCTION(Client, Reliable)
	void ClientShowMessage(const FString& Message);

	UFUNCTION(Client, Reliable)
	void ClientReadyCheckPrompt(const FString& Prompt, float TimeoutSeconds);

	UFUNCTION(Client, Reliable)
	void ClientReadyCheckFinished(bool bPassed, const FString& Reason);

	/** Broadcast on the owning client for messages to show (refused portal, failed travel, cancelled ready check). Also logged. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnTravelMessage, const FText& /*Message*/);
	FOnTravelMessage OnTravelMessage;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	APlayerController* GetPlayerController() const;

	// --- Server -----------------------------------------------------------------------------------------------------
	void OnDestinationReady(AMapForgeInstance* Instance, int32 TravelId);
	void TryCompleteTravel();
	void FailTravel(const FString& Reason);
	/** Teleports the pawn; false if there is no pawn yet (retried when it arrives). */
	bool PlacePawnAtArrival();
	bool StartTravelInternal(FName WorldNode, FName InArrivalPortal, int32 InArrivalIndex, const TOptional<FTransform>& InArrivalLocal, float DepartureDelay);
	/** Where the pawn stands on arrival: the explicit local arrival if there is one, else the arrival anchor lifted by the pawn's half height. */
	bool GetPawnArrival(const APawn& Pawn, FVector& OutLocation, FRotator& OutRotation) const;
	void FreezePawn(APawn* Pawn);
	void UnfreezePawn(APawn* Pawn);
	/** Server and owning client: calls Depart now or after Delay seconds. */
	void ScheduleDeparture(float Delay);
	/** The departure delay is over: hides the pawn and fades out the screen. */
	void Depart();
	/** Sets the pawn's hidden state and tells a pawn that implements IMapForgeTravelPawn. */
	void SetPawnHidden(APawn& Pawn, bool bHidden);
	/**
	 * Server: the player no longer counts as being in the source instance, which hides it and lets it go dormant.
	 * For a local player only once the screen is black, or it would see the map disappear.
	 */
	void LeaveSource();

	// --- Owning client (local presentation) -------------------------------------------------------------------------
	void BeginTravelPresentation();
	void EndTravelPresentation(bool bArrived, const FString& Reason);
	void OnFadeOutFinished();
	void ShowMessage(const FText& Message);
	bool IsRemoteClientTravel() const;
	void PlaceFrozenPawnAtArrival();
	void SendSnapshotChunks();
	void ClientMaybeSendReady();
	void ClientOnLocalCopyReady(int32 ForTravel, AMapForgeInstance* Instance);
	void TickPrewarm();
	void TickClientPawnSync();
	/** Server: moves a client-driven pawn to where its client says it is. */
	void ApplyClientPawnLocation(const FVector& PawnLocation, TOptional<float> Yaw, int32 InTravelId);

	bool bTravelling = false;
	FName Destination;
	FName ArrivalPortal;
	int32 ArrivalIndex = 0;
	/** Explicit arrival relative to the destination's instance actor (pawn location and yaw). */
	TOptional<FTransform> ArrivalLocal;
	FName SourceNode;
	double TravelStartSeconds = 0.0;
	int32 TravelId = 0;
	bool bDestinationReady = false;
	bool bClientReady = false;
	bool bPendingArrival = false;
	/** False during the departure delay: the pawn is still visible where it stood. */
	bool bDeparted = false;

	// Server, remote player.
	bool bClientAcked = false;
	double LastBeginTravelSent = 0.0;
	uint64 ClientLayoutHash = 0;
	uint64 ClientCollisionHash = 0;
	bool bSnapshotSent = false;
	TSharedPtr<const TArray<uint8>> OutgoingSnapshot;
	int32 OutgoingSnapshotRawSize = 0;
	int32 OutgoingSnapshotOffset = 0;
	int32 OutgoingSnapshotChunksSent = 0;
	int32 OutgoingSnapshotChunksAcked = 0;
	double LastProgressSeconds = 0.0;

	// Owning client of a remote travel.
	FMapForgeInstanceNetInfo ClientInfo;
	FName ClientFromNode;
	bool bClientFadeDone = false;
	bool bClientCopyReady = false;
	bool bClientReadySent = false;
	TArray<uint8> IncomingSnapshot;
	bool bReadyCheckPending = false;
	double LastPrewarmCheck = 0.0;
	double LastPawnSyncSeconds = 0.0;
	FVector LastSyncedPawnLocation = FVector(TNumericLimits<double>::Max());

	/** Pawn state saved by FreezePawn. */
	TWeakObjectPtr<APawn> FrozenPawn;
	FVector FrozenLocation = FVector::ZeroVector;
	uint8 SavedMovementMode = 0;
	bool bSavedCollision = true;
	bool bSavedHidden = false;
	bool bSavedCanBeDamaged = true;

	UPROPERTY(Transient)
	TObjectPtr<UUserWidget> LoadingWidget;

	FTimerHandle FadeTimer;
	FTimerHandle DepartureTimer;
	/** FPlatformTime when the pawn departs. */
	double DepartureSeconds = 0.0;
};
