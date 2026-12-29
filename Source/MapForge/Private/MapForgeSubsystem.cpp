#include "MapForgeSubsystem.h"

#include "Anchors/MapForgeAnchorHandler.h"
#include "Async/Async.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/Info.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "GameplayTagsManager.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeMapType.h"
#include "MapForgeModule.h"
#include "MapForgeSettings.h"
#include "Minimap/MapForgeMinimapSubsystem.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_Portals.h"
#include "Tasks/Task.h"
#include "Engine/StreamableManager.h"
#include "Misc/Compression.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Realization/MapForgeTheme.h"
#include "UObject/PropertyIterator.h"
#include "UObject/UnrealType.h"
#include "Util/MapForgeNodeUtil.h"
#include "World/MapForgeLinkConditions.h"
#include "World/MapForgePortal.h"
#include "World/MapForgeTravelComponent.h"
#include "Debug/MapForgeDebug.h"
#include "Debug/MapForgeStats.h"
#include "VisualLogger/VisualLogger.h"

FString FMapForgeInstanceInfo::ToString() const
{
	static const TCHAR* Names[] = { TEXT("Rolled"), TEXT("Generating"), TEXT("Active"), TEXT("Dormant"), TEXT("Unloaded") };
	return FString::Printf(TEXT("%-24s %-10s seed %10d  slot %2d  players %d  travellers %d  hash %s"), *WorldNode.ToString(),
		Names[FMath::Clamp(int32(Lifecycle), 0, 4)], Seed, Slot, PlayerCount, TravellerCount,
		LayoutHash ? *UE::MapForge::LayoutHashToString(LayoutHash) : TEXT("-"));
}

// Subsystem basics

void UMapForgeSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	PostLoginHandle = FGameModeEvents::GameModePostLoginEvent.AddUObject(this, &UMapForgeSubsystem::HandlePostLogin);
	UE_LOG(LogMapForge, Verbose, TEXT("UMapForgeSubsystem initialized for world '%s'."), *GetNameSafe(GetWorld()));
}

void UMapForgeSubsystem::Deinitialize()
{
	FGameModeEvents::GameModePostLoginEvent.Remove(PostLoginHandle);
	EndSession();
	for (FMapForgeClientInstance& Client : ClientInstances)
	{
		ClientTeardown(Client);
	}
	ClientInstances.Reset();
	Prewarms.Reset();
	Super::Deinitialize();
}

bool UMapForgeSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UMapForgeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMapForgeSubsystem, STATGROUP_Tickables);
}

UMapForgeSubsystem* UMapForgeSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UMapForgeSubsystem>() : nullptr;
}

void UMapForgeSubsystem::Tick(float DeltaTime)
{
	SCOPE_CYCLE_COUNTER(STAT_MapForge_SubsystemTick);
	Super::Tick(DeltaTime);
#if STATS
	{
		int32 Live = 0, Generating = 0, Realizing = 0, Travellers = 0;
		for (const FMapForgeInstanceRecord& Record : Records)
		{
			Live += IsLive(Record) ? 1 : 0;
			Generating += Record.Lifecycle == EMapForgeInstanceLifecycle::Generating ? 1 : 0;
			Realizing += Record.Instance && Record.Instance->IsRealizing() ? 1 : 0;
			Travellers += Record.Travellers.Num();
		}
		for (const FMapForgeClientInstance& Client : ClientInstances)
		{
			Realizing += Client.Instance && Client.Instance->IsRealizing() ? 1 : 0;
		}
		INC_DWORD_STAT_BY(STAT_MapForge_LiveInstances, Live);
		INC_DWORD_STAT_BY(STAT_MapForge_GeneratingInstances, Generating);
		INC_DWORD_STAT_BY(STAT_MapForge_ClientInstances, ClientInstances.Num());
		INC_DWORD_STAT_BY(STAT_MapForge_RealizingInstances, Realizing);
		INC_DWORD_STAT_BY(STAT_MapForge_Travellers, Travellers);
		INC_DWORD_STAT_BY(STAT_MapForge_Prewarms, Prewarms.Num());
	}
#endif
	TickClientInstances();
	const double NowSeconds = FPlatformTime::Seconds();
	for (auto It = Prewarms.CreateIterator(); It; ++It)
	{
		if (NowSeconds - It.Value().LastRequestSeconds > 120.0)
		{
			It.RemoveCurrent(); // Releases the handle: the assets may unload again.
		}
	}
	if (!HasSession())
	{
		UpdateLocalVisibility();
		return;
	}
	if (NowSeconds - LastPlayerPositionsSeconds > 0.5)
	{
		LastPlayerPositionsSeconds = NowSeconds;
		UpdatePlayerPositions();
	}
	TickReadyCheck();
	const double Now = FPlatformTime::Seconds();
	const double Timeout = UMapForgeSettings::Get().DormantTimeoutSeconds;
	for (FMapForgeInstanceRecord& Record : Records)
	{
		// Players that logged out leave their instance.
		UpdateLifecycle(Record);
		if (Record.Lifecycle == EMapForgeInstanceLifecycle::Dormant && Now - Record.DormantSince >= Timeout)
		{
			UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Instance %s: dormant for %.0f s, unloading."), *Record.Node.Id.ToString(), Now - Record.DormantSince);
			Unload(Record);
		}
	}
	UpdateLocalVisibility();
}

// Session

bool UMapForgeSubsystem::CheckWorld(const UMapForgeWorldAsset& World) const
{
	TArray<FString> Errors;
	TArray<FString> Warnings;
	World.Validate(Errors, Warnings);
	for (const FString& W : Warnings)
	{
		UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("%s: %s"), *World.GetName(), *W);
	}
	for (const FString& E : Errors)
	{
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("%s: %s"), *World.GetName(), *E);
	}
	return Errors.IsEmpty();
}

bool UMapForgeSubsystem::StartSession(UMapForgeWorldAsset* InWorldAsset, int32 WorldSeed)
{
	return StartSessionWithOptions(InWorldAsset, WorldSeed, FMapForgeSessionOptions());
}

bool UMapForgeSubsystem::StartSessionWithOptions(UMapForgeWorldAsset* InWorldAsset, int32 WorldSeed, const FMapForgeSessionOptions& Options)
{
	// A copy: the caller may pass the options of the session that ends here.
	const FMapForgeSessionOptions NewOptions = Options;
	EndSession();
	if (!InWorldAsset)
	{
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("StartSession: no World asset."));
		return false;
	}
	if (!CheckWorld(*InWorldAsset))
	{
		return false;
	}

	WorldAsset = InWorldAsset;
	SessionOptions = NewOptions;
	Rolled = InWorldAsset->RollWithOptions(WorldSeed, SessionOptions);
	Records.Reset();
	Records.Reserve(Rolled.Nodes.Num()); // Never grows afterwards: records are referenced while callbacks are pending.
	for (const FMapForgeRolledNode& Node : Rolled.Nodes)
	{
		FMapForgeInstanceRecord& Record = Records.AddDefaulted_GetRef();
		Record.Node = Node;
	}
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("MapForge session started: %s\n%s"), *InWorldAsset->GetName(), *Rolled.ToString());
	return true;
}

