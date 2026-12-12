#include "Realization/MapForgeInstance.h"

#include "Async/TaskGraphInterfaces.h"
#include "Engine/StreamableManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Hash/CityHash.h"
#include "Engine/World.h"
#include "MapForgeSubsystem.h"
#include "Net/UnrealNetwork.h"
#include "GameFramework/PlayerController.h"
#include "Layout/MapForgeLayout.h"
#include "MapForgeMapType.h"
#include "MapForgeModule.h"
#include "Realization/MapForgeTheme.h"
#include "Debug/MapForgeStats.h"
#include "Stats/DynamicStats.h"

namespace UE::MapForge::Private
{
	/** Own streamable manager: works without an Asset Manager (commandlets, tests). */
	FStreamableManager& GetRealizationStreamableManager()
	{
		static FStreamableManager Manager;
		return Manager;
	}

	/** Async work (collision cooking) that never finishes must not block the run forever. */
	constexpr double AsyncWorkTimeoutSeconds = 60.0;

	/** `stat MapForge` entry of one realizer class's Apply (created once per class, game thread only). */
	TStatId GetApplyStatId(const UMapForgeRealizer& Realizer)
	{
#if STATS
		static TMap<TObjectKey<UClass>, TStatId> StatIds;
		if (const TStatId* Found = StatIds.Find(Realizer.GetClass()))
		{
			return *Found;
		}
		const TStatId StatId = FDynamicStats::CreateStatId<FStatGroup_STATGROUP_MapForge>(FString::Printf(TEXT("Apply %s"), *Realizer.GetRealizerName()));
		StatIds.Add(Realizer.GetClass(), StatId);
		return StatId;
#else
		return TStatId();
#endif
	}
}

AMapForgeInstance::AMapForgeInstance()
{
	PrimaryActorTick.bCanEverTick = false;
	SetCanBeDamaged(false);
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent->SetMobility(EComponentMobility::Movable);
	// Replicated only when the subsystem spawns a session instance on a server (SetReplicates before BeginPlay).
	bReplicates = false;
	bAlwaysRelevant = false;
	SetNetUpdateFrequency(1.f);
}

void AMapForgeInstance::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AMapForgeInstance, NetInfo);
}

void AMapForgeInstance::SetNetInfo(const FMapForgeInstanceNetInfo& Info)
{
	NetInfo = Info;
	WorldNode = Info.WorldNode;
	Slot = Info.Slot;
	ForceNetUpdate();
}

void AMapForgeInstance::OnRep_NetInfo()
{
	WorldNode = NetInfo.WorldNode;
	Slot = NetInfo.Slot;
	if (UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this))
	{
		Subsystem->ClientOnInstanceInfo(NetInfo);
	}
}

bool AMapForgeInstance::IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const
{
	const UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	return Subsystem && Subsystem->IsInstanceRelevantTo(WorldNode, Cast<APlayerController>(RealViewer));
}

