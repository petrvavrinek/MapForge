#include "World/MapForgeTravelComponent.h"

#include "Blueprint/UserWidget.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "MapForgeMapType.h"
#include "MapForgeModule.h"
#include "MapForgeSettings.h"
#include "MapForgeSubsystem.h"
#include "Realization/MapForgeInstance.h"
#include "TimerManager.h"
#include "World/MapForgeLoadingScreen.h"
#include "World/MapForgePortal.h"
#include "World/MapForgeTravelPawn.h"
#include "Layout/MapForgeLayout.h"
#include "Layout/MapForgeLayoutHash.h"
#include "VisualLogger/VisualLogger.h"
#include "Layout/MapForgeLayoutHash.h"
#include "GameFramework/PawnMovementComponent.h"
#include "Interfaces/NetworkPredictionInterface.h"
#include "HAL/IConsoleManager.h"
#include "Containers/Ticker.h"
#include "Engine/ActorChannel.h"
#include "Engine/NetConnection.h"

#define LOCTEXT_NAMESPACE "MapForgeTravel"

namespace UE::MapForge::TravelPrivate
{
	/** Client-driven pawn sync: at most this often, and only after moving this far (cm). */
	constexpr double PawnSyncIntervalSeconds = 0.1;
	constexpr double PawnSyncMinDistance = 10.0;

	/**
	 * True if the pawn's movement is not replicated from client to server: no movement component, or one without network prediction (FloatingPawnMovement of
	 * DefaultPawn).
	 * CharacterMovement sends its moves itself.
	 */
	static bool IsClientDrivenPawn(const APawn* Pawn)
	{
		const UPawnMovementComponent* Movement = Pawn ? Pawn->GetMovementComponent() : nullptr;
		return Pawn && !Cast<INetworkPredictionInterface>(const_cast<UPawnMovementComponent*>(Movement));
	}

	/**
	 * Half height of the pawn's collision, also while its collision is off.
	 * GetSimpleCollisionHalfHeight returns 0 then, and a travelling pawn is frozen without collision: it would arrive sunk into the ground and fall through.
	 */
	static double GetPawnHalfHeight(const APawn& Pawn)
	{
		if (const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(Pawn.GetRootComponent()))
		{
			return Capsule->GetScaledCapsuleHalfHeight();
		}
		const float HalfHeight = Pawn.GetSimpleCollisionHalfHeight();
		return HalfHeight > 0.f ? HalfHeight : Pawn.GetDefaultHalfHeight();
	}

	/** Ends the camera lag of the pawn's spring arms after a teleport: the camera would glide through the empty space between two instances. */
	static void SnapCamera(const APawn& Pawn)
	{
		TInlineComponentArray<USpringArmComponent*> Arms(&Pawn);
		for (USpringArmComponent* Arm : Arms)
		{
			if (Arm->IsRegistered() && (Arm->bEnableCameraLag || Arm->bEnableCameraRotationLag))
			{
				// One update without lag makes the current location the one the lag continues from.
				const bool bLag = Arm->bEnableCameraLag;
				const bool bRotationLag = Arm->bEnableCameraRotationLag;
				Arm->bEnableCameraLag = false;
				Arm->bEnableCameraRotationLag = false;
				Arm->TickComponent(0.f, LEVELTICK_All, nullptr);
				Arm->bEnableCameraLag = bLag;
				Arm->bEnableCameraRotationLag = bRotationLag;
			}
		}
		const APlayerController* PC = Cast<APlayerController>(Pawn.GetController());
		if (PC && PC->PlayerCameraManager)
		{
			PC->PlayerCameraManager->SetGameCameraCutThisFrame();
		}
	}

	static TAutoConsoleVariable<bool> CVarForceSnapshot(TEXT("MapForge.Net.ForceSnapshot"), false,
		TEXT("Server: always send the layout snapshot to travelling clients, as if their layout hash did not match (tests the fallback)."));

	/**
	 * MapForge.GoToPortal <Key> [use]: the local player's pawn moves onto the portal Key of its map (waits up to 30 s for it to exist, so it also works from
	 * -ExecCmds), then with "use" presses interact a second later.
	 */
	static FAutoConsoleCommandWithWorldAndArgs GoToPortalCommand(TEXT("MapForge.GoToPortal"), TEXT("MapForge.GoToPortal <PortalKey> [use]: moves the local pawn onto a portal (debug)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (Args.IsEmpty() || !World)
			{
				return;
			}
			const FName Key(*Args[0]);
			const bool bUse = Args.Num() > 1 && Args[1] == TEXT("use");
			const double Start = FPlatformTime::Seconds();
			const double Deadline = Start + 30.0;
			double UseAt = 0.0;
			bool bSawTravel = false;
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakWorld = TWeakObjectPtr<UWorld>(World), Key, bUse, Start, Deadline, UseAt, bSawTravel](float) mutable
			{
				// The world from -ExecCmds is replaced when a client loads the server's map: follow the game world.
				UWorld* W = WeakWorld.Get();
				if (!W && GEngine)
				{
					for (const FWorldContext& Context : GEngine->GetWorldContexts())
					{
						if (Context.WorldType == EWorldType::Game && Context.World())
						{
							W = Context.World();
							WeakWorld = W;
							break;
						}
					}
				}
				APlayerController* PC = W ? W->GetFirstPlayerController() : nullptr;
				APawn* Pawn = PC ? PC->GetPawn() : nullptr;
				if (FPlatformTime::Seconds() > Deadline)
				{
					UE_LOG(LogMapForge, Warning, TEXT("MapForge.GoToPortal: no portal '%s' reached in time."), *Key.ToString());
					return false;
				}
				if (UseAt > 0.0)
				{
					if (FPlatformTime::Seconds() < UseAt)
					{
						return true;
					}
					UMapForgeTravelComponent* Travel = PC ? PC->FindComponentByClass<UMapForgeTravelComponent>() : nullptr;
					const bool bUsed = Travel && Travel->UseNearestPortal();
					UE_LOG(LogMapForge, Display, TEXT("MapForge.GoToPortal: %s portal '%s'."), bUsed ? TEXT("using") : TEXT("no travel component or not in range of"), *Key.ToString());
					return false;
				}
				// Not before the player has arrived somewhere (a joining client travels first).
				const UMapForgeTravelComponent* Travel = PC ? PC->FindComponentByClass<UMapForgeTravelComponent>() : nullptr;
				bSawTravel |= Travel && Travel->IsTravelling();
				if (!Pawn || !Travel || Travel->IsTravelling() || (!bSawTravel && FPlatformTime::Seconds() - Start < 5.0))
				{
					return true;
				}
				// Nearest portal with that key (several instances may be loaded).
				AMapForgePortal* Best = nullptr;
				for (TActorIterator<AMapForgePortal> It(W); It; ++It)
				{
					if (It->GetPortalKey() == Key && (!Best || FVector::DistSquared(It->GetActorLocation(), Pawn->GetActorLocation()) < FVector::DistSquared(Best->GetActorLocation(), Pawn->GetActorLocation())))
					{
						Best = *It;
					}
				}
				if (!Best)
				{
					return true;
				}
				Pawn->SetActorLocation(Best->GetActorLocation() + FVector(0.0, 0.0, GetPawnHalfHeight(*Pawn) + 20.0), false, nullptr, ETeleportType::TeleportPhysics);
				UE_LOG(LogMapForge, Display, TEXT("MapForge.GoToPortal: moved to '%s' at %s."), *Key.ToString(), *Best->GetActorLocation().ToCompactString());
				if (!bUse)
				{
					return false;
				}
				UseAt = FPlatformTime::Seconds() + 1.0;
				return true;
			}));
		}));

	static FAutoConsoleCommandWithWorldAndArgs ReadyCommand(TEXT("MapForge.Ready"), TEXT("MapForge.Ready [1|0]: answers the running ready check."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
			if (UMapForgeTravelComponent* Travel = PC ? PC->FindComponentByClass<UMapForgeTravelComponent>() : nullptr)
			{
				Travel->AnswerReadyCheck(Args.IsEmpty() || Args[0] != TEXT("0"));
			}
		}));

	/** Seconds between ClientBeginTravel resends until the client acknowledges it. */
	constexpr double BeginTravelResendSeconds = 2.0;
}