bool UMapForgeSubsystem::StartNextSession(UMapForgeWorldAsset* InWorldAsset, int32 WorldSeed, const FMapForgeSessionOptions& Options, FString& OutReason)
{
	check(IsInGameThread());
	OutReason.Reset();
	const UWorld* World = GetWorld();
	if (!HasSession() || !World || World->GetNetMode() == NM_Client)
	{
		OutReason = TEXT("No MapForge session is running here.");
		return false;
	}
	if (ReadyCheck.bActive)
	{
		OutReason = TEXT("A ready check is running.");
		return false;
	}
	if (!InWorldAsset || !CheckWorld(*InWorldAsset))
	{
		OutReason = InWorldAsset ? FString::Printf(TEXT("The world %s has errors."), *InWorldAsset->GetName()) : FString(TEXT("No World asset."));
		return false;
	}

	const FMapForgeSessionOptions NewOptions = Options;
	FMapForgeRolledWorld Next = InWorldAsset->RollWithOptions(WorldSeed, NewOptions);
	TArray<FName> Kept;
	for (const FMapForgeInstanceRecord& Record : Records)
	{
		const FMapForgeRolledNode* Node = Record.Node.bPersistent ? Next.FindNode(Record.Node.Id) : nullptr;
		if (Node && Node->bPersistent && Node->MapType == Record.Node.MapType && Node->VariableOverrides == Record.Node.VariableOverrides)
		{
			Kept.Add(Record.Node.Id);
		}
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		const UMapForgeTravelComponent* Travel = PC ? PC->FindComponentByClass<UMapForgeTravelComponent>() : nullptr;
		if (Travel && Travel->IsTravelling())
		{
			OutReason = FString::Printf(TEXT("%s is travelling."), *PC->GetName());
			return false;
		}
		const FName Node = GetPlayerInstance(PC);
		if (!Node.IsNone() && !Kept.Contains(Node))
		{
			OutReason = FString::Printf(TEXT("%s is in %s, which is not kept."), *PC->GetName(), *Node.ToString());
			return false;
		}
	}

	for (FMapForgeInstanceRecord& Record : Records)
	{
		if (!Kept.Contains(Record.Node.Id))
		{
			Unload(Record);
		}
	}
	// Generation that still runs for an unloaded map finds no record that waits for it: generation ids are never used twice.
	TArray<FMapForgeInstanceRecord> Previous = MoveTemp(Records);
	Records.Reset();
	Records.Reserve(Next.Nodes.Num());
	for (FMapForgeRolledNode& Node : Next.Nodes)
	{
		FMapForgeInstanceRecord& Record = Records.AddDefaulted_GetRef();
		if (Kept.Contains(Node.Id))
		{
			Record = MoveTemp(*Previous.FindByPredicate([&Node](const FMapForgeInstanceRecord& R) { return R.Node.Id == Node.Id; }));
			Node.Seed = Record.Node.Seed;
		}
		Record.Node = Node;
	}
	WorldAsset = InWorldAsset;
	SessionOptions = NewOptions;
	Rolled = MoveTemp(Next);
	CompiledGraphs.Reset();
	// Places in maps that are gone. Those players join the party instead.
	PendingPlayerRestores.RemoveAll([&Kept](const FMapForgeSavedPlayer& Player) { return !Kept.Contains(Player.WorldNode); });
	if (UMapForgeMinimapSubsystem* Minimap = World->GetSubsystem<UMapForgeMinimapSubsystem>())
	{
		Minimap->KeepExploration(Kept);
	}
	ForEachPortal([](AMapForgePortal& Portal) { Portal.RefreshLink(); });
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("MapForge session goes on in the next world: %s, %d map(s) kept.\n%s"), *InWorldAsset->GetName(), Kept.Num(), *Rolled.ToString());
	OnNextSessionStarted.Broadcast();
	return true;
}

void UMapForgeSubsystem::EndSession()
{
	for (FMapForgeInstanceRecord& Record : Records)
	{
		Unload(Record);
	}
	Records.Reset();
	PendingPlayerRestores.Reset();
	ReadyCheck = FReadyCheckState();
	Rolled = FMapForgeRolledWorld();
	SessionOptions = FMapForgeSessionOptions();
	WorldAsset = nullptr;
	CompiledGraphs.Reset();
	if (UMapForgeMinimapSubsystem* Minimap = GetWorld()->GetSubsystem<UMapForgeMinimapSubsystem>())
	{
		Minimap->ResetExploration();
	}
}

void UMapForgeSubsystem::SendAllPlayersToStart()
{
	if (!HasSession())
	{
		return;
	}
	const FName Start = WorldAsset->GetStartNode();
	int32 Index = 0;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (APlayerController* PC = It->Get())
		{
			if (GetPlayerInstance(PC).IsNone())
			{
				EnsureTravelComponent(PC)->StartTravel(Start, NAME_None, Index);
			}
			++Index;
		}
	}
}

void UMapForgeSubsystem::HandlePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer)
{
	if (!HasSession() || !GameMode || GameMode->GetWorld() != GetWorld() || !NewPlayer)
	{
		return;
	}
	// A player of a loaded save returns to its saved place.
	if (RestorePlayer(NewPlayer, /*bAnyEntry*/ false, GetWorld()->GetNumPlayerControllers() - 1))
	{
		return;
	}
	// Late joiners go where the party is (the first player already in a map), else to the start.
	FName Target = WorldAsset->GetStartNode();
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* Other = It->Get();
		const FName OtherNode = Other && Other != NewPlayer ? GetPlayerInstance(Other) : NAME_None;
		if (!OtherNode.IsNone())
		{
			Target = OtherNode;
			break;
		}
	}
	EnsureTravelComponent(NewPlayer)->StartTravel(Target, NAME_None, GetWorld()->GetNumPlayerControllers() - 1);
}

// Records and slots

FMapForgeInstanceRecord* UMapForgeSubsystem::FindRecord(FName WorldNode)
{
	return Records.FindByPredicate([WorldNode](const FMapForgeInstanceRecord& R) { return R.Node.Id == WorldNode; });
}

const FMapForgeInstanceRecord* UMapForgeSubsystem::FindRecord(FName WorldNode) const
{
	return Records.FindByPredicate([WorldNode](const FMapForgeInstanceRecord& R) { return R.Node.Id == WorldNode; });
}