bool AMapForgeInstance::StartRealization(TSharedPtr<const FMapLayout> InLayout, const UMapForgeMapType& MapType, const FMapForgeRealizeOptions& Options)
{
	check(IsInGameThread());
	Teardown();
	if (!InLayout.IsValid())
	{
		return false;
	}

	// Enabled realizers of the requested stages, in stack order.
	TArray<UMapForgeRealizer*> Selected;
	for (UMapForgeRealizer* Template : MapType.Realizers)
	{
		// A dedicated server renders nothing: purely visual realizers are skipped there.
		const bool bSkipCosmetic = Options.bSkipCosmetic || GetNetMode() == NM_DedicatedServer;
		if (Template && Template->bEnabled && Template->GetStage() <= Options.MaxStage && !(Template->IsCosmetic() && bSkipCosmetic))
		{
			Selected.Add(Template);
		}
	}
	if (Selected.IsEmpty())
	{
		return false;
	}

	// Apply order: stack order, except that a realizer waits for its dependencies (stable Kahn).
	const int32 Num = Selected.Num();
	TArray<TArray<int32>> DependsOn;
	DependsOn.SetNum(Num);
	for (int32 I = 0; I < Num; ++I)
	{
		TArray<TSubclassOf<UMapForgeRealizer>> Classes;
		Selected[I]->GetDependencies(Classes);
		for (int32 J = 0; J < Num; ++J)
		{
			if (I != J && Classes.ContainsByPredicate([&](const TSubclassOf<UMapForgeRealizer>& C) { return C && Selected[J]->IsA(C); }))
			{
				DependsOn[I].Add(J);
			}
		}
	}
	TArray<int32> Order;
	TArray<bool> Placed;
	Placed.Init(false, Num);
	while (Order.Num() < Num)
	{
		int32 Next = INDEX_NONE;
		for (int32 I = 0; I < Num && Next == INDEX_NONE; ++I)
		{
			if (!Placed[I] && !DependsOn[I].ContainsByPredicate([&Placed](int32 J) { return !Placed[J]; }))
			{
				Next = I;
			}
		}
		if (Next == INDEX_NONE)
		{
			Next = Placed.IndexOfByKey(false);
			UE_LOG(LogMapForge, Warning, TEXT("%s: realizer dependency cycle at '%s'; using stack order."), *GetActorNameOrLabel(), *Selected[Next]->GetRealizerName());
		}
		Placed[Next] = true;
		Order.Add(Next);
	}

	Layout = MoveTemp(InLayout);
	Theme = MapType.Theme;
	RunMapType = &MapType;
	RunOptions = Options;
	Stats = FMapForgeRealizationStats();
	for (const int32 Index : Order)
	{
		UMapForgeRealizer* Copy = DuplicateObject<UMapForgeRealizer>(Selected[Index], this);
		Copy->ClearFlags(RF_Transactional | RF_Public | RF_ArchetypeObject);
		Copy->SetFlags(RF_Transient | RF_DuplicateTransient);
		Realizers.Add(Copy);
		FMapForgeRealizerTiming& Timing = Stats.Realizers.AddDefaulted_GetRef();
		Timing.Name = Copy->GetRealizerName();
	}
	AsyncStartSeconds.Init(0.0, Realizers.Num());

	RunStartSeconds = FPlatformTime::Seconds();
	StartPrepare();
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &AMapForgeInstance::TickRealization));
	return true;
}

void AMapForgeInstance::StartPrepare()
{
	Phase = EPhase::Preparing;
	PhaseStartSeconds = FPlatformTime::Seconds();
	CancelFlag = MakeShared<std::atomic<bool>>(false);
	PrepareOutputs.Reset();
	PrepareTasks.Reset();

	for (UMapForgeRealizer* Realizer : Realizers)
	{
		TSharedRef<FPrepareOutput> Output = MakeShared<FPrepareOutput>();
		PrepareOutputs.Add(Output);
		// The realizer is kept alive by Realizers; Teardown and BeginDestroy wait for these tasks.
		PrepareTasks.Add(UE::Tasks::Launch(TEXT("MapForgeRealizerPrepare"),
			[Realizer, Output, LayoutRef = Layout.ToSharedRef(), ThemePtr = Theme.Get(), Cancel = CancelFlag]()
			{
				TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("MapForge Prepare %s"), *Realizer->GetRealizerName()));
				const double Start = FPlatformTime::Seconds();
				FMapForgePrepareContext Ctx(*LayoutRef, ThemePtr, Cancel.Get());
				Realizer->Prepare(Ctx);
				Output->Assets = MoveTemp(Ctx.RequestedAssets);
				Output->Messages = MoveTemp(Ctx.Messages);
				Output->Milliseconds = (FPlatformTime::Seconds() - Start) * 1000.0;
			}));
	}
}

void AMapForgeInstance::StartLoading()
{
	TArray<FSoftObjectPath> Assets;
	for (int32 I = 0; I < PrepareOutputs.Num(); ++I)
	{
		const FPrepareOutput& Output = *PrepareOutputs[I];
		Stats.Realizers[I].PrepareMilliseconds = Output.Milliseconds;
		for (const FString& Message : Output.Messages)
		{
			Stats.Messages.Add(FString::Printf(TEXT("%s: %s"), *Stats.Realizers[I].Name, *Message));
		}
		for (const FSoftObjectPath& Path : Output.Assets)
		{
			Assets.AddUnique(Path);
		}
	}
	PrepareOutputs.Reset();
	PrepareTasks.Reset();
	Stats.PrepareWallMilliseconds = (FPlatformTime::Seconds() - PhaseStartSeconds) * 1000.0;
	Stats.AssetCount = Assets.Num();
	Stats.RequestedAssets = Assets;
	Stats.ColdAssets.Reset();
	for (const FSoftObjectPath& Path : Assets)
	{
		if (!Path.ResolveObject())
		{
			Stats.ColdAssets.Add(Path);
		}
	}
	Stats.ColdAssetCount = Stats.ColdAssets.Num();

	Phase = EPhase::Loading;
	PhaseStartSeconds = FPlatformTime::Seconds();
	if (!Assets.IsEmpty())
	{
		// One batched request for the whole run.
		LoadHandle = UE::MapForge::Private::GetRealizationStreamableManager().RequestAsyncLoad(MoveTemp(Assets), FStreamableDelegate(),
			FStreamableManager::AsyncLoadHighPriority, /*bManageActiveHandle*/ false, /*bStartStalled*/ false, TEXT("MapForgeRealization"));
	}
}