UMapForgeTravelComponent::UMapForgeTravelComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.1f;
	SetIsReplicatedByDefault(true);
}

FString UMapForgeTravelComponent::GetDebugString() const
{
	if (!bTravelling)
	{
		return bReadyCheckPending ? TEXT("idle, ready check pending") : TEXT("idle");
	}
	FString Out = FString::Printf(TEXT("#%d %s -> %s"), TravelId, *SourceNode.ToString(), *Destination.ToString());
	if (!ArrivalPortal.IsNone())
	{
		Out += FString::Printf(TEXT(" (arrival '%s')"), *ArrivalPortal.ToString());
	}
	Out += FString::Printf(TEXT(", %.1f s"), FPlatformTime::Seconds() - TravelStartSeconds);
	const AActor* Owner = GetOwner();
	if (Owner && Owner->HasAuthority())
	{
		Out += FString::Printf(TEXT(", destination %s"), bDestinationReady ? TEXT("ready") : TEXT("generating"));
		if (IsRemoteClientTravel())
		{
			Out += FString::Printf(TEXT(", client %s"), bClientReady ? TEXT("ready") : bClientAcked ? TEXT("acked") : TEXT("not acked"));
			if (ClientLayoutHash)
			{
				Out += FString::Printf(TEXT(", client layout %s"), *UE::MapForge::LayoutHashToString(ClientLayoutHash));
			}
			if (bSnapshotSent || OutgoingSnapshot.IsValid())
			{
				Out += FString::Printf(TEXT(", snapshot %d/%d KiB (%d/%d chunks acked)"), OutgoingSnapshotOffset / 1024,
					OutgoingSnapshot.IsValid() ? OutgoingSnapshot->Num() / 1024 : 0, OutgoingSnapshotChunksAcked, OutgoingSnapshotChunksSent);
			}
		}
		if (bPendingArrival)
		{
			Out += TEXT(", waiting for the pawn");
		}
	}
	else
	{
		Out += FString::Printf(TEXT(", fade %s, local copy %s, ready %s"), bClientFadeDone ? TEXT("done") : TEXT("running"),
			bClientCopyReady ? TEXT("ready") : IncomingSnapshot.IsEmpty() ? TEXT("generating") : TEXT("receiving snapshot"),
			bClientReadySent ? TEXT("sent") : TEXT("not sent"));
	}
	return Out;
}

bool UMapForgeTravelComponent::IsRemoteClientTravel() const
{
	// A player on another machine: its controller has a net connection (local controllers, including controllers without a player, do not).
	const APlayerController* PC = GetPlayerController();
	return PC && GetOwner()->HasAuthority() && PC->GetNetConnection() != nullptr && !PC->IsLocalPlayerController();
}

APlayerController* UMapForgeTravelComponent::GetPlayerController() const
{
	return Cast<APlayerController>(GetOwner());
}

void UMapForgeTravelComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (LoadingWidget)
	{
		LoadingWidget->RemoveFromParent();
		LoadingWidget = nullptr;
	}
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FadeTimer);
		World->GetTimerManager().ClearTimer(DepartureTimer);
	}
	if (bTravelling)
	{
		if (UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this))
		{
			Subsystem->RemoveTraveller(GetPlayerController(), Destination);
		}
		bTravelling = false;
	}
	Super::EndPlay(EndPlayReason);
}

// ---------------------------------------------------------------------------------------------------------------------
// Using portals (local player)

AMapForgePortal* UMapForgeTravelComponent::FindNearestPortalInRange() const
{
	const APlayerController* PC = GetPlayerController();
	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn)
	{
		return nullptr;
	}
	AMapForgePortal* Best = nullptr;
	double BestDistance = TNumericLimits<double>::Max();
	for (TActorIterator<AMapForgePortal> It(GetWorld()); It; ++It)
	{
		// One placed by hand belongs to no map and leads nowhere.
		if (!It->GetWorldNode().IsNone() && It->IsInUseRange(Pawn))
		{
			const double Distance = FVector::DistSquared(It->GetActorLocation(), Pawn->GetActorLocation());
			if (Distance < BestDistance)
			{
				Best = *It;
				BestDistance = Distance;
			}
		}
	}
	return Best;
}

bool UMapForgeTravelComponent::UseNearestPortal()
{
	if (bTravelling)
	{
		return false;
	}
	AMapForgePortal* Portal = FindNearestPortalInRange();
	if (!Portal)
	{
		return false;
	}
	UsePortal(Portal);
	return true;
}