bool UMapForgeSubsystem::IsLive(const FMapForgeInstanceRecord& Record) const
{
	return Record.Lifecycle == EMapForgeInstanceLifecycle::Generating || Record.Lifecycle == EMapForgeInstanceLifecycle::Active
		|| Record.Lifecycle == EMapForgeInstanceLifecycle::Dormant;
}

FVector UMapForgeSubsystem::GetSlotOrigin(int32 Slot) const
{
	const UMapForgeSettings& Settings = UMapForgeSettings::Get();
	const int32 Width = FMath::Max(Settings.SlotGridWidth, 1);
	// Column +1: the host level's own content around the world origin stays out of every slot.
	return FVector(double(Slot % Width + 1) * Settings.SlotSpacing, double(Slot / Width) * Settings.SlotSpacing, 0.0);
}

TArray<int32> UMapForgeSubsystem::GetUsedSlots() const
{
	TArray<int32> Slots;
	for (const FMapForgeInstanceRecord& Record : Records)
	{
		if (Record.Slot != INDEX_NONE)
		{
			Slots.Add(Record.Slot);
		}
	}
	Slots.Sort();
	return Slots;
}

bool UMapForgeSubsystem::HasSlotFor(FName WorldNode) const
{
	const FMapForgeInstanceRecord* Own = FindRecord(WorldNode);
	if ((Own && Own->Slot != INDEX_NONE) || GetUsedSlots().Num() < FMath::Max(UMapForgeSettings::Get().MaxLiveInstances, 1))
	{
		return true;
	}
	return Records.ContainsByPredicate([WorldNode](const FMapForgeInstanceRecord& Record)
	{
		return Record.Lifecycle == EMapForgeInstanceLifecycle::Dormant && Record.Node.Id != WorldNode;
	});
}

int32 UMapForgeSubsystem::AllocateSlot(FName ForNode)
{
	const int32 Max = FMath::Max(UMapForgeSettings::Get().MaxLiveInstances, 1);
	if (GetUsedSlots().Num() >= Max)
	{
		FMapForgeInstanceRecord* Oldest = nullptr;
		for (FMapForgeInstanceRecord& Record : Records)
		{
			if (Record.Lifecycle == EMapForgeInstanceLifecycle::Dormant && Record.Node.Id != ForNode && (!Oldest || Record.DormantSince < Oldest->DormantSince))
			{
				Oldest = &Record;
			}
		}
		if (!Oldest)
		{
			UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("No slot for %s: %d instances are live (cap %d) and none is dormant."), *ForNode.ToString(), GetUsedSlots().Num(), Max);
			return INDEX_NONE;
		}
		UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Instance cap %d reached: unloading the least recently used dormant instance %s."), Max, *Oldest->Node.Id.ToString());
		Unload(*Oldest);
	}
	const TArray<int32> Used = GetUsedSlots();
	int32 Slot = 0;
	while (Used.Contains(Slot))
	{
		++Slot;
	}
	return Slot;
}

FName UMapForgeSubsystem::FindNodeOfInstance(const AMapForgeInstance* Instance) const
{
	for (const FMapForgeInstanceRecord& Record : Records)
	{
		if (Instance && Record.Instance == Instance)
		{
			return Record.Node.Id;
		}
	}
	return NAME_None;
}

AMapForgeInstance* UMapForgeSubsystem::GetInstance(FName WorldNode) const
{
	const FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	return Record ? Record->Instance.Get() : nullptr;
}

FMapForgeInstanceInfo UMapForgeSubsystem::GetInstanceInfo(FName WorldNode) const
{
	FMapForgeInstanceInfo Info;
	Info.WorldNode = WorldNode;
	if (const FMapForgeInstanceRecord* Record = FindRecord(WorldNode))
	{
		Info.Lifecycle = Record->Lifecycle;
		Info.Seed = Record->Node.Seed;
		Info.Slot = Record->Slot;
		Info.Instance = Record->Instance;
		Info.LayoutHash = Record->LayoutHash;
		for (const TWeakObjectPtr<APlayerController>& P : Record->Players)
		{
			Info.PlayerCount += P.IsValid() ? 1 : 0;
		}
		for (const TWeakObjectPtr<APlayerController>& P : Record->Travellers)
		{
			Info.TravellerCount += P.IsValid() ? 1 : 0;
		}
	}
	return Info;
}

TArray<FMapForgeInstanceInfo> UMapForgeSubsystem::GetAllInstanceInfos() const
{
	TArray<FMapForgeInstanceInfo> Infos;
	for (const FMapForgeInstanceRecord& Record : Records)
	{
		Infos.Add(GetInstanceInfo(Record.Node.Id));
	}
	return Infos;
}

// Generation and realization

TSharedPtr<const FMapForgeCompiledGraph> UMapForgeSubsystem::GetCompiledGraph(const UMapForgeMapType* MapType, const FMapForgeVariableOverrides& Extra)
{
	if (!MapType || !MapType->Graph)
	{
		return nullptr;
	}
	TArray<FMapForgeDiagnostic> Diagnostics;
	TSharedPtr<const FMapForgeCompiledGraph> Compiled = CompiledGraphs.FindRef(MapType);
	if (!Compiled)
	{
		Compiled = MapType->Graph->Compile(Diagnostics);
		if (Compiled)
		{
			CompiledGraphs.Add(MapType, Compiled);
		}
	}
	if (Compiled)
	{
		Compiled = FMapForgeCompiler::ApplyOverrides(Compiled.ToSharedRef(), MapType->CombineOverrides(Extra), Diagnostics);
	}
	UE::MapForge::LogDiagnostics(Diagnostics, FString::Printf(TEXT("%s compile: "), *MapType->GetName()));
	return Compiled;
}

void UMapForgeSubsystem::RequestInstance(FName WorldNode, TFunction<void(AMapForgeInstance*)> OnReady)
{
	check(IsInGameThread());
	FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	if (!Record)
	{
		UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("RequestInstance: '%s' is not a node of the session."), *WorldNode.ToString());
		OnReady(nullptr);
		return;
	}
	switch (Record->Lifecycle)
	{
	case EMapForgeInstanceLifecycle::Active:
	case EMapForgeInstanceLifecycle::Dormant:
		OnReady(Record->Instance);
		return;
	case EMapForgeInstanceLifecycle::Generating:
		Record->Waiters.Add(MoveTemp(OnReady));
		return;
	case EMapForgeInstanceLifecycle::Rolled:
	case EMapForgeInstanceLifecycle::Unloaded:
	default:
	{
		const int32 Slot = AllocateSlot(WorldNode);
		if (Slot == INDEX_NONE)
		{
			OnReady(nullptr);
			return;
		}
		Record->Slot = Slot;
		Record->Waiters.Add(MoveTemp(OnReady));
		StartGeneration(*Record, /*bBlocking*/ false);
		return;
	}
	}
}

