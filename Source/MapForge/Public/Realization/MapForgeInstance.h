#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "GameFramework/Actor.h"
#include "Realization/MapForgeRealizer.h"
#include "Tasks/Task.h"
#include "World/MapForgeNetTypes.h"

#include <atomic>

#include "MapForgeInstance.generated.h"

class UMapForgeMapType;
class UMapForgeTheme;
class UPrimitiveComponent;
struct FMapLayout;
struct FStreamableHandle;

/** How one realization run executes. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRealizeOptions
{
	GENERATED_BODY()

	/** Game-thread milliseconds per frame for Apply. 0 or less = unbudgeted (everything in one frame). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Realization")
	float BudgetMilliseconds = 12.f;

	/** Realizers of later stages are skipped. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Realization")
	EMapForgeRealizerStage MaxStage = EMapForgeRealizerStage::Full;

	/** Skip purely visual realizers, as a dedicated server always does (e.g. to measure the server's cost). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Realization")
	bool bSkipCosmetic = false;
};

/**
 * One live map instance in the world: the root and owner of everything realized from its layout.
 * The layout's local coordinates are relative to this actor.
 * Runs the Map Type's realizer stack (Prepare -> batched async load -> budgeted Apply -> async work) from a core ticker, so it also works in editor worlds.
 * Always transient: never saved and never duplicated into PIE.
 *
 * Spawned by the preview actor, or spawned and owned by UMapForgeSubsystem.
 * The server's instances replicate their generation inputs (NetInfo), done elements and player positions to the players in or travelling to them; clients generate and realize their own,
 * non-replicated copy from those inputs (the server actor stays empty on clients).
 */
UCLASS(NotPlaceable, Transient, NotBlueprintable)
class MAPFORGE_API AMapForgeInstance : public AActor
{
	GENERATED_BODY()

public:
	AMapForgeInstance();

	/**
	 * Tears down any previous content, then starts realizing Layout with MapType's realizer stack and theme.
	 * Returns false (and does nothing) if there is nothing to realize.
	 */
	bool StartRealization(TSharedPtr<const FMapLayout> InLayout, const UMapForgeMapType& MapType, const FMapForgeRealizeOptions& Options);

	/** Cancels a running realization and destroys all realized content. */
	void Teardown();

	/** Runs the current realization to the end on this thread (waits for Prepare, loads, applies unbudgeted, waits for async work). */
	bool FinishRealizationBlocking(double TimeoutSeconds = 60.0);

	/**
	 * One frame of the realization, exactly what the instance's core ticker does every frame (budgeted Apply, polling of tasks, loads and async work).
	 * For custom drivers and tests.
	 * Returns true when finished.
	 */
	bool StepRealization();

	bool IsRealizing() const { return Phase != EPhase::Idle && Phase != EPhase::Done; }
	bool IsRealized() const { return Phase == EPhase::Done; }

	const FMapForgeRealizationStats& GetStats() const { return Stats; }

	/** Phase and progress of the current run, for debugging: e.g. "Applying 3/9 (Prefabs)" or "done in 812 ms, 41 frames". */
	FString GetRealizationProgress() const;
	TConstArrayView<TObjectPtr<UMapForgeRealizer>> GetRealizers() const { return Realizers; }
	TSharedPtr<const FMapLayout> GetLayout() const { return Layout; }

	/** Number of components created by all realizers. */
	int32 GetRealizedComponentCount() const;

	/** Number of actors (prefabs) spawned by all realizers. */
	int32 GetRealizedActorCount() const;

	/** First realizer of this run of the given class, or null. */
	template <typename T>
	T* FindRealizer() const
	{
		for (UMapForgeRealizer* Realizer : Realizers)
		{
			if (T* Typed = Cast<T>(Realizer))
			{
				return Typed;
			}
		}
		return nullptr;
	}

	/**
	 * Every anchor of this instance, sorted by id: the layout's plus those realizers added (anchor markers in prefabs).
	 * Instance-local transforms.
	 * The Anchors realizer dispatches these to game handlers.
	 */
	void GatherAnchors(TArray<FMapAnchor>& OutAnchors) const;

	/** Map Type of the current run, or null. */
	const UMapForgeMapType* GetMapType() const { return RunMapType; }

	/** World node of the session this instance realizes (None for previews). Set by UMapForgeSubsystem. */
	FName GetWorldNode() const { return WorldNode; }
	int32 GetSlot() const { return Slot; }
	void SetSessionInfo(FName InWorldNode, int32 InSlot) { WorldNode = InWorldNode; Slot = InSlot; }

