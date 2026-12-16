#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Actor.h"
#include "GameplayTagContainer.h"
#include "Layout/MapForgeLayout.h"
#include "UObject/Object.h"

#include <atomic>

#include "MapForgeRealizer.generated.h"

class AMapForgeInstance;
class UMapForgeTheme;

/** How far a preview goes. Every realizer belongs to one stage; a run realizes all stages up to a maximum. */
UENUM(BlueprintType)
enum class EMapForgeRealizerStage : uint8
{
	/** The ground itself (Terrain realizer). */
	Terrain,
	/** Everything else (water, path surface, cliffs, prefabs, scatter). */
	Full
};

enum class EMapForgeApplyResult : uint8
{
	/** Call Apply again next frame. */
	Continue,
	Done
};

enum class EMapForgeThemeEntryKind : uint8
{
	Material,
	MeshSet,
	PrefabSet,
	ScatterGraph
};

/** A theme entry a realizer looks up with its current settings (see UMapForgeRealizer::GetThemeEntries). */
struct FMapForgeThemeEntryUse
{
	EMapForgeThemeEntryKind Kind = EMapForgeThemeEntryKind::Material;
	FGameplayTag Tag;
	/** The realizer still builds its content without the entry (a fallback asset, or the entry is decoration). */
	bool bOptional = false;
};

/** Inputs of Prepare. Prepare runs on a worker thread, in parallel with the other realizers' Prepare. */
class MAPFORGE_API FMapForgePrepareContext
{
public:
	FMapForgePrepareContext(const FMapLayout& InLayout, const UMapForgeTheme* InTheme, const std::atomic<bool>* InCancelFlag)
		: Layout(InLayout), Theme(InTheme), CancelFlag(InCancelFlag)
	{
	}

	const FMapLayout& Layout;

	/** May be null. Only its arrays may be read here (no loading). */
	const UMapForgeTheme* Theme;

	bool IsCancelled() const { return CancelFlag && CancelFlag->load(std::memory_order_relaxed); }

	/** Queues an asset for the run's single batched async load before Apply. */
	void RequestAsset(const FSoftObjectPath& Path)
	{
		if (Path.IsValid())
		{
			RequestedAssets.AddUnique(Path);
		}
	}

	void Warning(const FString& Message) { Messages.Add(Message); }

	TArray<FSoftObjectPath> RequestedAssets;
	TArray<FString> Messages;

private:
	const std::atomic<bool>* CancelFlag;
};

/** Inputs of Apply (game thread). */
class MAPFORGE_API FMapForgeApplyContext
{
public:
	FMapForgeApplyContext(const FMapLayout& InLayout, const UMapForgeTheme* InTheme, AMapForgeInstance& InInstance, double InSliceEndSeconds, bool bInBlocking = false)
		: Layout(InLayout), Theme(InTheme), Instance(InInstance), SliceEndSeconds(InSliceEndSeconds), bBlocking(bInBlocking)
	{
	}

	const FMapLayout& Layout;
	const UMapForgeTheme* Theme;
	AMapForgeInstance& Instance;

	/** True once this frame's budget is used up: return Continue and resume next frame. Never true when unbudgeted. */
	bool ShouldYield() const { return SliceEndSeconds > 0.0 && FPlatformTime::Seconds() >= SliceEndSeconds; }

	/** Seconds left in this frame's budget (TNumericLimits<double>::Max() when unbudgeted). */
	double GetRemainingSeconds() const { return SliceEndSeconds > 0.0 ? SliceEndSeconds - FPlatformTime::Seconds() : TNumericLimits<double>::Max(); }

	/**
	 * AMapForgeInstance::FinishRealizationBlocking: no frames pass between Apply calls, so a realizer that waits for something the world tick advances (e.g. a
	 * navigation build) must advance it itself instead of returning Continue.
	 */
	bool IsBlocking() const { return bBlocking; }

private:
	double SliceEndSeconds;
	bool bBlocking;
};