bool AMapForgeInstance::TickRealization(float DeltaTime)
{
	// The world can be torn down without this actor getting EndPlay (e.g. it never began play).
	const UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown || IsActorBeingDestroyed())
	{
		TickerHandle.Reset();
		return false;
	}
	if (StepRealization())
	{
		TickerHandle.Reset();
		return false; // Removes the ticker.
	}
	return true;
}

bool AMapForgeInstance::StepRealization()
{
	if (!IsRealizing())
	{
		return true;
	}
	++Stats.Frames;
	return Step(/*bBlocking*/ false);
}

bool AMapForgeInstance::FinishRealizationBlocking(double TimeoutSeconds)
{
	const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	while (IsRealizing())
	{
		if (Step(/*bBlocking*/ true))
		{
			break;
		}
		if (FPlatformTime::Seconds() > Deadline)
		{
			return false;
		}
	}
	RemoveTicker();
	return IsRealized();
}

FString AMapForgeInstance::GetRealizationProgress() const
{
	switch (Phase)
	{
	case EPhase::Idle: return TEXT("idle");
	case EPhase::Preparing: return FString::Printf(TEXT("preparing (%d realizers)"), Realizers.Num());
	case EPhase::Loading: return FString::Printf(TEXT("loading %d asset(s), %d cold"), Stats.AssetCount, Stats.ColdAssetCount);
	case EPhase::Applying:
		return FString::Printf(TEXT("applying %d/%d (%s)"), ApplyIndex + 1, Realizers.Num(),
			Realizers.IsValidIndex(ApplyIndex) && Realizers[ApplyIndex] ? *Realizers[ApplyIndex]->GetRealizerName() : TEXT("-"));
	case EPhase::WaitingAsync:
	{
		TArray<FString> Pending;
		for (int32 I = 0; I < Realizers.Num(); ++I)
		{
			if (AsyncStartSeconds.IsValidIndex(I) && AsyncStartSeconds[I] > 0.0 && Realizers[I])
			{
				Pending.Add(Realizers[I]->GetRealizerName());
			}
		}
		return FString::Printf(TEXT("waiting for async work (%s)"), *FString::Join(Pending, TEXT(", ")));
	}
	case EPhase::Done: return FString::Printf(TEXT("done in %.0f ms, %d frames"), Stats.TotalMilliseconds, Stats.Frames);
	}
	return FString();
}