	/** Server: the inputs clients generate this instance from (replicated). */
	void SetNetInfo(const FMapForgeInstanceNetInfo& Info);
	const FMapForgeInstanceNetInfo& GetNetInfo() const { return NetInfo; }

	/**
	 * Server: marks a layout element as done, for example a camp whose enemies are dead. Every player of the instance gets to know it (minimap markers).
	 * Not saved and gone when the instance unloads: anchor handlers set it again from their session state.
	 */
	void SetElementDone(FMapForgeId ElementId, bool bDone = true);
	bool IsElementDone(FMapForgeId ElementId) const { return DoneElements.Contains(ElementId); }

	/** Server: positions of the players in this instance (UMapForgeSubsystem refreshes them). */
	void SetPlayerPositions(TArray<FMapForgePlayerPosition>&& Positions) { PlayerPositions = MoveTemp(Positions); }
	const TArray<FMapForgePlayerPosition>& GetPlayerPositions() const { return PlayerPositions; }

	/** Only to players in this instance or travelling to it (the subsystem decides). */
	virtual bool IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/**
	 * Hides or shows everything realized for this instance on this machine only (far slots would otherwise still draw: the engine has no far plane).
	 * Hidden primitives are removed from the scene; only primitives that were visible are shown again.
	 * Calling it again after more content was realized hides that too.
	 */
	void SetContentHidden(bool bHide);
	bool IsContentHidden() const { return bContentHidden; }

	/**
	 * Hash of everything realized that has collision: every collidable primitive of the instance and of its non-replicated owned actors (terrain chunks,
	 * cliffs, prefabs, collidable PCG scatter instances), quantized to 1 cm and independent of creation order.
	 * Together with the layout hash it tells whether a client moves against the same collision as the server.
	 * Valid once realized.
	 */
	uint64 ComputeCollisionHash() const;

	/** Broadcast on the game thread when a run finished (after async work). */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnRealized, AMapForgeInstance* /*Instance*/);
	FOnRealized OnRealized;

	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Destroyed() override;
	virtual void BeginDestroy() override;

private:
	enum class EPhase : uint8
	{
		Idle,
		Preparing,
		Loading,
		Applying,
		WaitingAsync,
		Done
	};

	bool TickRealization(float DeltaTime);

	/** Advances the state machine. bBlocking waits for tasks/loads instead of returning. Returns true when finished. */
	bool Step(bool bBlocking);

	void StartPrepare();
	void StartLoading();
	void Finish();
	void WaitForPrepareTasks();
	void RemoveTicker();

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMapForgeRealizer>> Realizers;

	UPROPERTY(Transient)
	TObjectPtr<UMapForgeTheme> Theme;

	UPROPERTY(Transient)
	TObjectPtr<const UMapForgeMapType> RunMapType;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Instance")
	FName WorldNode;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Instance")
	int32 Slot = INDEX_NONE;

	UFUNCTION()
	void OnRep_NetInfo();

	UPROPERTY(ReplicatedUsing = OnRep_NetInfo, Transient)
	FMapForgeInstanceNetInfo NetInfo;

	UPROPERTY(Replicated, Transient)
	TArray<FMapForgeId> DoneElements;

	UPROPERTY(Replicated, Transient)
	TArray<FMapForgePlayerPosition> PlayerPositions;

	bool bContentHidden = false;

	/** Primitives SetContentHidden(true) hid, to show exactly those again. */
	TArray<TWeakObjectPtr<UPrimitiveComponent>> HiddenPrimitives;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Instance")
	FMapForgeRealizationStats Stats;

	TSharedPtr<const FMapLayout> Layout;
	FMapForgeRealizeOptions RunOptions;
	EPhase Phase = EPhase::Idle;
	int32 ApplyIndex = 0;

	struct FPrepareOutput
	{
		TArray<FSoftObjectPath> Assets;
		TArray<FString> Messages;
		double Milliseconds = 0.0;
	};
	/** One per realizer, written by its Prepare task only. */
	TArray<TSharedRef<FPrepareOutput>> PrepareOutputs;
	TArray<UE::Tasks::FTask> PrepareTasks;
	TSharedPtr<std::atomic<bool>> CancelFlag;

	TSharedPtr<FStreamableHandle> LoadHandle;

	double RunStartSeconds = 0.0;
	double PhaseStartSeconds = 0.0;
	/** Per realizer: end of its Apply (seconds), or 0 while its async work is not being timed. */
	TArray<double> AsyncStartSeconds;

	FTSTicker::FDelegateHandle TickerHandle;
};