/**
 * One realization step.
 * Realizers are instanced in a Map Type's stack as templates; every run duplicates them into its AMapForgeInstance, so prepared data and created components
 * belong to one instance.
 *
 * Lifecycle: Prepare (worker thread, async-safe: read the layout, build buffers, request soft refs) -> one batched async load of all requested assets -> Apply
 * (game thread, called until Done, respects the frame budget) -> Teardown (destroys everything the realizer created).
 */
UCLASS(Abstract, EditInlineNew, DefaultToInstanced, CollapseCategories)
class MAPFORGE_API UMapForgeRealizer : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Realizer")
	bool bEnabled = true;

	/** Name for timings and messages. */
	virtual FString GetRealizerName() const;

	virtual EMapForgeRealizerStage GetStage() const { return EMapForgeRealizerStage::Full; }

	/**
	 * Purely visual content (no collision, no gameplay): skipped on a dedicated server, which runs only the realizers that create collision or gameplay actors.
	 */
	virtual bool IsCosmetic() const { return false; }

	/** Realizer classes whose Apply must finish before this one's Apply starts (if they are in the stack). */
	virtual void GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const {}

	/**
	 * Theme entries this realizer looks up whatever the layout contains.
	 * The Map Type editor reports those its theme does not have.
	 * Leave out lookups that depend on the layout (e.g. POI prefabs): warn about them in Prepare.
	 */
	virtual void GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const {}

	/**
	 * Position in UMapForgeMapType::ResetToDefaultRealizers (ascending), or INDEX_NONE to stay out of the default outdoor stack.
	 * Lets optional modules (MapForgePCG) add their realizers without the core depending on them.
	 */
	virtual int32 GetDefaultStackOrder() const { return INDEX_NONE; }

	/**
	 * Pre-warming (game thread, on the Map Type's template): add assets a realization will request that the generic soft-reference walk of the Map Type cannot
	 * see (e.g. what a PCG graph spawns).
	 * InOutPaths already holds the walk's result.
	 * Default: nothing.
	 */
	virtual void GatherPrewarmAssets(TArray<FSoftObjectPath>& InOutPaths) const {}

	/** Worker thread. Must not touch the world or create UObjects. Called once per run. */
	virtual void Prepare(FMapForgePrepareContext& Ctx) {}

	/** Game thread, after the assets requested in Prepare are loaded. Called every frame until it returns Done. */
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) { return EMapForgeApplyResult::Done; }

	/** Async work started by Apply that the run waits for (e.g. collision cooking). Polled on the game thread. */
	virtual bool IsAsyncWorkPending() const { return false; }

	/**
	 * Called before each IsAsyncWorkPending poll (game thread).
	 * Non-blocking: cheap checks only (e.g. collect levels the engine finished streaming).
	 * Blocking (AMapForgeInstance::FinishRealizationBlocking): also advance work that normally progresses through the world tick (level streaming, PCG
	 * generation).
	 */
	virtual void PumpAsyncWork(bool bBlocking) {}

	/**
	 * Anchors this realizer added on top of the layout's (e.g. anchor markers inside prefabs), instance-local like layout anchors, sorted by id.
	 * Valid until Teardown.
	 * See AMapForgeInstance::GatherAnchors.
	 */
	virtual TConstArrayView<FMapAnchor> GetRealizedAnchors() const { return {}; }

	/**
	 * Every actor this realizer owns in the world: SpawnActor's plus any others (e.g. actors anchor handlers spawned).
	 * AMapForgeInstance::SetContentHidden hides their primitives.
	 */
	virtual void GetOwnedActors(TArray<AActor*>& OutActors) const;

	/**
	 * Hides / shows content AMapForgeInstance::SetContentHidden cannot reach through components and owned actors (e.g. streamed Level Instance levels).
	 * Local to this machine.
	 * Game thread.
	 */
	virtual void SetContentHidden(bool bHide) {}

	/** Destroys every component and actor created through CreateComponent / SpawnActor and drops prepared data. Game thread. */
	virtual void Teardown();

	/** Components created by this realizer (registered scene components are attached to the instance root). */
	TConstArrayView<TObjectPtr<UActorComponent>> GetCreatedComponents() const { return CreatedComponents; }

	/** Actors spawned by this realizer (prefabs). */
	TConstArrayView<TObjectPtr<AActor>> GetSpawnedActors() const { return SpawnedActors; }