AMapForgeInstance* UMapForgeSubsystem::RequestInstanceBlocking(FName WorldNode, double TimeoutSeconds)
{
	check(IsInGameThread());
	FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	if (!Record)
	{
		return nullptr;
	}
	if (Record->Lifecycle == EMapForgeInstanceLifecycle::Generating)
	{
		// Restart the pending run on this thread (its async result is ignored: the generation id changes).
		if (Record->Instance)
		{
			Record->Instance->FinishRealizationBlocking(TimeoutSeconds);
			return Record->Instance->IsRealized() ? Record->Instance.Get() : nullptr;
		}
		StartGeneration(*Record, /*bBlocking*/ true);
		return Record->Instance && Record->Instance->IsRealized() ? Record->Instance.Get() : nullptr;
	}
	if (Record->Lifecycle == EMapForgeInstanceLifecycle::Active || Record->Lifecycle == EMapForgeInstanceLifecycle::Dormant)
	{
		return Record->Instance;
	}
	const int32 Slot = AllocateSlot(WorldNode);
	if (Slot == INDEX_NONE)
	{
		return nullptr;
	}
	Record->Slot = Slot;
	StartGeneration(*Record, /*bBlocking*/ true);
	return Record->Instance && Record->Instance->IsRealized() ? Record->Instance.Get() : nullptr;
}

void UMapForgeSubsystem::StartGeneration(FMapForgeInstanceRecord& Record, bool bBlocking)
{
	const UMapForgeMapType* MapType = Record.Node.MapType;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = GetCompiledGraph(MapType, Record.Node.VariableOverrides);
	if (!Compiled)
	{
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("Instance %s: Map Type '%s' has no graph that compiles."), *Record.Node.Id.ToString(), *GetNameSafe(MapType));
		FailRecord(Record);
		return;
	}
	Record.Lifecycle = EMapForgeInstanceLifecycle::Generating;
	Record.GenerationId = ++NextGenerationId;
	UE_VLOG(this, LogMapForge, Log, TEXT("Instance %s: generating %s, seed %d, slot %d%s."), *Record.Node.Id.ToString(), *GetNameSafe(MapType), Record.Node.Seed, Record.Slot,
		bBlocking ? TEXT(" (blocking)") : TEXT(""));

	FMapForgeGenerateRequest Request;
	Request.Graph = Compiled;
	Request.Seed = Record.Node.Seed;
	Request.MapTypeId = MapType->GetMapTypeId();
	Request.MaxAttempts = MapType->MaxAttempts;

	const FName Node = Record.Node.Id;
	const int32 GenerationId = Record.GenerationId;
	if (bBlocking)
	{
		OnGenerationComplete(Node, GenerationId, MakeShared<FMapForgeGenerateResult>(FMapForgeExecutor::Generate(Request)), true);
		return;
	}
	TWeakObjectPtr<UMapForgeSubsystem> WeakThis(this);
	UE::Tasks::Launch(TEXT("MapForgeInstanceGenerate"), [Request = MoveTemp(Request), WeakThis, Node, GenerationId]()
	{
		TSharedRef<FMapForgeGenerateResult> Result = MakeShared<FMapForgeGenerateResult>(FMapForgeExecutor::Generate(Request));
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Node, GenerationId, Result]()
		{
			if (UMapForgeSubsystem* This = WeakThis.Get())
			{
				This->OnGenerationComplete(Node, GenerationId, Result, false);
			}
		});
	});
}

void UMapForgeSubsystem::OnGenerationComplete(FName WorldNode, int32 GenerationId, TSharedRef<FMapForgeGenerateResult> Result, bool bBlocking)
{
	FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	UWorld* World = GetWorld();
	if (!Record || Record->GenerationId != GenerationId || Record->Lifecycle != EMapForgeInstanceLifecycle::Generating || !World || World->bIsTearingDown)
	{
		return; // Superseded, unloaded or the session ended meanwhile.
	}
	if (!Result->IsSuccess())
	{
		UE::MapForge::LogDiagnostics(Result->Diagnostics, FString::Printf(TEXT("Instance %s: "), *WorldNode.ToString()));
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("Instance %s: generation %s after %d attempt(s) (seed %d)."), *WorldNode.ToString(),
			UE::MapForge::GenerateStatusToString(Result->Status), Result->Attempts, Record->Node.Seed);
		FailRecord(*Record);
		return;
	}

	Record->Result = Result;
	Record->LayoutHash = Result->Layout.Header.LayoutHash;
	if (Record->FirstLayoutHash == 0)
	{
		Record->FirstLayoutHash = Record->LayoutHash;
	}
	else if (Record->FirstLayoutHash != Record->LayoutHash)
	{
		// Same seed, same graph: must be the same layout. Never ignored.
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("Instance %s: regenerated layout hash %s differs from the first generation %s (seed %d). Generation is not deterministic."),
			*WorldNode.ToString(), *UE::MapForge::LayoutHashToString(Record->LayoutHash), *UE::MapForge::LayoutHashToString(Record->FirstLayoutHash), Record->Node.Seed);
	}
	CheckLayoutAgainstSave(*Record, Result->Layout);
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Instance %s: layout %s in %.1f ms (%d attempt(s)), realizing in slot %d."), *WorldNode.ToString(),
		*UE::MapForge::LayoutHashToString(Record->LayoutHash), Result->TotalMilliseconds, Result->Attempts, Record->Slot);
	UE_VLOG_BOX(this, LogMapForge, Log, FBox::BuildAABB(GetSlotOrigin(Record->Slot), FVector(UMapForgeSettings::Get().SlotSpacing * 0.5, UMapForgeSettings::Get().SlotSpacing * 0.5, 2000.0)),
		FColor::Cyan, TEXT("%s: slot %d"), *WorldNode.ToString(), Record->Slot);
	OnInstanceLayoutReady.Broadcast(WorldNode, Result->Layout);

	// Replicated (relevant only to players in or travelling to it): clients learn the instance's inputs from it.
	AMapForgeInstance* Instance = SpawnInstanceActor(WorldNode, Record->Slot, GetSlotOrigin(Record->Slot), /*bReplicated*/ true);
	if (!Instance)
	{
		FailRecord(*Record);
		return;
	}
	Instance->OnRealized.AddUObject(this, &UMapForgeSubsystem::OnRealized);
	Record->Instance = Instance;
	Instance->SetNetInfo(MakeNetInfo(WorldNode));

	FMapForgeRealizeOptions Options;
	Options.BudgetMilliseconds = bBlocking ? 0.f : UMapForgeSettings::Get().RealizeBudgetMilliseconds;
	const TSharedPtr<const FMapLayout> Layout(Result, &Result->Layout);
	if (!Instance->StartRealization(Layout, *Record->Node.MapType, Options))
	{
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("Instance %s: Map Type '%s' has no enabled realizer."), *WorldNode.ToString(), *GetNameSafe(Record->Node.MapType));
		FailRecord(*Record);
		return;
	}
	if (bBlocking && !Instance->FinishRealizationBlocking())
	{
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("Instance %s: realization timed out."), *WorldNode.ToString());
		FailRecord(*Record);
	}
}