bool AMapForgeInstance::Step(bool bBlocking)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MapForgeRealizationStep);
	SCOPE_CYCLE_COUNTER(STAT_MapForge_RealizationStep);
	check(IsInGameThread());
	const bool bUnbudgeted = bBlocking || RunOptions.BudgetMilliseconds <= 0.f;
	if (!bUnbudgeted)
	{
		SET_FLOAT_STAT(STAT_MapForge_RealizationBudgetMs, RunOptions.BudgetMilliseconds);
	}

	for (;;)
	{
		switch (Phase)
		{
		case EPhase::Preparing:
			if (!bBlocking && PrepareTasks.ContainsByPredicate([](const UE::Tasks::FTask& T) { return !T.IsCompleted(); }))
			{
				return false;
			}
			WaitForPrepareTasks();
			if (CancelFlag && CancelFlag->load())
			{
				return true;
			}
			StartLoading();
			break;

		case EPhase::Loading:
			if (LoadHandle && !LoadHandle->HasLoadCompleted())
			{
				if (!bUnbudgeted)
				{
					return false;
				}
				TRACE_CPUPROFILER_EVENT_SCOPE(MapForgeWaitForAssets);
				LoadHandle->WaitUntilComplete();
			}
			Stats.LoadMilliseconds = (FPlatformTime::Seconds() - PhaseStartSeconds) * 1000.0;
			Phase = EPhase::Applying;
			ApplyIndex = 0;
			break;

		case EPhase::Applying:
		{
			// Async work of earlier realizers can finish while later ones apply: time it when it does.
			for (int32 I = 0; I < ApplyIndex; ++I)
			{
				if (AsyncStartSeconds[I] > 0.0 && !Realizers[I]->IsAsyncWorkPending())
				{
					Stats.Realizers[I].AsyncMilliseconds = (FPlatformTime::Seconds() - AsyncStartSeconds[I]) * 1000.0;
					AsyncStartSeconds[I] = 0.0;
				}
			}
			const double SliceEnd = bUnbudgeted ? 0.0 : FPlatformTime::Seconds() + RunOptions.BudgetMilliseconds / 1000.0;
			while (Realizers.IsValidIndex(ApplyIndex))
			{
				UMapForgeRealizer* Realizer = Realizers[ApplyIndex];
				FMapForgeRealizerTiming& Timing = Stats.Realizers[ApplyIndex];
				FMapForgeApplyContext Ctx(*Layout, Theme, *this, SliceEnd, bBlocking);
				const double Start = FPlatformTime::Seconds();
				EMapForgeApplyResult Result;
				{
					TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(*FString::Printf(TEXT("MapForge Apply %s"), *Realizer->GetRealizerName()));
					FScopeCycleCounter ApplyCounter(UE::MapForge::Private::GetApplyStatId(*Realizer));
					Result = Realizer->Apply(Ctx);
				}
				const double End = FPlatformTime::Seconds();
				Timing.ApplyMilliseconds += (End - Start) * 1000.0;
				INC_FLOAT_STAT_BY(STAT_MapForge_RealizationApplyMs, float((End - Start) * 1000.0));
				++Timing.ApplyFrames;
				if (Result == EMapForgeApplyResult::Done)
				{
					// Only realizers that started async work are timed until it finishes.
					AsyncStartSeconds[ApplyIndex] = Realizer->IsAsyncWorkPending() ? End : 0.0;
					++ApplyIndex;
					if (Ctx.ShouldYield())
					{
						return false;
					}
				}
				else if (!bBlocking)
				{
					return false; // Budget used up; resume next frame.
				}
			}
			Phase = EPhase::WaitingAsync;
			PhaseStartSeconds = FPlatformTime::Seconds();
			break;
		}

		case EPhase::WaitingAsync:
		{
			const double Now = FPlatformTime::Seconds();
			bool bPending = false;
			for (int32 I = 0; I < Realizers.Num(); ++I)
			{
				if (AsyncStartSeconds[I] <= 0.0)
				{
					continue;
				}
				Realizers[I]->PumpAsyncWork(bBlocking);
				if (Realizers[I]->IsAsyncWorkPending())
				{
					bPending = true;
				}
				else
				{
					Stats.Realizers[I].AsyncMilliseconds = (Now - AsyncStartSeconds[I]) * 1000.0;
					AsyncStartSeconds[I] = 0.0;
				}
			}
			if (bPending && Now - PhaseStartSeconds < UE::MapForge::Private::AsyncWorkTimeoutSeconds)
			{
				if (!bBlocking)
				{
					return false;
				}
				// Async physics cooking finishes through game-thread tasks; streaming and PCG were pumped above.
				FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
				FPlatformProcess::Sleep(0.001f);
				break;
			}
			if (bPending)
			{
				Stats.Messages.Add(TEXT("Timed out waiting for async work (collision cooking)."));
			}
			Finish();
			return true;
		}

		case EPhase::Idle:
		case EPhase::Done:
		default:
			return true;
		}
	}
}

void AMapForgeInstance::Finish()
{
	Phase = EPhase::Done;
	Stats.Frames = FMath::Max(Stats.Frames, 1); // A blocking run counts as one frame.
	Stats.TotalMilliseconds = (FPlatformTime::Seconds() - RunStartSeconds) * 1000.0;
	for (const FString& Message : Stats.Messages)
	{
		UE_LOG(LogMapForge, Warning, TEXT("%s: %s"), *GetActorNameOrLabel(), *Message);
	}
	OnRealized.Broadcast(this);
}

void AMapForgeInstance::WaitForPrepareTasks()
{
	if (!PrepareTasks.IsEmpty())
	{
		UE::Tasks::Wait(PrepareTasks);
	}
}