void UMapForgeTravelComponent::UsePortal(AMapForgePortal* Portal)
{
	APlayerController* PC = GetPlayerController();
	if (!Portal || !PC)
	{
		return;
	}
	if (!GetOwner()->HasAuthority())
	{
		const APawn* Pawn = PC->GetPawn();
		ServerUsePortal(Portal, Pawn ? Pawn->GetActorLocation() : FVector::ZeroVector, TravelId);
		return;
	}
	UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	FString Reason;
	if (!Subsystem || !Subsystem->UsePortal(PC, Portal, Reason))
	{
		UE_VLOG_LOCATION(PC, LogMapForge, Warning, Portal->GetActorLocation(), 100.f, FColor::Red, TEXT("Portal '%s' refused: %s"), *Portal->GetPortalKey().ToString(), *Reason);
		ShowMessage(FText::FromString(Reason.IsEmpty() ? TEXT("Cannot use this portal.") : Reason));
	}
}

void UMapForgeTravelComponent::ServerUsePortal_Implementation(AMapForgePortal* Portal, FVector_NetQuantize PawnLocation, int32 InTravelId)
{
	if (!bTravelling)
	{
		// A client-driven pawn may have moved since its last (unreliable) sync.
		ApplyClientPawnLocation(PawnLocation, {}, InTravelId);
		UsePortal(Portal); // Validated by the subsystem: range, membership, conditions.
	}
}

void UMapForgeTravelComponent::ServerSyncPawnLocation_Implementation(FVector_NetQuantize PawnLocation, float Yaw, int32 InTravelId)
{
	ApplyClientPawnLocation(PawnLocation, Yaw, InTravelId);
}

void UMapForgeTravelComponent::ApplyClientPawnLocation(const FVector& PawnLocation, TOptional<float> Yaw, int32 InTravelId)
{
	const APlayerController* PC = GetPlayerController();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (bTravelling || InTravelId != TravelId || !Pawn || FrozenPawn.IsValid() || !UE::MapForge::TravelPrivate::IsClientDrivenPawn(Pawn))
	{
		return;
	}
	// Not swept: the client already moved it with collision. Overlaps still update (anchor triggers).
	const FRotator Rotation = Yaw.IsSet() ? FRotator(0.0, Yaw.GetValue(), 0.0) : Pawn->GetActorRotation();
	Pawn->SetActorLocationAndRotation(PawnLocation, Rotation, /*bSweep*/ false, nullptr, ETeleportType::TeleportPhysics);
}

void UMapForgeTravelComponent::TickClientPawnSync()
{
	const APlayerController* PC = GetPlayerController();
	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (GetOwner()->HasAuthority() || bTravelling || !PC || !PC->IsLocalPlayerController() || !Pawn || !UE::MapForge::TravelPrivate::IsClientDrivenPawn(Pawn))
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	const FVector Location = Pawn->GetActorLocation();
	if (Now - LastPawnSyncSeconds < UE::MapForge::TravelPrivate::PawnSyncIntervalSeconds
		|| FVector::DistSquared(Location, LastSyncedPawnLocation) < FMath::Square(UE::MapForge::TravelPrivate::PawnSyncMinDistance))
	{
		return;
	}
	LastPawnSyncSeconds = Now;
	LastSyncedPawnLocation = Location;
	ServerSyncPawnLocation(Location, float(Pawn->GetActorRotation().Yaw), TravelId);
}

void UMapForgeTravelComponent::AnswerReadyCheck(bool bAccept)
{
	if (!bReadyCheckPending && GetOwner()->HasAuthority() && !UMapForgeSubsystem::Get(this))
	{
		return;
	}
	bReadyCheckPending = false;
	if (GetOwner()->HasAuthority())
	{
		if (UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this))
		{
			Subsystem->AnswerReadyCheck(GetPlayerController(), bAccept);
		}
	}
	else
	{
		ServerAnswerReadyCheck(bAccept);
	}
}

void UMapForgeTravelComponent::ServerAnswerReadyCheck_Implementation(bool bAccept)
{
	if (UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this))
	{
		Subsystem->AnswerReadyCheck(GetPlayerController(), bAccept);
	}
}

void UMapForgeTravelComponent::ClientReadyCheckPrompt_Implementation(const FString& Prompt, float TimeoutSeconds)
{
	bReadyCheckPending = true;
	UE_VLOG_UELOG(GetOwner(), LogMapForge, Log, TEXT("%s: ready check: %s"), *GetNameSafe(GetOwner()), *Prompt);
	OnReadyCheckPrompt.Broadcast(FText::FromString(Prompt), TimeoutSeconds);
}

void UMapForgeTravelComponent::ClientReadyCheckFinished_Implementation(bool bPassed, const FString& Reason)
{
	bReadyCheckPending = false;
	if (!bPassed)
	{
		ShowMessage(FText::Format(LOCTEXT("ReadyCheckCancelled", "Ready check cancelled: {0}"), FText::FromString(Reason)));
	}
}

void UMapForgeTravelComponent::ClientShowMessage_Implementation(const FString& Message)
{
	ShowMessage(FText::FromString(Message));
}

// ---------------------------------------------------------------------------------------------------------------------
// Server

bool UMapForgeTravelComponent::StartTravel(FName WorldNode, FName InArrivalPortal, int32 InArrivalIndex, float DepartureDelay)
{
	return StartTravelInternal(WorldNode, InArrivalPortal, InArrivalIndex, TOptional<FTransform>(), DepartureDelay);
}

bool UMapForgeTravelComponent::StartTravelToLocation(FName WorldNode, const FVector& LocalLocation, float LocalYaw, int32 InArrivalIndex)
{
	return StartTravelInternal(WorldNode, NAME_None, InArrivalIndex, FTransform(FRotator(0.0, LocalYaw, 0.0), LocalLocation), 0.f);
}

