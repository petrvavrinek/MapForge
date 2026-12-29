#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "StructUtils/InstancedStruct.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "World/MapForgeInstanceState.h"
#include "World/MapForgeNetTypes.h"
#include "World/MapForgeSessionSave.h"
#include "World/MapForgeWorldAsset.h"

#include "MapForgeSubsystem.generated.h"

class AGameModeBase;
class AMapForgeInstance;
class AMapForgePortal;
class APlayerController;
class UMapForgeMapType;
class UMapForgeTravelComponent;
struct FMapForgeCompiledGraph;
struct FMapForgeGenerateResult;
struct FMapLayout;
struct FStreamableHandle;

/** Lifecycle of a map instance on the server. */
UENUM(BlueprintType)
enum class EMapForgeInstanceLifecycle : uint8
{
	/** Seed known, nothing generated. */
	Rolled,
	/** Slot allocated; layout generation and realization running. */
	Generating,
	/** Realized, players inside or travelling in. */
	Active,
	/** Realized, nobody inside; unloaded after the dormant timeout (or when a slot is needed). */
	Dormant,
	/** Content torn down, slot freed; the state overlay is kept. Re-entering regenerates from the seed. */
	Unloaded
};

/** Read-only view of one instance of the session. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeInstanceInfo
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Session")
	FName WorldNode;

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Session")
	EMapForgeInstanceLifecycle Lifecycle = EMapForgeInstanceLifecycle::Rolled;

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Session")
	int32 Seed = 0;

	/** INDEX_NONE when no slot is allocated. */
	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Session")
	int32 Slot = INDEX_NONE;

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Session")
	int32 PlayerCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Session")
	int32 TravellerCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "MapForge|Session")
	TObjectPtr<AMapForgeInstance> Instance;

	/** Of the last generated layout (0 before the first generation). */
	uint64 LayoutHash = 0;

	FString ToString() const;
};

/** Internal record of one world node of the session. */
USTRUCT()
struct FMapForgeInstanceRecord
{
	GENERATED_BODY()

	FMapForgeRolledNode Node;

	EMapForgeInstanceLifecycle Lifecycle = EMapForgeInstanceLifecycle::Rolled;
	int32 Slot = INDEX_NONE;

	UPROPERTY()
	TObjectPtr<AMapForgeInstance> Instance;

	/** Keeps the layout alive while realized. */
	TSharedPtr<FMapForgeGenerateResult> Result;

	/** Hash of the first generation: every regeneration must match it (determinism check). */
	uint64 FirstLayoutHash = 0;
	uint64 LayoutHash = 0;

	/** AMapForgeInstance::ComputeCollisionHash of the realized instance. */
	uint64 CollisionHash = 0;

	/** Compressed layout snapshot for clients whose hash did not match (built on demand, dropped on unload). */
	TSharedPtr<TArray<uint8>> Snapshot;
	int32 SnapshotRawSize = 0;
	TArray<TFunction<void(TSharedPtr<const TArray<uint8>>, int32)>> SnapshotWaiters;

	UPROPERTY()
	FMapForgeInstanceState State;

	/** Layout hash from a loaded save, checked against the first generation after loading (0 = nothing to check). */
	uint64 SavedLayoutHash = 0;

	/** The first generation after loading did not match the save: the graph changed, saved positions in this node are not trusted. */
	bool bLayoutChangedSinceSave = false;

	TArray<TWeakObjectPtr<APlayerController>> Players;
	TArray<TWeakObjectPtr<APlayerController>> Travellers;

	double DormantSince = 0.0;
	int32 GenerationId = 0;

	TArray<TFunction<void(AMapForgeInstance*)>> Waiters;
};

/** A client's local copy of an instance (clients generate and realize every instance they enter themselves). */
USTRUCT()
struct FMapForgeClientInstance
{
	GENERATED_BODY()

	UPROPERTY()
	FMapForgeInstanceNetInfo Info;

	UPROPERTY()
	TObjectPtr<AMapForgeInstance> Instance;