void AMapForgeInstance::RemoveTicker()
{
	if (TickerHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickerHandle);
		TickerHandle.Reset();
	}
}

void AMapForgeInstance::Teardown()
{
	check(IsInGameThread());
	RemoveTicker();
	if (CancelFlag)
	{
		CancelFlag->store(true);
	}
	WaitForPrepareTasks();
	PrepareTasks.Reset();
	PrepareOutputs.Reset();
	CancelFlag.Reset();
	if (LoadHandle)
	{
		LoadHandle->CancelHandle();
		LoadHandle.Reset();
	}
	for (int32 I = Realizers.Num() - 1; I >= 0; --I)
	{
		if (Realizers[I])
		{
			Realizers[I]->Teardown();
		}
	}
	Realizers.Reset();
	AsyncStartSeconds.Reset();
	Theme = nullptr;
	RunMapType = nullptr;
	Layout.Reset();
	HiddenPrimitives.Reset();
	Phase = EPhase::Idle;
	ApplyIndex = 0;
}

int32 AMapForgeInstance::GetRealizedComponentCount() const
{
	int32 Count = 0;
	for (const UMapForgeRealizer* Realizer : Realizers)
	{
		Count += Realizer ? Realizer->GetCreatedComponents().Num() : 0;
	}
	return Count;
}

int32 AMapForgeInstance::GetRealizedActorCount() const
{
	int32 Count = 0;
	for (const UMapForgeRealizer* Realizer : Realizers)
	{
		Count += Realizer ? Realizer->GetSpawnedActors().Num() : 0;
	}
	return Count;
}

void AMapForgeInstance::SetContentHidden(bool bHide)
{
	check(IsInGameThread());
	bContentHidden = bHide;
	if (bHide)
	{
		auto HideActor = [this](AActor* Actor)
		{
			TInlineComponentArray<UPrimitiveComponent*> Primitives(Actor);
			for (UPrimitiveComponent* Primitive : Primitives)
			{
				// Only what is visible now; called again after more content arrived, it hides just the new parts.
				if (Primitive && Primitive->IsVisible())
				{
					Primitive->SetVisibility(false);
					HiddenPrimitives.Add(Primitive);
				}
			}
		};
		HideActor(this);
		TArray<AActor*> Actors;
		for (UMapForgeRealizer* Realizer : Realizers)
		{
			if (Realizer)
			{
				Actors.Reset();
				Realizer->GetOwnedActors(Actors);
				for (AActor* Actor : Actors)
				{
					HideActor(Actor);
				}
				Realizer->SetContentHidden(true);
			}
		}
	}
	else
	{
		for (const TWeakObjectPtr<UPrimitiveComponent>& Weak : HiddenPrimitives)
		{
			if (UPrimitiveComponent* Primitive = Weak.Get())
			{
				Primitive->SetVisibility(true);
			}
		}
		HiddenPrimitives.Reset();
		for (UMapForgeRealizer* Realizer : Realizers)
		{
			if (Realizer)
			{
				Realizer->SetContentHidden(false);
			}
		}
	}
}

namespace UE::MapForge::Private
{
	/** Appends a transform quantized to 1 cm / 1e-4 (rotation, scale), relative to the instance. */
	void AppendQuantized(TArray<int64>& Out, const FTransform& Relative)
	{
		const FVector L = Relative.GetLocation();
		const FQuat Q = Relative.GetRotation().GetNormalized();
		// q and -q are the same rotation: make w non-negative.
		const double Sign = Q.W < 0.0 ? -1.0 : 1.0;
		const FVector S = Relative.GetScale3D();
		for (const double V : { L.X, L.Y, L.Z })
		{
			Out.Add(FMath::RoundToInt64(V));
		}
		for (const double V : { Q.X * Sign, Q.Y * Sign, Q.Z * Sign, Q.W * Sign, S.X, S.Y, S.Z })
		{
			Out.Add(FMath::RoundToInt64(V * 10000.0));
		}
	}

	uint64 HashName(const FString& Text)
	{
		const FTCHARToUTF8 Utf8(*Text);
		return CityHash64(Utf8.Get(), Utf8.Length());
	}
}