bool UMapForgeTravelComponent::StartTravelInternal(FName WorldNode, FName InArrivalPortal, int32 InArrivalIndex, const TOptional<FTransform>& InArrivalLocal, float DepartureDelay)
{
	APlayerController* PC = GetPlayerController();
	UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	if (!PC || !Subsystem || bTravelling || !GetOwner()->HasAuthority())
	{
		return false;
	}
	bTravelling = true;
	Destination = WorldNode;
	ArrivalPortal = InArrivalPortal;
	ArrivalIndex = InArrivalIndex;
	ArrivalLocal = InArrivalLocal;
	SourceNode = Subsystem->GetPlayerInstance(PC);
	TravelStartSeconds = FPlatformTime::Seconds();
	bDestinationReady = false;
	bClientReady = false;
	bPendingArrival = false;
	bClientAcked = false;
	ClientLayoutHash = 0;
	ClientCollisionHash = 0;
	bSnapshotSent = false;
	OutgoingSnapshot.Reset();
	OutgoingSnapshotOffset = 0;
	LastProgressSeconds = 0.0;
	const int32 ThisTravel = ++TravelId;

	UE_VLOG_UELOG(GetOwner(), LogMapForge, Log, TEXT("%s: travelling %s -> %s (arrival '%s')"), *GetNameSafe(PC), *SourceNode.ToString(), *WorldNode.ToString(), *InArrivalPortal.ToString());

	if (const APawn* Pawn = PC->GetPawn())
	{
		UE_VLOG_LOCATION(PC, LogMapForge, Log, Pawn->GetActorLocation(), 80.f, FColor::Orange, TEXT("Travel #%d starts at %s"), ThisTravel, *SourceNode.ToString());
	}
	// The destination stays alive while we travel; the source may go dormant once the player is gone (LeaveSource).
	Subsystem->AddTraveller(PC, WorldNode);
	if (!Subsystem->HasSlotFor(WorldNode))
	{
		// At the instance cap the destination needs the source's slot now: no time for a departure effect.
		DepartureDelay = 0.f;
		LeaveSource();
	}
	bDeparted = DepartureDelay <= 0.f;
	FreezePawn(PC->GetPawn());

	const bool bRemote = IsRemoteClientTravel();
	ScheduleDeparture(DepartureDelay);

	TWeakObjectPtr<UMapForgeTravelComponent> WeakThis(this);
	Subsystem->RequestInstance(WorldNode, [WeakThis, ThisTravel](AMapForgeInstance* Instance)
	{
		if (UMapForgeTravelComponent* This = WeakThis.Get())
		{
			This->OnDestinationReady(Instance, ThisTravel);
		}
	});
	// The slot is allocated now: the client can generate its copy in parallel with the server.
	if (bRemote && bTravelling && TravelId == ThisTravel)
	{
		LastBeginTravelSent = FPlatformTime::Seconds();
		ClientBeginTravel(ThisTravel, Subsystem->MakeNetInfo(WorldNode), SourceNode, DepartureDelay);
	}
	return true;
}

void UMapForgeTravelComponent::OnDestinationReady(AMapForgeInstance* Instance, int32 ForTravel)
{
	if (!bTravelling || ForTravel != TravelId)
	{
		return;
	}
	if (!Instance)
	{
		FailTravel(FString::Printf(TEXT("Could not create '%s' (generation failed or too many maps are open)."), *Destination.ToString()));
		return;
	}
	bDestinationReady = true;
	if (IsRemoteClientTravel() && bDeparted)
	{
		PlaceFrozenPawnAtArrival();
	}
	TryCompleteTravel();
}

void UMapForgeTravelComponent::PlaceFrozenPawnAtArrival()
{
	/**
	 * The server picks relevant actors around the pawn: wait (frozen, hidden, no collision) at the arrival point so the destination's portals and gameplay
	 * actors replicate while the client is still loading.
	 */
	const APlayerController* PC = GetPlayerController();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	FVector Location;
	FRotator Rotation;
	if (Pawn && FrozenPawn.Get() == Pawn && GetPawnArrival(*Pawn, Location, Rotation))
	{
		Pawn->TeleportTo(Location, Pawn->GetActorRotation(), false, /*bNoCheck*/ true);
	}
}

void UMapForgeTravelComponent::ServerAckBeginTravel_Implementation(int32 InTravelId)
{
	if (bTravelling && InTravelId == TravelId)
	{
		bClientAcked = true;
	}
}

void UMapForgeTravelComponent::ServerReady_Implementation(int32 InTravelId, uint64 LayoutHash, uint64 CollisionHash)
{
	if (!bTravelling || InTravelId != TravelId)
	{
		return;
	}
	bClientAcked = true;
	bClientReady = true;
	LastProgressSeconds = FPlatformTime::Seconds();
	ClientLayoutHash = LayoutHash;
	ClientCollisionHash = CollisionHash;
	TryCompleteTravel();
}

void UMapForgeTravelComponent::SendSnapshotChunks()
{
	if (!OutgoingSnapshot.IsValid())
	{
		return;
	}
	const UMapForgeSettings& Settings = UMapForgeSettings::Get();
	const int32 Total = OutgoingSnapshot->Num();
	/**
	 * Throttle on the connection: never fill more than a quarter of the reliable buffer (large RPCs are split into many reliable partial bunches), and wait
	 * while the connection is saturated.
	 */
	UNetConnection* Connection = GetPlayerController() ? GetPlayerController()->GetNetConnection() : nullptr;
	if (Connection)
	{
		const UActorChannel* Channel = Connection->FindActorChannelRef(GetOwner());
		if (!Connection->IsNetReady() || (Channel && Channel->NumOutRec > RELIABLE_BUFFER / 4))
		{
			return;
		}
	}
	while (OutgoingSnapshotOffset < Total && OutgoingSnapshotChunksSent - OutgoingSnapshotChunksAcked < Settings.SnapshotChunksInFlight)
	{
		const int32 Size = FMath::Min(Settings.SnapshotChunkBytes, Total - OutgoingSnapshotOffset);
		ClientSnapshotChunk(TravelId, OutgoingSnapshotRawSize, Total, TArray<uint8>(OutgoingSnapshot->GetData() + OutgoingSnapshotOffset, Size));
		OutgoingSnapshotOffset += Size;
		++OutgoingSnapshotChunksSent;
		// The travel timeout measures stalls, not transfer time: a big snapshot over a slow connection keeps going.
		LastProgressSeconds = FPlatformTime::Seconds();
	}
	if (OutgoingSnapshotOffset >= Total)
	{
		OutgoingSnapshot.Reset();
	}
}

void UMapForgeTravelComponent::ServerAckSnapshotChunk_Implementation(int32 InTravelId)
{
	if (bTravelling && InTravelId == TravelId)
	{
		++OutgoingSnapshotChunksAcked;
		LastProgressSeconds = FPlatformTime::Seconds();
		SendSnapshotChunks();
	}
}