	/** Keeps the layout alive while realized. */
	TSharedPtr<const FMapLayout> Layout;

	int32 GenerationId = 0;
	bool bRealized = false;
	bool bFromSnapshot = false;
	uint64 LayoutHash = 0;
	uint64 CollisionHash = 0;

	/** When the local player stopped needing it (0 while needed). */
	double UnusedSince = 0.0;

	TArray<TFunction<void(AMapForgeInstance*)>> Waiters;
};

/**
 * Owns the MapForge session of a world: the rolled world, instances and their slots and lifecycle, the state overlay, anchor handlers and portal travel.
 * The session is server-owned (standalone counts as server).
 */
UCLASS()
class MAPFORGE_API UMapForgeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	static UMapForgeSubsystem* Get(const UObject* WorldContext);

	// Session

	/** Rolls the world and starts a session (server / standalone). Ends a running one first. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|Session")
	bool StartSession(UMapForgeWorldAsset* WorldAsset, int32 WorldSeed);

	/** StartSession, with changes to the world. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|Session")
	bool StartSessionWithOptions(UMapForgeWorldAsset* WorldAsset, int32 WorldSeed, const FMapForgeSessionOptions& Options);

	/**
	 * Replaces the world around the players (server / standalone).
	 * Persistent nodes that both worlds have, with the same id, Map Type and variables, keep their seed and state, and their instance when it is loaded.
	 * Every other map is unloaded and its state forgotten.
	 * Players stay where they are, so every player must be in a map that is kept, and nobody may be travelling.
	 * Returns false with a reason, and changes nothing, when that is not so or the world has errors.
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|Session")
	bool StartNextSession(UMapForgeWorldAsset* WorldAsset, int32 WorldSeed, const FMapForgeSessionOptions& Options, FString& OutReason);

	/** Unloads every instance and forgets the state. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|Session")
	void EndSession();

	UFUNCTION(BlueprintPure, Category = "MapForge|Session")
	bool HasSession() const { return WorldAsset != nullptr; }

	UMapForgeWorldAsset* GetWorldAsset() const { return WorldAsset; }
	const FMapForgeRolledWorld& GetRolledWorld() const { return Rolled; }
	const FMapForgeSessionOptions& GetSessionOptions() const { return SessionOptions; }

	/** Sends every player to the start node (their PlayerStart anchors). Called after StartSession by the starter. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|Session")
	void SendAllPlayersToStart();

	// Instances

	/**
	 * Makes sure the node's instance is realized: Active/Dormant instances answer at once, others get a slot and are generated (worker thread) and realized
	 * (budgeted).
	 * OnReady gets the instance, or null if it failed (unknown node, generation failed, or no slot free under the live-instance cap).
	 * Server / standalone.
	 */
	void RequestInstance(FName WorldNode, TFunction<void(AMapForgeInstance*)> OnReady);

	/** RequestInstance, generating and realizing on this thread. For tests and tools. */
	AMapForgeInstance* RequestInstanceBlocking(FName WorldNode, double TimeoutSeconds = 120.0);

	/** Tears the instance down now (state is kept). */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|Session")
	void UnloadInstance(FName WorldNode);

	UFUNCTION(BlueprintPure, Category = "MapForge|Session")
	AMapForgeInstance* GetInstance(FName WorldNode) const;

	UFUNCTION(BlueprintPure, Category = "MapForge|Session")
	FMapForgeInstanceInfo GetInstanceInfo(FName WorldNode) const;

	/** Every node of the session, in rolled order. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Session")
	TArray<FMapForgeInstanceInfo> GetAllInstanceInfos() const;

	/** World origin of a slot. */
	FVector GetSlotOrigin(int32 Slot) const;

	/** Slots in use, ascending. */
	TArray<int32> GetUsedSlots() const;

	/** The node whose instance this instance actor is, or None. */
	FName FindNodeOfInstance(const AMapForgeInstance* Instance) const;

	// Players

	/** Moves the player's membership to WorldNode (None = no instance). Drives Active/Dormant. */
	void SetPlayerInstance(APlayerController* Player, FName WorldNode);

	/** Server: whether the node has a slot or can get one without unloading a map somebody is in. */
	bool HasSlotFor(FName WorldNode) const;

	UFUNCTION(BlueprintPure, Category = "MapForge|Session")
	FName GetPlayerInstance(const APlayerController* Player) const;

	/** A travelling player keeps its destination alive (counts as being in it). */
	void AddTraveller(APlayerController* Player, FName WorldNode);
	void RemoveTraveller(APlayerController* Player, FName WorldNode);

	/** Creates the travel component on a player controller if it has none. */
	UMapForgeTravelComponent* EnsureTravelComponent(APlayerController* Player);

	// Portals and travel

	/** Where a portal of a node leads, or null (sealed). */
	const FMapForgeRolledLink* FindLink(FName FromNode, FName FromPortal) const;

	/** True if all conditions of the link are met. Instigator may be null (display state). */
	bool AreLinkConditionsMet(const FMapForgeRolledLink& Link, const APlayerController* Instigator, FString* OutReason = nullptr) const;

	/**
	 * Evaluates link conditions (FMapForgeLinkCondition structs) as if in a portal of WorldNode.
	 * Lets game code reuse the conditions for its own locks (doors, chests, shrines).
	 * OutReason collects the descriptions of the unmet ones.
	 */
	bool AreConditionsMet(TConstArrayView<FInstancedStruct> Conditions, FName WorldNode, const APlayerController* Instigator, FString* OutReason = nullptr) const;

	/**
	 * Server side of using a portal: validates range, link and conditions, applies the travel policy and starts the travel of every traveller.
	 * Returns false with a reason if refused.
	 */
	bool UsePortal(APlayerController* Player, AMapForgePortal* Portal, FString& OutReason);

	/**
	 * World transform a player arrives at in a realized instance: the PortalArrival anchor of ArrivalPortal, or (None / missing) the PlayerStart anchors
	 * (ArrivalIndex picks one), else the portal itself, else the map centre.
	 * On the ground.
	 * False if the instance is not realized.
	 */
	bool GetArrivalTransform(FName WorldNode, FName ArrivalPortal, int32 ArrivalIndex, FTransform& OutTransform) const;

	/** Re-evaluates the locked state of every live portal (after state or flags changed). */
	void RefreshPortals();

	/**
	 * Party travel with a ready check (server): every player is asked; when all accept, everyone travels the link.
	 * A decline or the timeout cancels it.
	 * Portal (optional) is the one they leave through: it plays its effect and delays the departure.
	 * Returns false if one is already running.
	 */
	bool StartReadyCheck(APlayerController* Instigator, const FMapForgeRolledLink& Link, AMapForgePortal* Portal = nullptr);

	/** A player's answer to the running ready check (server). */
	void AnswerReadyCheck(APlayerController* Player, bool bAccept);

	bool IsReadyCheckRunning() const { return ReadyCheck.bActive; }

	/**
	 * Starts async loading what a realization of the Map Type may need (portal pre-warming; see UMapForgeMapType::GatherPrewarmAssets).
	 * Runs in rounds, so assets referenced by soft-referenced data assets are loaded too.
	 * Kept loaded for 2 minutes after the last request.
	 */
	void PrewarmMapType(const UMapForgeMapType* MapType);

	/** Pre-warming of the Map Type was requested and every round finished loading. */
	bool IsPrewarmComplete(const UMapForgeMapType* MapType) const;

	// Networking

	/** What a client needs to generate the node's instance itself (server). */
	FMapForgeInstanceNetInfo MakeNetInfo(FName WorldNode) const;

	/** Server's collision hash of a realized instance (0 if not realized). */
	uint64 GetCollisionHash(FName WorldNode) const;

	/**
	 * Compressed snapshot of the node's realized layout (elements + heightfield), for a client whose layout hash did not match (server).
	 * Built once per realization.
	 */
	TSharedPtr<const TArray<uint8>> GetLayoutSnapshot(FName WorldNode, int32& OutRawSize);

	/** Same, built on a worker thread; OnReady runs on the game thread (null on failure). */
	void RequestLayoutSnapshot(FName WorldNode, TFunction<void(TSharedPtr<const TArray<uint8>> /*Snapshot*/, int32 /*RawSize*/)> OnReady);

	static TArray<uint8> CompressLayout(const FMapLayout& Layout, int32& OutRawSize);
	static bool DecompressLayout(TConstArrayView<uint8> Compressed, int32 RawSize, FMapLayout& OutLayout);

	/**
	 * Client: makes sure a local copy of the instance described by Info is generated and realized (reused if one with the same inputs exists).
	 * OnReady gets it, or null on failure.
	 */
	void ClientRequestInstance(const FMapForgeInstanceNetInfo& Info, TFunction<void(AMapForgeInstance*)> OnReady);

	/** Client: replaces the local copy with one realized from the server's layout (hash mismatch fallback). */
	void ClientRealizeFromLayout(const FMapForgeInstanceNetInfo& Info, TSharedRef<const FMapLayout> Layout, TFunction<void(AMapForgeInstance*)> OnReady);

	const FMapForgeClientInstance* FindClientInstance(FName WorldNode) const;

	/** Client: a replicated server instance (re)sent its inputs; refreshes the local copy if the local player is there. */
	void ClientOnInstanceInfo(const FMapForgeInstanceNetInfo& Info);

	/** Server: whether the node's instance replicates to Player (it is in it or travelling to it). */
	bool IsInstanceRelevantTo(FName WorldNode, const APlayerController* Player) const;

	/** Client: where the local player is and is travelling to; drives visibility and the teardown of other copies. */
	void SetLocalPlayerNodes(FName Current, FName Destination);

	/** Client: the node the local player is in, and the one it travels to (see SetLocalPlayerNodes). */
	FName GetLocalPlayerNode() const { return LocalCurrentNode; }
	FName GetLocalDestinationNode() const { return LocalDestinationNode; }

	// State overlay

	const FMapForgeInstanceState* GetInstanceState(FName WorldNode) const;

	UFUNCTION(BlueprintPure, Category = "MapForge|State")
	FInstancedStruct GetElementState(FName WorldNode, FMapForgeId ElementId) const;

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|State")
	void SetElementState(FName WorldNode, FMapForgeId ElementId, const FInstancedStruct& State);

	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|State")
	void SetFlag(FName WorldNode, FName Flag, bool bSet = true);

	UFUNCTION(BlueprintPure, Category = "MapForge|State")
	bool HasFlag(FName WorldNode, FName Flag) const;

	// Saving

	/**
	 * Writes the running session into OutSave: world, seed, every node's state overlay and where each player is.
	 * Returns false without a session.
	 * Server / standalone.
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|Save")
	bool ExportSession(FMapForgeSessionSave& OutSave) const;

	/**
	 * Ends the running session and starts the saved one: same world and seed, the saved state overlays, and (bRestorePlayers) every player back where it was.
	 * Saved players are matched by GetPlayerSaveKey; players without a match take the remaining saved places in order, the rest go to the start node.
	 * Players that join later are matched by key too.
	 * State of nodes that no longer exist or use another Map Type is dropped with a warning.
	 * Returns false if the world asset cannot be loaded or the session does not start.
	 * Server / standalone.
	 */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|Save")
	bool ImportSession(const FMapForgeSessionSave& Save, bool bRestorePlayers = true);

	/** ExportSession into a UMapForgeSaveGame written to the slot (synchronous). */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|Save")
	bool SaveSessionToSlot(const FString& SlotName, int32 UserIndex = 0);

	/** Reads a UMapForgeSaveGame from the slot (synchronous) and imports it. Returns false if the slot is missing or holds no MapForge session. */
	UFUNCTION(BlueprintCallable, BlueprintAuthorityOnly, Category = "MapForge|Save")
	bool LoadSessionFromSlot(const FString& SlotName, int32 UserIndex = 0, bool bRestorePlayers = true);

	/** Identifies a player across sessions: its unique net id, else "Player<index>" (index among the world's player controllers). */
	static FString GetPlayerSaveKey(const APlayerController* Player);

	/** Hash of a rolled world's node ids, Map Types and seeds. */
	static uint64 ComputeWorldHash(const FMapForgeRolledWorld& World);

	/** True if the node's first generation after loading a save differed from the saved layout (the graph changed). */
	bool DidLayoutChangeSinceSave(FName WorldNode) const;

	// Anchor handlers

	/** Handler (implementing MapForgeAnchorHandler) for Tag and its children. Map Type handler sets take precedence. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Anchor")
	void RegisterAnchorHandler(FGameplayTag Tag, UObject* Handler);

	UFUNCTION(BlueprintCallable, Category = "MapForge|Anchor")
	void UnregisterAnchorHandler(FGameplayTag Tag);

	/** The Map Type's handler set first, then registered handlers; the most specific tag wins within each. */
	UObject* FindAnchorHandler(const UMapForgeMapType* MapType, const FGameplayTag& Tag) const;

	// Events

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnInstanceLayoutReady, FName /*WorldNode*/, const FMapLayout& /*Layout*/);
	FOnInstanceLayoutReady OnInstanceLayoutReady;

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnInstanceRealized, FName /*WorldNode*/, AMapForgeInstance* /*Instance*/);
	FOnInstanceRealized OnInstanceRealized;

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnPlayerEnteredInstance, APlayerController* /*Player*/, FName /*WorldNode*/);
	FOnPlayerEnteredInstance OnPlayerEnteredInstance;

	DECLARE_MULTICAST_DELEGATE_ThreeParams(FOnPortalUsed, APlayerController* /*Player*/, AMapForgePortal* /*Portal*/, const FMapForgeRolledLink& /*Link*/);
	FOnPortalUsed OnPortalUsed;

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnInstanceStateChanged, FName /*WorldNode*/, FMapForgeId /*ElementId (invalid for flags)*/);
	FOnInstanceStateChanged OnInstanceStateChanged;

	/** After ImportSession restored the state overlays, before any player travels. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnSessionImported, const FMapForgeSessionSave& /*Save*/);
	FOnSessionImported OnSessionImported;

	/** After StartNextSession replaced the world. */
	DECLARE_MULTICAST_DELEGATE(FOnNextSessionStarted);
	FOnNextSessionStarted OnNextSessionStarted;