uint64 AMapForgeInstance::ComputeCollisionHash() const
{
	using namespace UE::MapForge::Private;
	const FTransform InstanceTransform = GetActorTransform();
	TArray<uint64> Entries;
	TArray<int64> Buffer;
	auto AddPrimitive = [&](const UPrimitiveComponent* Primitive)
	{
		if (!Primitive || !Primitive->IsCollisionEnabled() || Primitive->GetCollisionResponseToChannel(ECC_Pawn) != ECR_Block)
		{
			return;
		}
		Buffer.Reset();
		Buffer.Add(int64(HashName(Primitive->GetClass()->GetName())));
		if (const UStaticMeshComponent* StaticMesh = Cast<UStaticMeshComponent>(Primitive))
		{
			Buffer.Add(int64(HashName(GetPathNameSafe(StaticMesh->GetStaticMesh()))));
		}
		AppendQuantized(Buffer, Primitive->GetComponentTransform().GetRelativeTransform(InstanceTransform));
		if (const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Primitive))
		{
			// Instances in canonical order (their creation order can differ between machines).
			TArray<uint64> InstanceHashes;
			TArray<int64> One;
			for (int32 I = 0; I < Instanced->GetInstanceCount(); ++I)
			{
				FTransform World;
				if (Instanced->GetInstanceTransform(I, World, /*bWorldSpace*/ true))
				{
					One.Reset();
					AppendQuantized(One, World.GetRelativeTransform(InstanceTransform));
					InstanceHashes.Add(CityHash64(reinterpret_cast<const char*>(One.GetData()), One.Num() * sizeof(int64)));
				}
			}
			InstanceHashes.Sort();
			Buffer.Add(int64(CityHash64(reinterpret_cast<const char*>(InstanceHashes.GetData()), InstanceHashes.Num() * sizeof(uint64))));
		}
		else if (const UDynamicMeshComponent* Dynamic = Cast<UDynamicMeshComponent>(Primitive))
		{
			// Terrain chunks follow the heightfield (already in the layout hash): their local bounds are enough here.
			const FBox Box = Dynamic->GetLocalBounds().GetBox();
			for (const double V : { Box.Min.X, Box.Min.Y, Box.Min.Z, Box.Max.X, Box.Max.Y, Box.Max.Z })
			{
				Buffer.Add(FMath::RoundToInt64(V));
			}
		}
		Entries.Add(CityHash64(reinterpret_cast<const char*>(Buffer.GetData()), Buffer.Num() * sizeof(int64)));
	};

	TInlineComponentArray<UPrimitiveComponent*> Primitives(this);
	for (const UPrimitiveComponent* Primitive : Primitives)
	{
		AddPrimitive(Primitive);
	}
	TArray<AActor*> Actors;
	for (const UMapForgeRealizer* Realizer : Realizers)
	{
		if (Realizer)
		{
			Realizer->GetOwnedActors(Actors);
		}
	}
	for (const AActor* Actor : Actors)
	{
		// Replicated actors (portals, anchor gameplay actors) exist only once, on the server.
		if (Actor && !Actor->GetIsReplicated())
		{
			TInlineComponentArray<UPrimitiveComponent*> ActorPrimitives(Actor);
			for (const UPrimitiveComponent* Primitive : ActorPrimitives)
			{
				AddPrimitive(Primitive);
			}
		}
	}
	Entries.Sort();
	return Entries.IsEmpty() ? 0 : CityHash64(reinterpret_cast<const char*>(Entries.GetData()), Entries.Num() * sizeof(uint64));
}

void AMapForgeInstance::GatherAnchors(TArray<FMapAnchor>& OutAnchors) const
{
	OutAnchors.Reset();
	if (Layout.IsValid())
	{
		OutAnchors.Append(Layout->Anchors);
	}
	for (const UMapForgeRealizer* Realizer : Realizers)
	{
		if (Realizer)
		{
			OutAnchors.Append(Realizer->GetRealizedAnchors().GetData(), Realizer->GetRealizedAnchors().Num());
		}
	}
	OutAnchors.StableSort([](const FMapAnchor& A, const FMapAnchor& B) { return A.Id < B.Id; });
}

void AMapForgeInstance::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Teardown();
	Super::EndPlay(EndPlayReason);
}

void AMapForgeInstance::Destroyed()
{
	Teardown();
	Super::Destroyed();
}

void AMapForgeInstance::BeginDestroy()
{
	// Only stop background work here: components are being destroyed with the actor anyway.
	RemoveTicker();
	if (CancelFlag)
	{
		CancelFlag->store(true);
	}
	WaitForPrepareTasks();
	PrepareTasks.Reset();
	Super::BeginDestroy();
}