void UMapForgeTravelComponent::TryCompleteTravel()
{
	if (!bTravelling || !bDestinationReady || !bClientReady)
	{
		return;
	}
	APlayerController* PC = GetPlayerController();
	UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	if (!PC || !Subsystem)
	{
		return;
	}
	const bool bRemote = IsRemoteClientTravel();
	if (bRemote)
	{
		// Same layout and the same collision, or the player would walk on ground the server does not have.
		const FMapForgeInstanceNetInfo Info = Subsystem->MakeNetInfo(Destination);
		const uint64 ServerCollision = Subsystem->GetCollisionHash(Destination);
		const bool bForce = UE::MapForge::TravelPrivate::CVarForceSnapshot.GetValueOnGameThread() && !bSnapshotSent;
		if (ClientLayoutHash != Info.LayoutHash || bForce)
		{
			if (bSnapshotSent)
			{
				FailTravel(TEXT("The map differs from the server's even after the server sent its layout."));
				return;
			}
			if (bForce)
			{
				UE_VLOG_UELOG(GetOwner(), LogMapForge, Warning, TEXT("%s: MapForge.Net.ForceSnapshot: sending the layout snapshot of %s (seed %d)."), *GetNameSafe(PC), *Destination.ToString(), Info.Seed);
			}
			else
			{
				// Generation is not deterministic across these machines (or content differs): never silent.
				UE_VLOG_UELOG(GetOwner(), LogMapForge, Error, TEXT("%s: layout hash mismatch for %s (seed %d, map type %s): client %s, server %s. Sending the layout snapshot."), *GetNameSafe(PC),
					*Destination.ToString(), Info.Seed, *GetNameSafe(Info.MapType), *UE::MapForge::LayoutHashToString(ClientLayoutHash), *UE::MapForge::LayoutHashToString(Info.LayoutHash));
			}
			bSnapshotSent = true;
			bClientReady = false;
			TWeakObjectPtr<UMapForgeTravelComponent> WeakThis(this);
			const int32 ThisTravel = TravelId;
			Subsystem->RequestLayoutSnapshot(Destination, [WeakThis, ThisTravel](TSharedPtr<const TArray<uint8>> Snapshot, int32 RawSize)
			{
				UMapForgeTravelComponent* This = WeakThis.Get();
				if (!This || !This->bTravelling || This->TravelId != ThisTravel)
				{
					return;
				}
				if (!Snapshot.IsValid())
				{
					This->FailTravel(TEXT("Could not build the layout snapshot."));
					return;
				}
				This->OutgoingSnapshot = Snapshot;
				This->OutgoingSnapshotRawSize = RawSize;
				This->OutgoingSnapshotOffset = 0;
				This->OutgoingSnapshotChunksSent = 0;
				This->OutgoingSnapshotChunksAcked = 0;
				This->SendSnapshotChunks();
			});
			return;
		}
		if (ClientCollisionHash != ServerCollision)
		{
			/**
			 * The layout matches, so the realizers or their content differ (versions, missing assets): a snapshot cannot fix that.
			 * Let the player in, but loudly.
			 */
			UE_VLOG_UELOG(GetOwner(), LogMapForge, Error, TEXT("%s: collision hash mismatch for %s (seed %d, same layout %s): client %s, server %s. Client and server content differ."), *GetNameSafe(PC),
				*Destination.ToString(), Info.Seed, *UE::MapForge::LayoutHashToString(Info.LayoutHash), *UE::MapForge::LayoutHashToString(ClientCollisionHash), *UE::MapForge::LayoutHashToString(ServerCollision));
		}
	}
	GetWorld()->GetTimerManager().ClearTimer(DepartureTimer);
	if (!PlacePawnAtArrival())
	{
		// No pawn yet (e.g. a player that just joined): the tick places it once it has one.
		bPendingArrival = true;
	}
	bTravelling = false;
	Subsystem->RemoveTraveller(PC, Destination);
	Subsystem->SetPlayerInstance(PC, Destination);
	if (bRemote)
	{
		const APawn* Pawn = PC->GetPawn();
		ClientEndTravel(TravelId, true, FString(), Destination, Pawn ? Pawn->GetActorLocation() : FVector::ZeroVector, Pawn ? Pawn->GetActorRotation() : FRotator::ZeroRotator);
	}
	else
	{
		EndTravelPresentation(true, FString());
	}
	UE_VLOG_UELOG(GetOwner(), LogMapForge, Log, TEXT("%s: arrived in %s after %.0f ms"), *GetNameSafe(PC), *Destination.ToString(), (FPlatformTime::Seconds() - TravelStartSeconds) * 1000.0);
	if (const APawn* Pawn = PC->GetPawn())
	{
		UE_VLOG_LOCATION(PC, LogMapForge, Log, Pawn->GetActorLocation(), 80.f, FColor::Green, TEXT("Travel #%d arrived in %s"), TravelId, *Destination.ToString());
	}
	Subsystem->OnPlayerEnteredInstance.Broadcast(PC, Destination);
	OnTravelFinished.Broadcast(this, true, FString());
}

void UMapForgeTravelComponent::FailTravel(const FString& Reason)
{
	if (!bTravelling)
	{
		return;
	}
	APlayerController* PC = GetPlayerController();
	UE_VLOG_UELOG(GetOwner(), LogMapForge, Warning, TEXT("%s: travel to %s failed: %s"), *GetNameSafe(PC), *Destination.ToString(), *Reason);
	bTravelling = false;
	GetWorld()->GetTimerManager().ClearTimer(DepartureTimer);
	if (UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this))
	{
		Subsystem->RemoveTraveller(PC, Destination);
		Subsystem->SetPlayerInstance(PC, SourceNode);
	}
	// Back where it was.
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (Pawn && FrozenPawn.Get() == Pawn && IsRemoteClientTravel())
	{
		// It may wait at the destination's arrival point (net view point): back to where it froze.
		Pawn->TeleportTo(FrozenLocation, Pawn->GetActorRotation(), false, true);
	}
	UnfreezePawn(Pawn);
	OutgoingSnapshot.Reset();
	if (IsRemoteClientTravel())
	{
		ClientEndTravel(TravelId, false, Reason, SourceNode, Pawn ? Pawn->GetActorLocation() : FVector::ZeroVector, Pawn ? Pawn->GetActorRotation() : FRotator::ZeroRotator);
	}
	else
	{
		EndTravelPresentation(false, Reason);
	}
	OnTravelFinished.Broadcast(this, false, Reason);
}