void UMapForgeSubsystem::OnRealized(AMapForgeInstance* Instance)
{
	FMapForgeInstanceRecord* Record = Records.FindByPredicate([Instance](const FMapForgeInstanceRecord& R) { return R.Instance == Instance; });
	if (!Record || Record->Lifecycle != EMapForgeInstanceLifecycle::Generating)
	{
		return;
	}
	Record->CollisionHash = Instance->ComputeCollisionHash();
	Instance->SetNetInfo(MakeNetInfo(Record->Node.Id));
	// Dormant first; travellers / players make it Active right away.
	Record->Lifecycle = EMapForgeInstanceLifecycle::Dormant;
	Record->DormantSince = FPlatformTime::Seconds();
	UpdateLifecycle(*Record);
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Instance %s realized in %.1f ms (%d components, %d actors)."), *Record->Node.Id.ToString(),
		Instance->GetStats().TotalMilliseconds, Instance->GetRealizedComponentCount(), Instance->GetRealizedActorCount());
	UE_VLOG_BOX(this, LogMapForge, Log, UE::MapForge::Debug::GetInstanceWorldBox(*Instance), FColor::Green, TEXT("%s realized (%s)"),
		*Record->Node.Id.ToString(), *GetNameSafe(Record->Node.MapType));

	// Content realized while hidden must be hidden too.
	if (Instance->IsContentHidden())
	{
		Instance->SetContentHidden(true);
	}
	UpdateLocalVisibility();

	OnInstanceRealized.Broadcast(Record->Node.Id, Instance);
	TArray<TFunction<void(AMapForgeInstance*)>> Waiters = MoveTemp(Record->Waiters);
	Record->Waiters.Reset();
	for (TFunction<void(AMapForgeInstance*)>& Waiter : Waiters)
	{
		Waiter(Instance);
	}
}

void UMapForgeSubsystem::FailRecord(FMapForgeInstanceRecord& Record)
{
	const bool bWasGenerated = Record.FirstLayoutHash != 0;
	if (AMapForgeInstance* Instance = Record.Instance)
	{
		Instance->OnRealized.RemoveAll(this);
		Instance->Teardown();
		Instance->Destroy();
	}
	Record.Instance = nullptr;
	Record.Result.Reset();
	Record.Snapshot.Reset();
	Record.CollisionHash = 0;
	Record.Slot = INDEX_NONE;
	Record.Lifecycle = bWasGenerated ? EMapForgeInstanceLifecycle::Unloaded : EMapForgeInstanceLifecycle::Rolled;
	UE_VLOG(this, LogMapForge, Error, TEXT("Instance %s failed; back to %s."), *Record.Node.Id.ToString(), bWasGenerated ? TEXT("Unloaded") : TEXT("Rolled"));
	++Record.GenerationId;
	TArray<TFunction<void(AMapForgeInstance*)>> Waiters = MoveTemp(Record.Waiters);
	Record.Waiters.Reset();
	for (TFunction<void(AMapForgeInstance*)>& Waiter : Waiters)
	{
		Waiter(nullptr);
	}
}

void UMapForgeSubsystem::Unload(FMapForgeInstanceRecord& Record)
{
	if (!IsLive(Record))
	{
		return;
	}
	const UWorld* World = GetWorld();
	if (AMapForgeInstance* Instance = Record.Instance)
	{
		Instance->OnRealized.RemoveAll(this);
		// Anchor handlers get TeardownForAnchor; gameplay actors not tied to an anchor are not ours to keep.
		Instance->Teardown();
		if (World && !World->bIsTearingDown)
		{
			Instance->Destroy();
		}
	}
	if (World && !World->bIsTearingDown && Record.Slot != INDEX_NONE && World->GetNetMode() != NM_Client)
	{
		DestroyLooseActorsInSlot(Record.Slot);
	}
	Record.Instance = nullptr;
	Record.Result.Reset();
	Record.Snapshot.Reset();
	Record.CollisionHash = 0;
	Record.Slot = INDEX_NONE;
	Record.Lifecycle = EMapForgeInstanceLifecycle::Unloaded;
	++Record.GenerationId;
	UE_VLOG(this, LogMapForge, Log, TEXT("Instance %s unloaded."), *Record.Node.Id.ToString());
	TArray<TFunction<void(AMapForgeInstance*)>> Waiters = MoveTemp(Record.Waiters);
	Record.Waiters.Reset();
	for (TFunction<void(AMapForgeInstance*)>& Waiter : Waiters)
	{
		Waiter(nullptr);
	}
}

namespace UE::MapForge::SubsystemPrivate
{
	/** Possessed by a player: IsPlayerControlled needs a player state, a player controller without one still counts. */
	bool IsPlayerPawn(const APawn* Pawn)
	{
		return Pawn && (Pawn->IsPlayerControlled() || Cast<APlayerController>(Pawn->GetController()));
	}
}

void UMapForgeSubsystem::DestroyLooseActorsInSlot(int32 Slot)
{
	using UE::MapForge::SubsystemPrivate::IsPlayerPawn;
	/**
	 * Gameplay actors spawned at runtime in the slot and not tied to an anchor (drops, corpses, projectiles) belong to the unloaded map (decided 2026-12-10).
	 * Players, their pawns and everything loaded with the level stay.
	 */
	UWorld* World = GetWorld();
	const FVector Origin = GetSlotOrigin(Slot);
	const double Half = UMapForgeSettings::Get().SlotSpacing * 0.5;
	const FBox2D SlotBox(FVector2D(Origin) - FVector2D(Half), FVector2D(Origin) + FVector2D(Half));
	int32 Destroyed = 0;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* Actor = *It;
		if (!IsValid(Actor) || !Actor->GetRootComponent() || Actor->HasAnyFlags(RF_WasLoaded) || Actor->IsNetStartupActor()
			|| Actor->IsA<AInfo>() || Actor->IsA<AController>() || Actor->IsA<AMapForgeInstance>() || !SlotBox.IsInside(FVector2D(Actor->GetActorLocation())))
		{
			continue;
		}
		if (IsPlayerPawn(Cast<APawn>(Actor)))
		{
			continue;
		}
		// Attached to a player's pawn (weapons, equipment): leaves with the player.
		const AActor* Root = Actor->GetAttachParentActor();
		while (Root && Root->GetAttachParentActor())
		{
			Root = Root->GetAttachParentActor();
		}
		if (IsPlayerPawn(Cast<APawn>(Root)))
		{
			continue;
		}
		Actor->Destroy();
		++Destroyed;
	}
	if (Destroyed > 0)
	{
		UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Slot %d: destroyed %d loose actor(s)."), Slot, Destroyed);
	}
}