private:
	FMapForgeInstanceRecord* FindRecord(FName WorldNode);
	const FMapForgeInstanceRecord* FindRecord(FName WorldNode) const;

	bool IsLive(const FMapForgeInstanceRecord& Record) const;

	/** Logs the problems of the world. False if it has errors. */
	bool CheckWorld(const UMapForgeWorldAsset& World) const;

	/** Lowest free slot; unloads the least recently used Dormant instance when the cap is reached. INDEX_NONE if full. */
	int32 AllocateSlot(FName ForNode);

	/** Starts generation of a record that has a slot. bBlocking runs everything on this thread. */
	void StartGeneration(FMapForgeInstanceRecord& Record, bool bBlocking);
	void OnGenerationComplete(FName WorldNode, int32 GenerationId, TSharedRef<FMapForgeGenerateResult> Result, bool bBlocking);
	void OnRealized(AMapForgeInstance* Instance);
	void FailRecord(FMapForgeInstanceRecord& Record);
	void Unload(FMapForgeInstanceRecord& Record);

	/** Portals of every live instance. */
	void ForEachPortal(TFunctionRef<void(AMapForgePortal&)> Visit) const;

	/** Active <-> Dormant from the member and traveller counts. */
	void UpdateLifecycle(FMapForgeInstanceRecord& Record);

	/** Hides every instance the local players are not in (or travelling to). */
	void UpdateLocalVisibility();

	/** The Map Type's graph with its values and Extra (a world node's) on top. Compiled once per Map Type; the values are applied to that. */
	TSharedPtr<const FMapForgeCompiledGraph> GetCompiledGraph(const UMapForgeMapType* MapType, const FMapForgeVariableOverrides& Extra);

	void HandlePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer);

	/** Spawns a (non-replicated unless bReplicated) instance actor at Origin and starts realizing Layout into it. */
	AMapForgeInstance* SpawnInstanceActor(FName WorldNode, int32 Slot, const FVector& Origin, bool bReplicated);

	void DestroyLooseActorsInSlot(int32 Slot);

	FMapForgeClientInstance* FindClientInstanceMutable(FName WorldNode);
	void ClientStartRealization(FMapForgeClientInstance& Client, TSharedRef<const FMapLayout> Layout, bool bFromSnapshot);
	void ClientOnGenerated(FName WorldNode, int32 GenerationId, TSharedRef<FMapForgeGenerateResult> Result);
	void ClientOnRealized(AMapForgeInstance* Instance);
	void ClientFail(FName WorldNode);
	void ClientTeardown(FMapForgeClientInstance& Client);
	void TickClientInstances();

	/** Server: tells every instance where its players are (AMapForgeInstance::GetPlayerPositions). */
	void UpdatePlayerPositions();
	double LastPlayerPositionsSeconds = 0.0;
	void TickReadyCheck();
	void FinishReadyCheck(bool bPassed, const FString& Reason);

	/** Sends Player to its saved place; false if PendingPlayerRestores has nothing for it (by key, or any entry when bAnyEntry). */
	bool RestorePlayer(APlayerController* Player, bool bAnyEntry, int32 ArrivalIndex);

	/** After a generation that follows a load: drops element state whose id is no longer in the layout if the layout changed. */
	void CheckLayoutAgainstSave(FMapForgeInstanceRecord& Record, const FMapLayout& Layout);

	UPROPERTY(Transient)
	TObjectPtr<UMapForgeWorldAsset> WorldAsset;

	FMapForgeRolledWorld Rolled;
	FMapForgeSessionOptions SessionOptions;

	/** One per rolled node, in rolled order. */
	UPROPERTY(Transient)
	TArray<FMapForgeInstanceRecord> Records;

	UPROPERTY(Transient)
	TMap<FGameplayTag, TObjectPtr<UObject>> RegisteredHandlers;

	TMap<TObjectKey<UMapForgeMapType>, TSharedPtr<const FMapForgeCompiledGraph>> CompiledGraphs;

	int32 NextGenerationId = 0;
	FDelegateHandle PostLoginHandle;

	/** Client side: local copies of instances. */
	UPROPERTY(Transient)
	TArray<FMapForgeClientInstance> ClientInstances;

	FName LocalCurrentNode;
	FName LocalDestinationNode;

	struct FReadyCheckState
	{
		bool bActive = false;
		FMapForgeRolledLink Link;
		TWeakObjectPtr<APlayerController> Instigator;
		TWeakObjectPtr<AMapForgePortal> Portal;
		TArray<TWeakObjectPtr<APlayerController>> Participants;
		TArray<TWeakObjectPtr<APlayerController>> Accepted;
		double Deadline = 0.0;
	};
	FReadyCheckState ReadyCheck;

	/** Saved players not yet placed after ImportSession, in save order. */
	TArray<FMapForgeSavedPlayer> PendingPlayerRestores;

	struct FPrewarm
	{
		/** One per round; holding them keeps the assets loaded. */
		TArray<TSharedPtr<FStreamableHandle>> Handles;
		TSet<FSoftObjectPath> Requested;
		double LastRequestSeconds = 0.0;
		bool bComplete = false;
	};
	void StartPrewarmRound(const UMapForgeMapType* MapType);
	TMap<TObjectKey<UMapForgeMapType>, FPrewarm> Prewarms;
};