protected:
	/** Drop data built in Prepare. Called by Teardown. */
	virtual void ResetPreparedData() {}

	/**
	 * New transient component owned by the instance (scene components are attached to its root).
	 * It is not registered yet: configure it, then call RegisterComponent().
	 * Never saved and never duplicated into PIE.
	 */
	template <typename T>
	T* CreateComponent(FMapForgeApplyContext& Ctx)
	{
		return CastChecked<T>(CreateComponentOfClass(Ctx, T::StaticClass()));
	}

	UActorComponent* CreateComponentOfClass(FMapForgeApplyContext& Ctx, UClass* Class);

	/**
	 * Spawns a transient actor owned by the instance at an instance-local transform.
	 * Never saved and never duplicated into PIE; destroyed by Teardown.
	 * Returns null if the spawn failed.
	 */
	AActor* SpawnActor(FMapForgeApplyContext& Ctx, UClass* Class, const FTransform& LocalTransform, const FString& Label);

private:
	UPROPERTY(Transient)
	TArray<TObjectPtr<UActorComponent>> CreatedComponents;

	UPROPERTY(Transient)
	TArray<TObjectPtr<AActor>> SpawnedActors;
};

/** Timings of one realizer in one run. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRealizerTiming
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	FString Name;

	/** Worker-thread time of Prepare. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	double PrepareMilliseconds = 0.0;

	/** Game-thread time of all Apply slices. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	double ApplyMilliseconds = 0.0;

	/** Frames Apply was spread over. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	int32 ApplyFrames = 0;

	/** Wall time from the end of Apply until its async work (collision cooking) finished. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	double AsyncMilliseconds = 0.0;

	/** The Map Type's realizer these timings belong to (a run works on copies). */
	TWeakObjectPtr<const UMapForgeRealizer> Template;

	FString ToString() const;
};

/** Timings of one realization run. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRealizationStats
{
	GENERATED_BODY()

	/** In apply order. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	TArray<FMapForgeRealizerTiming> Realizers;

	/** Wall time of the parallel Prepare phase. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	double PrepareWallMilliseconds = 0.0;

	/** Wall time of the batched asset load. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	double LoadMilliseconds = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	int32 AssetCount = 0;

	/** Of AssetCount, how many were not in memory yet when the load started (0 = pre-warming covered everything). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	int32 ColdAssetCount = 0;

	/** Every asset the realizers requested, and the cold ones among them (for pre-warming checks). */
	TArray<FSoftObjectPath> RequestedAssets;
	TArray<FSoftObjectPath> ColdAssets;

	/** Wall time from start until everything (including async collision) finished. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	double TotalMilliseconds = 0.0;

	/** Frames from start to finish. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	int32 Frames = 0;

	/** Warnings from Prepare and Apply. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Realization")
	TArray<FString> Messages;

	/** One line per realizer plus a summary line. */
	TArray<FString> ToLines() const;
};

namespace UE::MapForge
{
	/**
	 * The order a run applies these realizers in, as indices: list order, except that a realizer waits for the ones it depends on.
	 * Realizers in a dependency cycle keep their list order.
	 * Their indices are added to OutCycles if it is set.
	 */
	MAPFORGE_API TArray<int32> GetRealizerApplyOrder(TConstArrayView<const UMapForgeRealizer*> Realizers, TArray<int32>* OutCycles = nullptr);
}