void UMapForgeSubsystem::UnloadInstance(FName WorldNode)
{
	if (FMapForgeInstanceRecord* Record = FindRecord(WorldNode))
	{
		Unload(*Record);
	}
}

// Players

void UMapForgeSubsystem::UpdateLifecycle(FMapForgeInstanceRecord& Record)
{
	Record.Players.RemoveAll([](const TWeakObjectPtr<APlayerController>& P) { return !P.IsValid(); });
	Record.Travellers.RemoveAll([](const TWeakObjectPtr<APlayerController>& P) { return !P.IsValid(); });
	const bool bOccupied = !Record.Players.IsEmpty() || !Record.Travellers.IsEmpty();
	if (Record.Lifecycle == EMapForgeInstanceLifecycle::Active && !bOccupied)
	{
		Record.Lifecycle = EMapForgeInstanceLifecycle::Dormant;
		Record.DormantSince = FPlatformTime::Seconds();
		UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Instance %s: dormant."), *Record.Node.Id.ToString());
	}
	else if (Record.Lifecycle == EMapForgeInstanceLifecycle::Dormant && bOccupied)
	{
		Record.Lifecycle = EMapForgeInstanceLifecycle::Active;
		UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Instance %s: active."), *Record.Node.Id.ToString());
	}
}

void UMapForgeSubsystem::SetPlayerInstance(APlayerController* Player, FName WorldNode)
{
	if (!Player)
	{
		return;
	}
	const FName Previous = GetPlayerInstance(Player);
	if (Previous != WorldNode)
	{
		UE_VLOG_LOCATION(Player, LogMapForge, Log, Player->GetPawn() ? Player->GetPawn()->GetActorLocation() : FVector::ZeroVector, 50.f, FColor::Yellow,
			TEXT("Instance membership: %s -> %s"), *Previous.ToString(), *WorldNode.ToString());
	}
	for (FMapForgeInstanceRecord& Record : Records)
	{
		const bool bWasIn = Record.Players.Remove(Player) > 0;
		if (Record.Node.Id == WorldNode)
		{
			Record.Players.Add(Player);
		}
		if (bWasIn || Record.Node.Id == WorldNode)
		{
			UpdateLifecycle(Record);
		}
	}
}

FName UMapForgeSubsystem::GetPlayerInstance(const APlayerController* Player) const
{
	for (const FMapForgeInstanceRecord& Record : Records)
	{
		if (Record.Players.Contains(Player))
		{
			return Record.Node.Id;
		}
	}
	return NAME_None;
}

void UMapForgeSubsystem::AddTraveller(APlayerController* Player, FName WorldNode)
{
	if (FMapForgeInstanceRecord* Record = FindRecord(WorldNode))
	{
		Record->Travellers.AddUnique(Player);
		UpdateLifecycle(*Record);
	}
}

void UMapForgeSubsystem::RemoveTraveller(APlayerController* Player, FName WorldNode)
{
	if (FMapForgeInstanceRecord* Record = FindRecord(WorldNode))
	{
		Record->Travellers.Remove(Player);
		UpdateLifecycle(*Record);
	}
}

UMapForgeTravelComponent* UMapForgeSubsystem::EnsureTravelComponent(APlayerController* Player)
{
	if (!Player)
	{
		return nullptr;
	}
	if (UMapForgeTravelComponent* Existing = Player->FindComponentByClass<UMapForgeTravelComponent>())
	{
		return Existing;
	}
	if (!Player->HasAuthority())
	{
		return nullptr; // Clients get the server's component by replication.
	}
	UMapForgeTravelComponent* Component = NewObject<UMapForgeTravelComponent>(Player, TEXT("MapForgeTravel"), RF_Transient);
	Component->SetIsReplicated(true);
	Component->RegisterComponent();
	return Component;
}

void UMapForgeSubsystem::UpdateLocalVisibility()
{
	const UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return; // Nothing is rendered there.
	}
	TArray<FName, TInlineAllocator<4>> Visible = { LocalCurrentNode, LocalDestinationNode };
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (!PC || !PC->IsLocalController())
		{
			continue;
		}
		Visible.AddUnique(GetPlayerInstance(PC));
		if (const UMapForgeTravelComponent* Travel = PC->FindComponentByClass<UMapForgeTravelComponent>())
		{
			Visible.AddUnique(Travel->GetTravelDestination());
		}
	}
	for (FMapForgeInstanceRecord& Record : Records)
	{
		AMapForgeInstance* Instance = Record.Instance;
		if (!Instance)
		{
			continue;
		}
		const bool bHide = !Visible.Contains(Record.Node.Id);
		if (Instance->IsContentHidden() != bHide)
		{
			Instance->SetContentHidden(bHide);
		}
	}
	for (FMapForgeClientInstance& Client : ClientInstances)
	{
		AMapForgeInstance* Instance = Client.Instance;
		const bool bHide = !Visible.Contains(Client.Info.WorldNode);
		if (Instance && Instance->IsContentHidden() != bHide)
		{
			Instance->SetContentHidden(bHide);
		}
	}
}

// Portals and travel

const FMapForgeRolledLink* UMapForgeSubsystem::FindLink(FName FromNode, FName FromPortal) const
{
	return Rolled.FindLink(FromNode, FromPortal);
}

bool UMapForgeSubsystem::AreLinkConditionsMet(const FMapForgeRolledLink& Link, const APlayerController* Instigator, FString* OutReason) const
{
	return AreConditionsMet(Link.Conditions, Link.FromNode, Instigator, OutReason);
}

bool UMapForgeSubsystem::AreConditionsMet(TConstArrayView<FInstancedStruct> Conditions, FName WorldNode, const APlayerController* Instigator, FString* OutReason) const
{
	FMapForgeConditionContext Context;
	Context.Subsystem = this;
	Context.FromNode = WorldNode;
	Context.Instigator = Instigator;
	if (const UWorld* World = GetWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			if (const APlayerController* PC = It->Get())
			{
				Context.Players.Add(PC);
			}
		}
	}
	bool bMet = true;
	for (const FInstancedStruct& Item : Conditions)
	{
		const FMapForgeLinkCondition* Condition = Item.GetPtr<FMapForgeLinkCondition>();
		if (Condition && !Condition->IsMet(Context))
		{
			if (OutReason)
			{
				if (!OutReason->IsEmpty())
				{
					OutReason->Append(TEXT(", "));
				}
				OutReason->Append(Condition->Describe());
			}
			bMet = false;
		}
	}
	return bMet;
}