bool UMapForgeTravelComponent::PlacePawnAtArrival()
{
	APlayerController* PC = GetPlayerController();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	if (!Pawn || !Subsystem)
	{
		return false;
	}
	FVector Location;
	FRotator Rotation;
	if (!GetPawnArrival(*Pawn, Location, Rotation))
	{
		UE_VLOG_UELOG(GetOwner(), LogMapForge, Warning, TEXT("%s: no arrival point in %s; staying put."), *GetNameSafe(PC), *Destination.ToString());
		UnfreezePawn(Pawn);
		return true;
	}
	// Unfreeze first: the pawn needs its collision back for the teleport's encroachment handling.
	UnfreezePawn(Pawn);
	Pawn->TeleportTo(Location, Rotation, /*bIsATest*/ false, /*bNoCheck*/ true);
	if (UPawnMovementComponent* Movement = Pawn->GetMovementComponent())
	{
		Movement->StopMovementImmediately();
	}
	PC->SetControlRotation(Rotation);
	UE::MapForge::TravelPrivate::SnapCamera(*Pawn);
	return true;
}

bool UMapForgeTravelComponent::GetPawnArrival(const APawn& Pawn, FVector& OutLocation, FRotator& OutRotation) const
{
	const UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	if (!Subsystem)
	{
		return false;
	}
	// A changed layout may have put a wall where the saved player stood: use the player starts.
	if (ArrivalLocal.IsSet() && !Subsystem->DidLayoutChangeSinceSave(Destination))
	{
		const AMapForgeInstance* Instance = Subsystem->GetInstance(Destination);
		if (!Instance)
		{
			return false;
		}
		const FTransform World = ArrivalLocal.GetValue() * Instance->GetActorTransform();
		OutLocation = World.GetLocation();
		OutRotation = FRotator(0.0, World.Rotator().Yaw, 0.0);
		return true;
	}
	FTransform Arrival;
	if (!Subsystem->GetArrivalTransform(Destination, ArrivalPortal, ArrivalIndex, Arrival))
	{
		return false;
	}
	OutLocation = Arrival.GetLocation() + FVector(0.0, 0.0, UE::MapForge::TravelPrivate::GetPawnHalfHeight(Pawn) + 20.0);
	OutRotation = FRotator(0.0, Arrival.Rotator().Yaw, 0.0);
	return true;
}

void UMapForgeTravelComponent::FreezePawn(APawn* Pawn)
{
	if (!Pawn || FrozenPawn.Get() == Pawn)
	{
		return;
	}
	FrozenPawn = Pawn;
	FrozenLocation = Pawn->GetActorLocation();
	bSavedHidden = Pawn->IsHidden();
	bSavedCollision = Pawn->GetActorEnableCollision();
	bSavedCanBeDamaged = Pawn->CanBeDamaged();
	/**
	 * Hidden, frozen, invulnerable and out of reach until the destination is ready: no falling through terrain that is not built yet, no getting hit on a
	 * loading screen.
	 */
	SetPawnHidden(*Pawn, bDeparted || bSavedHidden); // Depart hides it after the departure delay.
	Pawn->SetActorEnableCollision(false);
	Pawn->SetCanBeDamaged(false);
	if (ACharacter* Character = Cast<ACharacter>(Pawn))
	{
		UCharacterMovementComponent* Movement = Character->GetCharacterMovement();
		SavedMovementMode = uint8(Movement->MovementMode);
		Movement->StopMovementImmediately();
		Movement->DisableMovement();
	}
	else if (UPawnMovementComponent* Movement = Pawn->GetMovementComponent())
	{
		Movement->StopMovementImmediately();
		Movement->Deactivate();
	}
	if (APlayerController* PC = GetPlayerController())
	{
		PC->SetIgnoreMoveInput(true);
	}
}

void UMapForgeTravelComponent::SetPawnHidden(APawn& Pawn, bool bHidden)
{
	Pawn.SetActorHiddenInGame(bHidden);
	if (Pawn.Implements<UMapForgeTravelPawn>())
	{
		IMapForgeTravelPawn::Execute_OnTravelHiddenChanged(&Pawn, bHidden);
	}
}

void UMapForgeTravelComponent::ScheduleDeparture(float Delay)
{
	UWorld* World = GetWorld();
	DepartureSeconds = FPlatformTime::Seconds() + FMath::Max(Delay, 0.f);
	if (Delay > 0.f && World)
	{
		World->GetTimerManager().SetTimer(DepartureTimer, FTimerDelegate::CreateUObject(this, &UMapForgeTravelComponent::Depart), Delay, false);
	}
	else
	{
		Depart();
	}
}

void UMapForgeTravelComponent::Depart()
{
	if (!bTravelling)
	{
		return;
	}
	bDeparted = true;
	if (APawn* Pawn = FrozenPawn.Get())
	{
		SetPawnHidden(*Pawn, true);
	}
	if (!IsRemoteClientTravel())
	{
		BeginTravelPresentation(); // The owning client, or the local machine that renders the server's own instance.
	}
	else
	{
		LeaveSource();
		if (bDestinationReady)
		{
			PlaceFrozenPawnAtArrival();
		}
	}
}

void UMapForgeTravelComponent::LeaveSource()
{
	if (UMapForgeSubsystem* Subsystem = bTravelling ? UMapForgeSubsystem::Get(this) : nullptr)
	{
		Subsystem->SetPlayerInstance(GetPlayerController(), NAME_None);
	}
}

void UMapForgeTravelComponent::UnfreezePawn(APawn* Pawn)
{
	if (!Pawn || FrozenPawn.Get() != Pawn)
	{
		return;
	}
	FrozenPawn.Reset();
	SetPawnHidden(*Pawn, bSavedHidden);
	Pawn->SetActorEnableCollision(bSavedCollision);
	Pawn->SetCanBeDamaged(bSavedCanBeDamaged);
	if (ACharacter* Character = Cast<ACharacter>(Pawn))
	{
		const EMovementMode Mode = EMovementMode(SavedMovementMode);
		Character->GetCharacterMovement()->SetMovementMode(Mode == MOVE_None ? MOVE_Walking : Mode);
	}
	else if (UPawnMovementComponent* Movement = Pawn->GetMovementComponent())
	{
		Movement->Activate();
	}
	if (APlayerController* PC = GetPlayerController())
	{
		PC->ResetIgnoreMoveInput();
	}
}

void UMapForgeTravelComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	TickPrewarm();
	TickClientPawnSync();
	if (!GetOwner()->HasAuthority())
	{
		return;
	}
	if (bTravelling && IsRemoteClientTravel())
	{
		SendSnapshotChunks();
		if (!bClientAcked && FPlatformTime::Seconds() - LastBeginTravelSent > UE::MapForge::TravelPrivate::BeginTravelResendSeconds)
		{
			if (UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this))
			{
				LastBeginTravelSent = FPlatformTime::Seconds();
				ClientBeginTravel(TravelId, Subsystem->MakeNetInfo(Destination), SourceNode, float(FMath::Max(DepartureSeconds - FPlatformTime::Seconds(), 0.0)));
			}
		}
	}
	if (bTravelling && FPlatformTime::Seconds() - FMath::Max(TravelStartSeconds, LastProgressSeconds) > UMapForgeSettings::Get().TravelTimeoutSeconds)
	{
		FailTravel(TEXT("Timed out waiting for the destination."));
	}
	if (bPendingArrival && PlacePawnAtArrival())
	{
		bPendingArrival = false;
	}
	// A pawn possessed while travelling (respawn) is frozen too.
	if (bTravelling)
	{
		const APlayerController* PC = GetPlayerController();
		if (APawn* Pawn = PC ? PC->GetPawn() : nullptr; Pawn && FrozenPawn.Get() != Pawn)
		{
			FreezePawn(Pawn);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Local presentation

void UMapForgeTravelComponent::BeginTravelPresentation()
{
	APlayerController* PC = GetPlayerController();
	UWorld* World = GetWorld();
	const float Fade = UMapForgeSettings::Get().FadeSeconds;
	if (!PC || !World || !PC->IsLocalPlayerController() || Fade <= 0.f)
	{
		OnFadeOutFinished();
		return;
	}
	if (PC->PlayerCameraManager)
	{
		PC->PlayerCameraManager->StartCameraFade(0.f, 1.f, Fade, FLinearColor::Black, /*bShouldFadeAudio*/ false, /*bHoldWhenFinished*/ true);
	}
	World->GetTimerManager().SetTimer(FadeTimer, FTimerDelegate::CreateUObject(this, &UMapForgeTravelComponent::OnFadeOutFinished), Fade, false);
}

void UMapForgeTravelComponent::OnFadeOutFinished()
{
	APlayerController* PC = GetPlayerController();
	if (PC && PC->IsLocalPlayerController() && !LoadingWidget && bTravelling)
	{
		TSubclassOf<UUserWidget> WidgetClass = UMapForgeSettings::Get().LoadingScreenWidget.LoadSynchronous();
		if (!WidgetClass)
		{
			WidgetClass = UMapForgeLoadingScreen::StaticClass();
		}
		LoadingWidget = CreateWidget<UUserWidget>(PC, WidgetClass);
		if (LoadingWidget)
		{
			LoadingWidget->AddToViewport(10000);
		}
	}
	if (GetOwner()->HasAuthority())
	{
		// Standalone / listen host: ready once the screen is black (the destination is the server's own instance).
		LeaveSource();
		bClientReady = true;
		TryCompleteTravel();
	}
	else
	{
		bClientFadeDone = true;
		ClientMaybeSendReady();
	}
}

void UMapForgeTravelComponent::EndTravelPresentation(bool bArrived, const FString& Reason)
{
	APlayerController* PC = GetPlayerController();
	if (const UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(FadeTimer);
		World->GetTimerManager().ClearTimer(DepartureTimer);
	}
	if (LoadingWidget)
	{
		LoadingWidget->RemoveFromParent();
		LoadingWidget = nullptr;
	}
	// Not if it failed during the departure delay: the screen never went black.
	if (bDeparted && PC && PC->IsLocalPlayerController() && PC->PlayerCameraManager)
	{
		PC->PlayerCameraManager->StartCameraFade(1.f, 0.f, UMapForgeSettings::Get().FadeSeconds, FLinearColor::Black, false, false);
	}
	if (!bArrived)
	{
		ShowMessage(FText::Format(LOCTEXT("TravelFailed", "Travel failed: {0}"), FText::FromString(Reason)));
	}
}

void UMapForgeTravelComponent::ShowMessage(const FText& Message)
{
	if (IsRemoteClientTravel())
	{
		ClientShowMessage(Message.ToString());
		return;
	}
	UE_VLOG_UELOG(GetOwner(), LogMapForge, Log, TEXT("%s: %s"), *GetNameSafe(GetOwner()), *Message.ToString());
	OnTravelMessage.Broadcast(Message);
}

// ---------------------------------------------------------------------------------------------------------------------
// Owning client of a remote travel

void UMapForgeTravelComponent::ClientBeginTravel_Implementation(int32 InTravelId, const FMapForgeInstanceNetInfo& Info, FName FromNode, float DepartureDelay)
{
	ServerAckBeginTravel(InTravelId);
	if (InTravelId <= TravelId)
	{
		return; // A resend, or one that arrived after its travel ended.
	}
	UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	APlayerController* PC = GetPlayerController();
	if (!Subsystem || !PC)
	{
		return;
	}
	TravelId = InTravelId;
	bTravelling = true;
	Destination = Info.WorldNode;
	SourceNode = FromNode;
	ClientInfo = Info;
	ClientFromNode = FromNode;
	bClientFadeDone = false;
	bClientCopyReady = false;
	bClientReadySent = false;
	IncomingSnapshot.Reset();
	TravelStartSeconds = FPlatformTime::Seconds();
	UE_VLOG_UELOG(GetOwner(), LogMapForge, Log, TEXT("%s: travelling %s -> %s (client copy, seed %d, slot %d)"), *GetNameSafe(PC), *FromNode.ToString(), *Info.WorldNode.ToString(), Info.Seed, Info.Slot);

	bDeparted = DepartureDelay <= 0.f;
	FreezePawn(PC->GetPawn());
	Subsystem->SetLocalPlayerNodes(FromNode, Info.WorldNode);
	ScheduleDeparture(DepartureDelay);

	TWeakObjectPtr<UMapForgeTravelComponent> WeakThis(this);
	const int32 ThisTravel = InTravelId;
	Subsystem->ClientRequestInstance(Info, [WeakThis, ThisTravel](AMapForgeInstance* Instance)
	{
		if (UMapForgeTravelComponent* This = WeakThis.Get())
		{
			This->ClientOnLocalCopyReady(ThisTravel, Instance);
		}
	});
}

void UMapForgeTravelComponent::ClientOnLocalCopyReady(int32 ForTravel, AMapForgeInstance* Instance)
{
	if (!bTravelling || ForTravel != TravelId)
	{
		return;
	}
	if (!Instance)
	{
		// Report a hash that cannot match: the server answers with its layout.
		UE_VLOG_UELOG(GetOwner(), LogMapForge, Warning, TEXT("%s: local copy of %s failed; asking for the server's layout."), *GetNameSafe(GetOwner()), *Destination.ToString());
	}
	bClientCopyReady = true;
	bClientReadySent = false;
	ClientMaybeSendReady();
}

void UMapForgeTravelComponent::ClientMaybeSendReady()
{
	if (!bTravelling || !bClientFadeDone || !bClientCopyReady || bClientReadySent)
	{
		return;
	}
	const UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	const FMapForgeClientInstance* Copy = Subsystem ? Subsystem->FindClientInstance(Destination) : nullptr;
	const bool bRealized = Copy && Copy->bRealized;
	bClientReadySent = true;
	ServerReady(TravelId, bRealized ? Copy->LayoutHash : 0, bRealized ? Copy->CollisionHash : 0);
}

void UMapForgeTravelComponent::ClientSnapshotChunk_Implementation(int32 InTravelId, int32 RawSize, int32 TotalSize, const TArray<uint8>& Data)
{
	if (!bTravelling || InTravelId != TravelId || TotalSize <= 0)
	{
		return;
	}
	ServerAckSnapshotChunk(InTravelId);
	if (IncomingSnapshot.IsEmpty())
	{
		IncomingSnapshot.Reserve(TotalSize);
		UE_VLOG_UELOG(GetOwner(), LogMapForge, Log, TEXT("%s: receiving the server's layout of %s (%d KiB)."), *GetNameSafe(GetOwner()), *Destination.ToString(), TotalSize / 1024);
	}
	IncomingSnapshot.Append(Data);
	if (IncomingSnapshot.Num() < TotalSize)
	{
		return;
	}
	TSharedRef<FMapLayout> Layout = MakeShared<FMapLayout>();
	const bool bOk = IncomingSnapshot.Num() == TotalSize && UMapForgeSubsystem::DecompressLayout(IncomingSnapshot, RawSize, *Layout);
	IncomingSnapshot.Reset();
	UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	if (!bOk || !Subsystem)
	{
		UE_VLOG_UELOG(GetOwner(), LogMapForge, Error, TEXT("%s: the server's layout snapshot of %s is corrupt."), *GetNameSafe(GetOwner()), *Destination.ToString());
		bClientReadySent = true;
		ServerReady(TravelId, 0, 0); // The server gives up (second mismatch).
		return;
	}
	bClientCopyReady = false;
	bClientReadySent = false;
	TWeakObjectPtr<UMapForgeTravelComponent> WeakThis(this);
	const int32 ThisTravel = TravelId;
	Subsystem->ClientRealizeFromLayout(ClientInfo, Layout, [WeakThis, ThisTravel](AMapForgeInstance* Instance)
	{
		if (UMapForgeTravelComponent* This = WeakThis.Get())
		{
			This->ClientOnLocalCopyReady(ThisTravel, Instance);
		}
	});
}

void UMapForgeTravelComponent::ClientEndTravel_Implementation(int32 InTravelId, bool bArrived, const FString& Reason, FName Node, FVector_NetQuantize Location, FRotator Rotation)
{
	if (InTravelId != TravelId)
	{
		return;
	}
	bTravelling = false;
	APlayerController* PC = GetPlayerController();
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	UnfreezePawn(Pawn);
	if (Pawn)
	{
		// The server moved the pawn too; this saves the client a correction round trip.
		Pawn->TeleportTo(Location, Rotation, false, /*bNoCheck*/ true);
		if (UPawnMovementComponent* Movement = Pawn->GetMovementComponent())
		{
			Movement->StopMovementImmediately();
		}
		if (bArrived && PC)
		{
			PC->SetControlRotation(FRotator(0.0, Rotation.Yaw, 0.0));
		}
		UE::MapForge::TravelPrivate::SnapCamera(*Pawn);
	}
	if (UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this))
	{
		Subsystem->SetLocalPlayerNodes(Node, NAME_None);
	}
	UE_VLOG_UELOG(GetOwner(), LogMapForge, Log, TEXT("%s: %s %s after %.0f ms"), *GetNameSafe(PC), bArrived ? TEXT("arrived in") : TEXT("travel failed, back in"), *Node.ToString(), (FPlatformTime::Seconds() - TravelStartSeconds) * 1000.0);
	UE_VLOG_LOCATION(GetOwner(), LogMapForge, Log, FVector(Location), 80.f, bArrived ? FColor::Green : FColor::Red, TEXT("Travel #%d ended in %s"), InTravelId, *Node.ToString());
	EndTravelPresentation(bArrived, Reason);
}

void UMapForgeTravelComponent::TickPrewarm()
{
	const APlayerController* PC = GetPlayerController();
	const float Radius = UMapForgeSettings::Get().PrewarmRadius;
	const double Now = FPlatformTime::Seconds();
	// On the approaching player's machine and on the server (which realizes the destination too).
	if (!PC || !(PC->IsLocalPlayerController() || GetOwner()->HasAuthority()) || Radius <= 0.f || bTravelling || Now - LastPrewarmCheck < 1.0)
	{
		return;
	}
	LastPrewarmCheck = Now;
	const APawn* Pawn = PC->GetPawn();
	UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	if (!Pawn || !Subsystem)
	{
		return;
	}
	for (TActorIterator<AMapForgePortal> It(GetWorld()); It; ++It)
	{
		if (It->GetDestinationMapType() && FVector::DistSquared(It->GetActorLocation(), Pawn->GetActorLocation()) < FMath::Square(double(Radius)))
		{
			Subsystem->PrewarmMapType(It->GetDestinationMapType());
		}
	}
}

#undef LOCTEXT_NAMESPACE