bool UMapForgeSubsystem::UsePortal(APlayerController* Player, AMapForgePortal* Portal, FString& OutReason)
{
	if (!HasSession())
	{
		OutReason = TEXT("No MapForge session is running.");
		return false;
	}
	if (!Player || !Portal || Portal->GetWorldNode().IsNone())
	{
		OutReason = TEXT("This portal is not part of the session.");
		return false;
	}
	const UMapForgeTravelComponent* Own = Player->FindComponentByClass<UMapForgeTravelComponent>();
	if (Own && Own->IsTravelling())
	{
		OutReason = TEXT("Already travelling.");
		return false;
	}
	if (GetPlayerInstance(Player) != Portal->GetWorldNode())
	{
		OutReason = TEXT("This portal is in another map.");
		return false;
	}
	if (!Portal->IsInUseRange(Player->GetPawn()))
	{
		OutReason = TEXT("Too far from the portal.");
		return false;
	}
	const FMapForgeRolledLink* Link = FindLink(Portal->GetWorldNode(), Portal->GetPortalKey());
	if (!Link)
	{
		OutReason = TEXT("This portal is sealed.");
		return false;
	}
	FString Reason;
	if (!AreLinkConditionsMet(*Link, Player, &Reason))
	{
		OutReason = FString::Printf(TEXT("Locked: %s"), *Reason);
		return false;
	}

	// Who travels. The party is every player of the session.
	TArray<APlayerController*> Travellers = { Player };
	if (Link->Policy == EMapForgeTravelPolicy::PullParty)
	{
		for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
		{
			if (APlayerController* PC = It->Get(); PC && PC != Player)
			{
				const UMapForgeTravelComponent* Travel = PC->FindComponentByClass<UMapForgeTravelComponent>();
				if (!Travel || !Travel->IsTravelling())
				{
					Travellers.Add(PC);
				}
			}
		}
	}
	OnPortalUsed.Broadcast(Player, Portal, *Link);
	if (Link->Policy == EMapForgeTravelPolicy::ReadyCheck && GetWorld()->GetNumPlayerControllers() > 1)
	{
		if (!StartReadyCheck(Player, *Link, Portal))
		{
			OutReason = TEXT("A ready check is already running.");
			return false;
		}
		return true;
	}

	Portal->MulticastPortalUsed();
	for (int32 I = 0; I < Travellers.Num(); ++I)
	{
		EnsureTravelComponent(Travellers[I])->StartTravel(Link->ToNode, Link->ToPortal, I, Portal->DepartureDelay);
	}
	return true;
}

bool UMapForgeSubsystem::GetArrivalTransform(FName WorldNode, FName ArrivalPortal, int32 ArrivalIndex, FTransform& OutTransform) const
{
	using namespace UE::MapForge;
	const FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	const AMapForgeInstance* Instance = Record ? Record->Instance.Get() : nullptr;
	if (!Instance || !Record->Result.IsValid())
	{
		return false;
	}
	const FMapLayout& Layout = Record->Result->Layout;

	const FMapAnchor* Anchor = nullptr;
	if (!ArrivalPortal.IsNone())
	{
		Anchor = Layout.Anchors.FindByPredicate([ArrivalPortal](const FMapAnchor& A)
		{
			const FMapForgePortalAnchorParams* Params = A.Params.GetPtr<FMapForgePortalAnchorParams>();
			return A.Tag.MatchesTagExact(MapForgeTags::Anchor_PortalArrival) && Params && Params->PortalKey == ArrivalPortal;
		});
	}
	FTransform Local;
	int32 Spread = ArrivalIndex;
	if (Anchor)
	{
		Local = Anchor->Transform;
	}
	else
	{
		TArray<const FMapAnchor*> Starts;
		for (const FMapAnchor& A : Layout.Anchors)
		{
			if (A.Tag.MatchesTagExact(MapForgeTags::Anchor_PlayerStart))
			{
				Starts.Add(&A);
			}
		}
		Starts.StableSort([](const FMapAnchor& A, const FMapAnchor& B) { return A.Id < B.Id; });
		const FMapPortal* Portal = ArrivalPortal.IsNone() ? nullptr : Layout.Portals.FindByPredicate([ArrivalPortal](const FMapPortal& P) { return P.Key == ArrivalPortal; });
		if (Portal)
		{
			// No arrival anchor: a few metres into the map from the portal.
			const FVector2D P = NodeUtil::Pos2D(Portal->Transform) + NodeUtil::Forward2D(Portal->Transform) * 400.0;
			Local = NodeUtil::MakePlanarTransform(P, NodeUtil::Forward2D(Portal->Transform));
		}
		else if (!Starts.IsEmpty())
		{
			Local = Starts[ArrivalIndex % Starts.Num()]->Transform;
			Spread = ArrivalIndex / Starts.Num();
		}
		else
		{
			const FVector2D Center = Layout.Header.Bounds.bIsValid ? Layout.Header.Bounds.GetCenter() : FVector2D::ZeroVector;
			Local = FTransform(FVector(Center.X, Center.Y, 0.0));
		}
	}
	// Several players arriving together stand side by side.
	if (Spread > 0)
	{
		const double Side = double((Spread + 1) / 2) * 150.0 * (Spread % 2 ? 1.0 : -1.0);
		Local.AddToTranslation(Local.GetRotation().RotateVector(FVector(0.0, Side, 0.0)));
	}
	const FVector L = Local.GetLocation();
	Local.SetLocation(FVector(L.X, L.Y, Layout.HeightField.SampleHeight(FVector2D(L.X, L.Y))));
	OutTransform = Local * Instance->GetActorTransform();
	return true;
}

void UMapForgeSubsystem::RefreshPortals()
{
	ForEachPortal([](AMapForgePortal& Portal) { Portal.RefreshState(); });
}

void UMapForgeSubsystem::ForEachPortal(const TFunctionRef<void(AMapForgePortal&)> Visit) const
{
	for (const FMapForgeInstanceRecord& Record : Records)
	{
		if (const AMapForgeInstance* Instance = Record.Instance)
		{
			if (const UMapForgeRealizer_Portals* Portals = Instance->FindRealizer<UMapForgeRealizer_Portals>())
			{
				for (AMapForgePortal* Portal : Portals->GetPortals())
				{
					if (IsValid(Portal))
					{
						Visit(*Portal);
					}
				}
			}
		}
	}
}

// State overlay

const FMapForgeInstanceState* UMapForgeSubsystem::GetInstanceState(FName WorldNode) const
{
	const FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	return Record ? &Record->State : nullptr;
}

FInstancedStruct UMapForgeSubsystem::GetElementState(FName WorldNode, FMapForgeId ElementId) const
{
	const FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	const FInstancedStruct* Found = Record ? Record->State.ElementState.Find(ElementId) : nullptr;
	return Found ? *Found : FInstancedStruct();
}

void UMapForgeSubsystem::SetElementState(FName WorldNode, FMapForgeId ElementId, const FInstancedStruct& State)
{
	FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	if (!Record || !ElementId.IsValid())
	{
		return;
	}
	if (State.IsValid())
	{
		Record->State.ElementState.Add(ElementId, State);
	}
	else
	{
		Record->State.ElementState.Remove(ElementId);
	}
	OnInstanceStateChanged.Broadcast(WorldNode, ElementId);
}

void UMapForgeSubsystem::SetFlag(FName WorldNode, FName Flag, bool bSet)
{
	FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	if (!Record || Flag.IsNone() || Record->State.HasFlag(Flag) == bSet)
	{
		return;
	}
	if (bSet)
	{
		Record->State.Flags.Add(Flag);
		Record->State.Flags.Sort([](const FName& A, const FName& B) { return A.LexicalLess(B); });
	}
	else
	{
		Record->State.Flags.Remove(Flag);
	}
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Instance %s: flag %s %s."), *WorldNode.ToString(), *Flag.ToString(), bSet ? TEXT("set") : TEXT("cleared"));
	OnInstanceStateChanged.Broadcast(WorldNode, FMapForgeId());
	RefreshPortals();
}

bool UMapForgeSubsystem::HasFlag(FName WorldNode, FName Flag) const
{
	const FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	return Record && Record->State.HasFlag(Flag);
}

// Anchor handlers

void UMapForgeSubsystem::RegisterAnchorHandler(FGameplayTag Tag, UObject* Handler)
{
	if (!Tag.IsValid() || !Handler || !Handler->GetClass()->ImplementsInterface(UMapForgeAnchorHandler::StaticClass()))
	{
		UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("RegisterAnchorHandler: '%s' does not implement MapForgeAnchorHandler (tag %s)."), *GetNameSafe(Handler), *Tag.ToString());
		return;
	}
	RegisteredHandlers.Add(Tag, Handler);
}

void UMapForgeSubsystem::UnregisterAnchorHandler(FGameplayTag Tag)
{
	RegisteredHandlers.Remove(Tag);
}

UObject* UMapForgeSubsystem::FindAnchorHandler(const UMapForgeMapType* MapType, const FGameplayTag& Tag) const
{
	if (MapType && MapType->AnchorHandlers)
	{
		if (UObject* Handler = MapType->AnchorHandlers->FindHandler(Tag))
		{
			return Handler;
		}
	}
	UObject* Best = nullptr;
	int32 BestDepth = -1;
	for (const TPair<FGameplayTag, TObjectPtr<UObject>>& Pair : RegisteredHandlers)
	{
		if (Pair.Value && Tag.MatchesTag(Pair.Key))
		{
			const int32 Depth = UGameplayTagsManager::Get().GetNumberOfTagNodes(Pair.Key);
			if (Depth > BestDepth)
			{
				Best = Pair.Value;
				BestDepth = Depth;
			}
		}
	}
	return Best;
}

// Console commands

namespace UE::MapForge::SubsystemPrivate
{
	UMapForgeSubsystem* FindSessionSubsystem(UWorld* World)
	{
		UMapForgeSubsystem* Subsystem = World ? World->GetSubsystem<UMapForgeSubsystem>() : nullptr;
		if (!Subsystem || !Subsystem->HasSession())
		{
			UE_LOG(LogMapForge, Warning, TEXT("No MapForge session in this world."));
			return nullptr;
		}
		return Subsystem;
	}

	static FAutoConsoleCommandWithWorldAndArgs StatusCommand(TEXT("MapForge.Status"), TEXT("Logs the MapForge session: instances, slots, players."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
		{
			if (UMapForgeSubsystem* Subsystem = FindSessionSubsystem(World))
			{
				UE_LOG(LogMapForge, Display, TEXT("MapForge session %s, world seed %d:"), *GetNameSafe(Subsystem->GetWorldAsset()), Subsystem->GetRolledWorld().WorldSeed);
				for (const FMapForgeInstanceInfo& Info : Subsystem->GetAllInstanceInfos())
				{
					UE_LOG(LogMapForge, Display, TEXT("  %s"), *Info.ToString());
				}
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs TravelCommand(TEXT("MapForge.Travel"), TEXT("MapForge.Travel <WorldNode> [ArrivalPortal]: sends the first player there."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			UMapForgeSubsystem* Subsystem = FindSessionSubsystem(World);
			APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
			if (Subsystem && PC && !Args.IsEmpty())
			{
				Subsystem->EnsureTravelComponent(PC)->StartTravel(FName(*Args[0]), Args.Num() > 1 ? FName(*Args[1]) : NAME_None, 0);
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs UsePortalCommand(TEXT("MapForge.UsePortal"), TEXT("The first player uses the nearest portal in range."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>&, UWorld* World)
		{
			UMapForgeSubsystem* Subsystem = FindSessionSubsystem(World);
			APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
			if (Subsystem && PC && !Subsystem->EnsureTravelComponent(PC)->UseNearestPortal())
			{
				UE_LOG(LogMapForge, Display, TEXT("No portal in range."));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs SetFlagCommand(TEXT("MapForge.SetFlag"), TEXT("MapForge.SetFlag <WorldNode> <Flag> [0|1]: sets a session state flag."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (UMapForgeSubsystem* Subsystem = FindSessionSubsystem(World); Subsystem && Args.Num() >= 2)
			{
				Subsystem->SetFlag(FName(*Args[0]), FName(*Args[1]), Args.Num() < 3 || Args[2] != TEXT("0"));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs SaveCommand(TEXT("MapForge.Save"), TEXT("MapForge.Save [Slot]: saves the session to a save game slot (default MapForge)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			if (UMapForgeSubsystem* Subsystem = FindSessionSubsystem(World))
			{
				const FString Slot = Args.IsEmpty() ? FString(TEXT("MapForge")) : Args[0];
				UE_LOG(LogMapForge, Display, TEXT("MapForge.Save %s: %s"), *Slot, Subsystem->SaveSessionToSlot(Slot) ? TEXT("saved") : TEXT("failed"));
			}
		}));

	static FAutoConsoleCommandWithWorldAndArgs LoadCommand(TEXT("MapForge.Load"), TEXT("MapForge.Load [Slot]: replaces the session with the one saved in a save game slot (default MapForge)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			UMapForgeSubsystem* Subsystem = World && World->GetNetMode() != NM_Client ? World->GetSubsystem<UMapForgeSubsystem>() : nullptr;
			if (Subsystem)
			{
				const FString Slot = Args.IsEmpty() ? FString(TEXT("MapForge")) : Args[0];
				UE_LOG(LogMapForge, Display, TEXT("MapForge.Load %s: %s"), *Slot, Subsystem->LoadSessionFromSlot(Slot) ? TEXT("loaded") : TEXT("failed"));
			}
		}));
}
