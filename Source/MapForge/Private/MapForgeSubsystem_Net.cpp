// UMapForgeSubsystem networking: client copies of instances, layout snapshots, ready checks, pre-warming.

#include "MapForgeSubsystem.h"

#include "GameFramework/Pawn.h"
#include "VisualLogger/VisualLogger.h"

#include "Algo/AllOf.h"
#include "Async/Async.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeMapType.h"
#include "MapForgeModule.h"
#include "MapForgeSettings.h"
#include "Compression/OodleDataCompression.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeTheme.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Tasks/Task.h"
#include "UObject/PropertyIterator.h"
#include "UObject/UnrealType.h"
#include "World/MapForgePortal.h"
#include "World/MapForgeTravelComponent.h"

bool FMapForgeInstanceNetInfo::SameInputs(const FMapForgeInstanceNetInfo& Other) const
{
	return WorldNode == Other.WorldNode && MapType == Other.MapType && Seed == Other.Seed && Slot == Other.Slot && VariableOverrides == Other.VariableOverrides;
}

AMapForgeInstance* UMapForgeSubsystem::SpawnInstanceActor(FName WorldNode, int32 Slot, const FVector& Origin, bool bReplicated)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	const FString Name = FString::Printf(TEXT("MapForgeInstance_%s%s"), *WorldNode.ToString(), World->GetNetMode() == NM_Client ? TEXT("_Local") : TEXT(""));
	/**
	 * Node ids may contain '.' (side areas are "Parent.ChoiceN"), which is the subobject separator in object paths: soft references into the instance (PCG's
	 * managed components) would never resolve.
	 * The label keeps the id.
	 */
	FString ObjectName = Name;
	for (const TCHAR* Invalid = INVALID_OBJECTNAME_CHARACTERS; *Invalid; ++Invalid)
	{
		ObjectName.ReplaceCharInline(*Invalid, TEXT('_'));
	}
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(World->PersistentLevel, AMapForgeInstance::StaticClass(), FName(*ObjectName));
	Params.ObjectFlags = RF_Transient | RF_DuplicateTransient;
	Params.bNoFail = true;
	Params.bDeferConstruction = true;
	AMapForgeInstance* Instance = World->SpawnActor<AMapForgeInstance>(AMapForgeInstance::StaticClass(), FTransform(Origin), Params);
	if (!Instance)
	{
		return nullptr;
	}
	// Server instances replicate their inputs; clients' copies are local.
	Instance->SetReplicates(bReplicated && World->GetNetMode() != NM_Client && World->GetNetMode() != NM_Standalone);
	Instance->FinishSpawning(FTransform(Origin));
#if WITH_EDITOR
	Instance->SetActorLabel(Name, /*bMarkDirty*/ false);
#endif
	Instance->SetSessionInfo(WorldNode, Slot);
	return Instance;
}

// ---------------------------------------------------------------------------------------------------------------------
// Server side

FMapForgeInstanceNetInfo UMapForgeSubsystem::MakeNetInfo(FName WorldNode) const
{
	FMapForgeInstanceNetInfo Info;
	const FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	if (!Record)
	{
		return Info;
	}
	Info.WorldNode = WorldNode;
	Info.MapType = Record->Node.MapType;
	Info.Seed = Record->Node.Seed;
	Info.VariableOverrides = Record->Node.VariableOverrides;
	Info.Slot = Record->Slot;
	Info.Origin = Record->Slot != INDEX_NONE ? GetSlotOrigin(Record->Slot) : FVector::ZeroVector;
	if (Record->Result.IsValid())
	{
		Info.GraphVersion = Record->Result->Layout.Header.GraphVersion;
		Info.LayoutHash = Record->LayoutHash;
	}
	return Info;
}

uint64 UMapForgeSubsystem::GetCollisionHash(FName WorldNode) const
{
	const FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	return Record && IsLive(*Record) && Record->Lifecycle != EMapForgeInstanceLifecycle::Generating ? Record->CollisionHash : 0;
}

bool UMapForgeSubsystem::IsInstanceRelevantTo(FName WorldNode, const APlayerController* Player) const
{
	if (!Player || WorldNode.IsNone())
	{
		return false;
	}
	const FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	if (!Record)
	{
		return false;
	}
	auto Contains = [Player](const TArray<TWeakObjectPtr<APlayerController>>& List)
	{
		return List.ContainsByPredicate([Player](const TWeakObjectPtr<APlayerController>& P) { return P.Get() == Player; });
	};
	return Contains(Record->Players) || Contains(Record->Travellers);
}

namespace UE::MapForge::NetPrivate
{
	/**
	 * Byte-plane shuffle with stride 4: all first bytes, then all second bytes...
	 * Layouts are mostly float arrays (heightfield, masks); grouping exponent and high mantissa bytes makes them far more compressible.
	 * Any float array keeps its bytes of equal significance together, whatever its offset in the buffer.
	 */
	void Shuffle4(TConstArrayView<uint8> In, TArray<uint8>& Out)
	{
		const int32 Num = In.Num();
		Out.SetNumUninitialized(Num);
		int32 W = 0;
		for (int32 Plane = 0; Plane < 4; ++Plane)
		{
			for (int32 I = Plane; I < Num; I += 4)
			{
				Out[W++] = In[I];
			}
		}
	}

	void Unshuffle4(TConstArrayView<uint8> In, TArray<uint8>& Out)
	{
		const int32 Num = In.Num();
		Out.SetNumUninitialized(Num);
		int32 R = 0;
		for (int32 Plane = 0; Plane < 4; ++Plane)
		{
			for (int32 I = Plane; I < Num; I += 4)
			{
				Out[I] = In[R++];
			}
		}
	}
}

namespace UE::MapForge::NetPrivate
{
	constexpr uint8 SnapshotVersion = 3; // 3: FMapLayout::Rooms (room graph).

	enum class EGridMode : uint8
	{
		/** int32 residuals of the planar predictor (left + up - up-left) on the quantized values. */
		Predicted = 0,
		/** Plain floats: values that were not quantized or do not fit. */
		Raw = 1,
	};

	int64 Predict(TConstArrayView<int64> Q, int32 Index, int32 Width)
	{
		const int32 X = Width > 0 ? Index % Width : Index;
		const bool bLeft = X > 0;
		const bool bUp = Width > 0 && Index >= Width;
		if (bLeft && bUp)
		{
			return Q[Index - 1] + Q[Index - Width] - Q[Index - Width - 1];
		}
		return bLeft ? Q[Index - 1] : bUp ? Q[Index - Width] : 0;
	}

	/**
	 * Quantized float grids (heights, masks) stored as small integers: lossless for quantized values (a quantized float times its power-of-two scale is an
	 * exact integer), with a raw fallback for anything else.
	 */
	void WriteGrid(FArchive& Ar, TConstArrayView<float> Values, int32 Width, double Scale)
	{
		int32 Num = Values.Num();
		TArray<int64> Q;
		Q.SetNumUninitialized(Num);
		bool bExact = true;
		for (int32 I = 0; I < Num && bExact; ++I)
		{
			const double Scaled = double(Values[I]) * Scale;
			Q[I] = FMath::RoundToInt64(Scaled);
			bExact = double(Q[I]) == Scaled && FMath::Abs(Q[I]) < (int64(1) << 29);
		}
		uint8 Mode = uint8(bExact ? EGridMode::Predicted : EGridMode::Raw);
		Ar << Mode << Num;
		if (!bExact)
		{
			Ar.Serialize(const_cast<float*>(Values.GetData()), Num * sizeof(float));
			return;
		}
		TArray<int32> Residuals;
		Residuals.SetNumUninitialized(Num);
		for (int32 I = 0; I < Num; ++I)
		{
			Residuals[I] = int32(Q[I] - Predict(Q, I, Width)); // |Q| < 2^29: fits.
		}
		Ar.Serialize(Residuals.GetData(), Num * sizeof(int32));
	}

	bool ReadGrid(FArchive& Ar, TArray<float>& Values, int32 Width, double Scale)
	{
		uint8 Mode = 0;
		int32 Num = 0;
		Ar << Mode << Num;
		if (Ar.IsError() || Num < 0 || int64(Num) * int64(sizeof(float)) > Ar.TotalSize() - Ar.Tell())
		{
			return false;
		}
		Values.SetNumUninitialized(Num);
		if (Mode == uint8(EGridMode::Raw))
		{
			Ar.Serialize(Values.GetData(), Num * sizeof(float));
			return !Ar.IsError();
		}
		if (Mode != uint8(EGridMode::Predicted))
		{
			return false;
		}
		TArray<int32> Residuals;
		Residuals.SetNumUninitialized(Num);
		Ar.Serialize(Residuals.GetData(), Num * sizeof(int32));
		TArray<int64> Q;
		Q.SetNumUninitialized(Num);
		for (int32 I = 0; I < Num; ++I)
		{
			Q[I] = Residuals[I] + Predict(Q, I, Width);
			Values[I] = float(double(Q[I]) / Scale);
		}
		return !Ar.IsError();
	}
}

TArray<uint8> UMapForgeSubsystem::CompressLayout(const FMapLayout& Layout, int32& OutRawSize)
{
	using namespace UE::MapForge::NetPrivate;
	// The bulk (heights, masks) goes as integer grids; everything else through tagged serialization.
	FMapLayout Rest = Layout;
	for (FMapHeightFieldChunk& Chunk : Rest.HeightField.Chunks)
	{
		Chunk.Heights.Empty();
	}
	for (FMapMask& Mask : Rest.Masks)
	{
		Mask.Values.Empty();
	}
	TArray<uint8> Raw;
	{
		FMemoryWriter Writer(Raw);
		uint8 Version = SnapshotVersion;
		Writer << Version;
		FObjectAndNameAsStringProxyArchive Ar(Writer, /*bInLoadIfFindFails*/ false);
		Ar.SetIsPersistent(false);
		FMapLayout::StaticStruct()->SerializeItem(Ar, &Rest, nullptr);
		const FMapHeightField& Field = Layout.HeightField;
		for (int32 Index = 0; Index < Field.Chunks.Num(); ++Index)
		{
			const int32 Width = Field.NumChunksX > 0 ? Field.GetChunkWidth(Index % Field.NumChunksX) : 0;
			WriteGrid(Writer, Field.Chunks[Index].Heights, Width, UE::MapForge::HeightQuantizationScale);
		}
		for (const FMapMask& Mask : Layout.Masks)
		{
			WriteGrid(Writer, Mask.Values, Mask.SizeX, UE::MapForge::MaskQuantizationScale);
		}
	}
	OutRawSize = Raw.Num();
	TArray<uint8> Shuffled;
	Shuffle4(Raw, Shuffled);
	TArray<uint8> Compressed;
	Compressed.SetNumUninitialized(int32(FOodleDataCompression::CompressedBufferSizeNeeded(Shuffled.Num())));
	const int64 Size = FOodleDataCompression::CompressParallel(Compressed.GetData(), Compressed.Num(), Shuffled.GetData(), Shuffled.Num(),
		FOodleDataCompression::ECompressor::Kraken, FOodleDataCompression::ECompressionLevel::Normal);
	if (Size <= 0)
	{
		OutRawSize = 0;
		return {};
	}
	Compressed.SetNum(int32(Size));
	return Compressed;
}

bool UMapForgeSubsystem::DecompressLayout(TConstArrayView<uint8> Compressed, int32 RawSize, FMapLayout& OutLayout)
{
	using namespace UE::MapForge::NetPrivate;
	if (RawSize <= 0 || RawSize > 256 * 1024 * 1024 || Compressed.IsEmpty())
	{
		return false;
	}
	TArray<uint8> Shuffled;
	Shuffled.SetNumUninitialized(RawSize);
	if (!FOodleDataCompression::Decompress(Shuffled.GetData(), RawSize, Compressed.GetData(), Compressed.Num()))
	{
		return false;
	}
	TArray<uint8> Raw;
	Unshuffle4(Shuffled, Raw);
	FMemoryReader Reader(Raw);
	uint8 Version = 0;
	Reader << Version;
	if (Version != SnapshotVersion)
	{
		return false;
	}
	FObjectAndNameAsStringProxyArchive Ar(Reader, /*bInLoadIfFindFails*/ true);
	Ar.SetIsPersistent(false);
	OutLayout = FMapLayout();
	FMapLayout::StaticStruct()->SerializeItem(Ar, &OutLayout, nullptr);
	if (Ar.IsError())
	{
		return false;
	}
	FMapHeightField& Field = OutLayout.HeightField;
	for (int32 Index = 0; Index < Field.Chunks.Num(); ++Index)
	{
		const int32 Width = Field.NumChunksX > 0 ? Field.GetChunkWidth(Index % Field.NumChunksX) : 0;
		if (!ReadGrid(Reader, Field.Chunks[Index].Heights, Width, UE::MapForge::HeightQuantizationScale))
		{
			return false;
		}
	}
	for (FMapMask& Mask : OutLayout.Masks)
	{
		if (!ReadGrid(Reader, Mask.Values, Mask.SizeX, UE::MapForge::MaskQuantizationScale))
		{
			return false;
		}
	}
	return !Reader.IsError() && Reader.AtEnd();
}

TSharedPtr<const TArray<uint8>> UMapForgeSubsystem::GetLayoutSnapshot(FName WorldNode, int32& OutRawSize)
{
	FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	OutRawSize = 0;
	if (!Record || !Record->Result.IsValid())
	{
		return nullptr;
	}
	if (!Record->Snapshot.IsValid())
	{
		const double Start = FPlatformTime::Seconds();
		Record->Snapshot = MakeShared<TArray<uint8>>(CompressLayout(Record->Result->Layout, Record->SnapshotRawSize));
		UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Instance %s: layout snapshot %d KiB (%d KiB raw) in %.1f ms."), *WorldNode.ToString(),
			Record->Snapshot->Num() / 1024, Record->SnapshotRawSize / 1024, (FPlatformTime::Seconds() - Start) * 1000.0);
	}
	OutRawSize = Record->SnapshotRawSize;
	return Record->Snapshot->IsEmpty() ? nullptr : Record->Snapshot;
}

void UMapForgeSubsystem::RequestLayoutSnapshot(FName WorldNode, TFunction<void(TSharedPtr<const TArray<uint8>>, int32)> OnReady)
{
	FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	if (!Record || !Record->Result.IsValid())
	{
		OnReady(nullptr, 0);
		return;
	}
	if (Record->Snapshot.IsValid())
	{
		OnReady(Record->Snapshot->IsEmpty() ? nullptr : Record->Snapshot, Record->SnapshotRawSize);
		return;
	}
	const bool bAlreadyBuilding = !Record->SnapshotWaiters.IsEmpty();
	Record->SnapshotWaiters.Add(MoveTemp(OnReady));
	if (bAlreadyBuilding)
	{
		return;
	}
	// Serializing and compressing megabytes takes long: never on the game thread.
	TWeakObjectPtr<UMapForgeSubsystem> WeakThis(this);
	const TSharedPtr<FMapForgeGenerateResult> Result = Record->Result;
	UE::Tasks::Launch(TEXT("MapForgeLayoutSnapshot"), [WeakThis, WorldNode, Result]()
	{
		const double Start = FPlatformTime::Seconds();
		int32 RawSize = 0;
		TSharedRef<TArray<uint8>> Snapshot = MakeShared<TArray<uint8>>(CompressLayout(Result->Layout, RawSize));
		const double Milliseconds = (FPlatformTime::Seconds() - Start) * 1000.0;
		AsyncTask(ENamedThreads::GameThread, [WeakThis, WorldNode, Result, Snapshot, RawSize, Milliseconds]()
		{
			UMapForgeSubsystem* This = WeakThis.Get();
			FMapForgeInstanceRecord* Record = This ? This->FindRecord(WorldNode) : nullptr;
			if (!Record)
			{
				return;
			}
			TArray<TFunction<void(TSharedPtr<const TArray<uint8>>, int32)>> Waiters = MoveTemp(Record->SnapshotWaiters);
			Record->SnapshotWaiters.Reset();
			const bool bCurrent = Record->Result == Result; // Not unloaded / regenerated meanwhile.
			if (bCurrent)
			{
				Record->Snapshot = Snapshot;
				Record->SnapshotRawSize = RawSize;
				UE_LOG(LogMapForge, Log, TEXT("Instance %s: layout snapshot %d KiB (%d KiB raw) in %.1f ms (async)."), *WorldNode.ToString(), Snapshot->Num() / 1024, RawSize / 1024, Milliseconds);
			}
			for (auto& Waiter : Waiters)
			{
				Waiter(bCurrent && !Snapshot->IsEmpty() ? TSharedPtr<const TArray<uint8>>(Snapshot) : nullptr, RawSize);
			}
		});
	});
}

// ---------------------------------------------------------------------------------------------------------------------
// Client copies

FMapForgeClientInstance* UMapForgeSubsystem::FindClientInstanceMutable(FName WorldNode)
{
	return ClientInstances.FindByPredicate([WorldNode](const FMapForgeClientInstance& C) { return C.Info.WorldNode == WorldNode; });
}

const FMapForgeClientInstance* UMapForgeSubsystem::FindClientInstance(FName WorldNode) const
{
	return ClientInstances.FindByPredicate([WorldNode](const FMapForgeClientInstance& C) { return C.Info.WorldNode == WorldNode; });
}

void UMapForgeSubsystem::ClientRequestInstance(const FMapForgeInstanceNetInfo& Info, TFunction<void(AMapForgeInstance*)> OnReady)
{
	check(IsInGameThread());
	if (!Info.IsValid())
	{
		UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("ClientRequestInstance: incomplete instance info for '%s'."), *Info.WorldNode.ToString());
		OnReady(nullptr);
		return;
	}
	FMapForgeClientInstance* Client = FindClientInstanceMutable(Info.WorldNode);
	if (Client && Client->Info.SameInputs(Info))
	{
		// Same instance; it may know the server's hash now.
		Client->Info.GraphVersion = Info.GraphVersion ? Info.GraphVersion : Client->Info.GraphVersion;
		Client->Info.LayoutHash = Info.LayoutHash ? Info.LayoutHash : Client->Info.LayoutHash;
		Client->UnusedSince = 0.0;
		if (Client->bRealized)
		{
			OnReady(Client->Instance);
		}
		else
		{
			Client->Waiters.Add(MoveTemp(OnReady));
		}
		return;
	}
	if (Client)
	{
		// The server reused the node for other inputs (slot moved after an unload): start over.
		ClientTeardown(*Client);
		Client->Info = Info;
	}
	else
	{
		Client = &ClientInstances.AddDefaulted_GetRef();
		Client->Info = Info;
	}
	Client->Waiters.Add(MoveTemp(OnReady));

	const UMapForgeMapType* MapType = Info.MapType;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = GetCompiledGraph(MapType, Info.VariableOverrides);
	if (!Compiled)
	{
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("Client instance %s: Map Type '%s' has no graph that compiles."), *Info.WorldNode.ToString(), *GetNameSafe(MapType));
		ClientFail(Info.WorldNode);
		return;
	}
	FMapForgeGenerateRequest Request;
	Request.Graph = Compiled;
	Request.Seed = Info.Seed;
	Request.MapTypeId = MapType->GetMapTypeId();
	Request.MaxAttempts = MapType->MaxAttempts;

	const FName Node = Info.WorldNode;
	const int32 GenerationId = Client->GenerationId = ++NextGenerationId;
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Client instance %s: generating locally (seed %d, slot %d)."), *Node.ToString(), Info.Seed, Info.Slot);
	TWeakObjectPtr<UMapForgeSubsystem> WeakThis(this);
	UE::Tasks::Launch(TEXT("MapForgeClientGenerate"), [Request = MoveTemp(Request), WeakThis, Node, GenerationId]()
	{
		TSharedRef<FMapForgeGenerateResult> Result = MakeShared<FMapForgeGenerateResult>(FMapForgeExecutor::Generate(Request));
		AsyncTask(ENamedThreads::GameThread, [WeakThis, Node, GenerationId, Result]()
		{
			if (UMapForgeSubsystem* This = WeakThis.Get())
			{
				This->ClientOnGenerated(Node, GenerationId, Result);
			}
		});
	});
}

void UMapForgeSubsystem::ClientOnGenerated(FName WorldNode, int32 GenerationId, TSharedRef<FMapForgeGenerateResult> Result)
{
	FMapForgeClientInstance* Client = FindClientInstanceMutable(WorldNode);
	const UWorld* World = GetWorld();
	if (!Client || Client->GenerationId != GenerationId || !World || World->bIsTearingDown)
	{
		return;
	}
	if (!Result->IsSuccess())
	{
		UE::MapForge::LogDiagnostics(Result->Diagnostics, FString::Printf(TEXT("Client instance %s: "), *WorldNode.ToString()));
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("Client instance %s: generation %s (seed %d)."), *WorldNode.ToString(), UE::MapForge::GenerateStatusToString(Result->Status), Client->Info.Seed);
		ClientFail(WorldNode);
		return;
	}
	if (Client->Info.GraphVersion != 0 && Client->Info.GraphVersion != Result->Layout.Header.GraphVersion)
	{
		UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("Client instance %s: graph version differs from the server's (content out of sync); the server's layout will be used."), *WorldNode.ToString());
	}
	ClientStartRealization(*Client, TSharedRef<const FMapLayout>(Result, &Result->Layout), /*bFromSnapshot*/ false);
}

void UMapForgeSubsystem::ClientRealizeFromLayout(const FMapForgeInstanceNetInfo& Info, TSharedRef<const FMapLayout> Layout, TFunction<void(AMapForgeInstance*)> OnReady)
{
	FMapForgeClientInstance* Client = FindClientInstanceMutable(Info.WorldNode);
	if (Client)
	{
		ClientTeardown(*Client);
	}
	else
	{
		Client = &ClientInstances.AddDefaulted_GetRef();
	}
	Client->Info = Info;
	Client->GenerationId = ++NextGenerationId; // Supersedes a local generation still running.
	Client->Waiters.Add(MoveTemp(OnReady));
	ClientStartRealization(*Client, Layout, /*bFromSnapshot*/ true);
}

void UMapForgeSubsystem::ClientStartRealization(FMapForgeClientInstance& Client, TSharedRef<const FMapLayout> Layout, bool bFromSnapshot)
{
	const FName WorldNode = Client.Info.WorldNode;
	Client.Layout = Layout;
	Client.LayoutHash = Layout->Header.LayoutHash;
	Client.bFromSnapshot = bFromSnapshot;
	Client.bRealized = false;
	if (Client.Info.LayoutHash != 0 && Client.Info.LayoutHash != Client.LayoutHash)
	{
		UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("Client instance %s: local layout %s differs from the server's %s."), *WorldNode.ToString(),
			*UE::MapForge::LayoutHashToString(Client.LayoutHash), *UE::MapForge::LayoutHashToString(Client.Info.LayoutHash));
	}
	AMapForgeInstance* Instance = Client.Instance;
	if (!Instance)
	{
		Instance = SpawnInstanceActor(WorldNode, Client.Info.Slot, Client.Info.Origin, /*bReplicated*/ false);
		if (!Instance)
		{
			ClientFail(WorldNode);
			return;
		}
		Instance->OnRealized.AddUObject(this, &UMapForgeSubsystem::ClientOnRealized);
		Client.Instance = Instance;
	}
	// Hidden until the local player is there (UpdateLocalVisibility shows it).
	const bool bVisible = WorldNode == LocalCurrentNode || WorldNode == LocalDestinationNode;
	FMapForgeRealizeOptions Options;
	Options.BudgetMilliseconds = UMapForgeSettings::Get().RealizeBudgetMilliseconds;
	if (!Instance->StartRealization(Layout, *Client.Info.MapType, Options))
	{
		ClientFail(WorldNode);
		return;
	}
	Instance->SetContentHidden(!bVisible);
}

void UMapForgeSubsystem::ClientOnRealized(AMapForgeInstance* Instance)
{
	FMapForgeClientInstance* Client = ClientInstances.FindByPredicate([Instance](const FMapForgeClientInstance& C) { return C.Instance == Instance; });
	if (!Client || Client->bRealized)
	{
		return;
	}
	Client->bRealized = true;
	Client->CollisionHash = Instance->ComputeCollisionHash();
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Client instance %s realized%s: layout %s, collision %s."), *Client->Info.WorldNode.ToString(),
		Client->bFromSnapshot ? TEXT(" from the server's snapshot") : TEXT(""), *UE::MapForge::LayoutHashToString(Client->LayoutHash),
		*UE::MapForge::LayoutHashToString(Client->CollisionHash));
	if (Instance->IsContentHidden())
	{
		Instance->SetContentHidden(true);
	}
	const FName WorldNode = Client->Info.WorldNode;
	OnInstanceRealized.Broadcast(WorldNode, Instance);
	TArray<TFunction<void(AMapForgeInstance*)>> Waiters = MoveTemp(Client->Waiters);
	Client->Waiters.Reset();
	for (TFunction<void(AMapForgeInstance*)>& Waiter : Waiters)
	{
		Waiter(Instance);
	}
	UpdateLocalVisibility();
}

void UMapForgeSubsystem::ClientFail(FName WorldNode)
{
	const int32 Index = ClientInstances.IndexOfByPredicate([WorldNode](const FMapForgeClientInstance& C) { return C.Info.WorldNode == WorldNode; });
	if (Index == INDEX_NONE)
	{
		return;
	}
	TArray<TFunction<void(AMapForgeInstance*)>> Waiters = MoveTemp(ClientInstances[Index].Waiters);
	ClientTeardown(ClientInstances[Index]);
	ClientInstances.RemoveAt(Index);
	for (TFunction<void(AMapForgeInstance*)>& Waiter : Waiters)
	{
		Waiter(nullptr);
	}
}

void UMapForgeSubsystem::ClientTeardown(FMapForgeClientInstance& Client)
{
	Client.GenerationId = 0;
	Client.bRealized = false;
	if (AMapForgeInstance* Instance = Client.Instance)
	{
		Instance->OnRealized.RemoveAll(this);
		Instance->Teardown();
		Instance->Destroy();
	}
	Client.Instance = nullptr;
	Client.Layout.Reset();
}

void UMapForgeSubsystem::ClientOnInstanceInfo(const FMapForgeInstanceNetInfo& Info)
{
	const UWorld* World = GetWorld();
	if (!World || World->GetNetMode() != NM_Client || !Info.IsValid())
	{
		return;
	}
	if (FMapForgeClientInstance* Client = FindClientInstanceMutable(Info.WorldNode); Client && Client->Info.SameInputs(Info))
	{
		Client->Info.GraphVersion = Info.GraphVersion;
		Client->Info.LayoutHash = Info.LayoutHash;
	}
	else if (Info.WorldNode == LocalCurrentNode)
	{
		// The local player is in this node but has no (matching) copy: rebuild it.
		ClientRequestInstance(Info, [](AMapForgeInstance*) {});
	}
}

void UMapForgeSubsystem::UpdatePlayerPositions()
{
	for (const FMapForgeInstanceRecord& Record : Records)
	{
		AMapForgeInstance* Instance = Record.Instance;
		if (!Instance || !Instance->GetIsReplicated())
		{
			continue;
		}
		TArray<FMapForgePlayerPosition> Positions;
		for (const TWeakObjectPtr<APlayerController>& Weak : Record.Players)
		{
			const APlayerController* Player = Weak.Get();
			const APawn* Pawn = Player ? Player->GetPawn() : nullptr;
			if (Pawn && Player->PlayerState && !Pawn->IsHidden())
			{
				const FVector Local = Instance->GetActorTransform().InverseTransformPosition(Pawn->GetActorLocation());
				FMapForgePlayerPosition& Position = Positions.AddDefaulted_GetRef();
				Position.Player = Player->PlayerState;
				Position.Position = FIntPoint(FMath::RoundToInt32(Local.X), FMath::RoundToInt32(Local.Y));
			}
		}
		Instance->SetPlayerPositions(MoveTemp(Positions));
	}
}

void UMapForgeSubsystem::SetLocalPlayerNodes(FName Current, FName Destination)
{
	LocalCurrentNode = Current;
	LocalDestinationNode = Destination;
	UpdateLocalVisibility();
}

void UMapForgeSubsystem::TickClientInstances()
{
	if (ClientInstances.IsEmpty())
	{
		return;
	}
	// Client teardown policy: copies the local player does not need are destroyed after a timeout, the oldest first when there are more than MaxLiveInstances.
	const UMapForgeSettings& Settings = UMapForgeSettings::Get();
	const double Now = FPlatformTime::Seconds();
	int32 Live = 0;
	for (FMapForgeClientInstance& Client : ClientInstances)
	{
		const bool bNeeded = Client.Info.WorldNode == LocalCurrentNode || Client.Info.WorldNode == LocalDestinationNode || !Client.Waiters.IsEmpty();
		if (bNeeded)
		{
			Client.UnusedSince = 0.0;
		}
		else if (Client.UnusedSince == 0.0)
		{
			Client.UnusedSince = Now;
		}
		Live += Client.Instance ? 1 : 0;
	}
	for (int32 I = ClientInstances.Num() - 1; I >= 0; --I)
	{
		const FMapForgeClientInstance& Client = ClientInstances[I];
		if (Client.UnusedSince > 0.0 && Now - Client.UnusedSince > Settings.ClientCopyTimeoutSeconds)
		{
			UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Client instance %s: destroyed (unused)."), *Client.Info.WorldNode.ToString());
			ClientTeardown(ClientInstances[I]);
			ClientInstances.RemoveAt(I);
			--Live;
		}
	}
	while (Live > Settings.MaxLiveInstances)
	{
		int32 Oldest = INDEX_NONE;
		for (int32 I = 0; I < ClientInstances.Num(); ++I)
		{
			const FMapForgeClientInstance& Client = ClientInstances[I];
			if (Client.UnusedSince > 0.0 && (Oldest == INDEX_NONE || Client.UnusedSince < ClientInstances[Oldest].UnusedSince))
			{
				Oldest = I;
			}
		}
		if (Oldest == INDEX_NONE)
		{
			break;
		}
		ClientTeardown(ClientInstances[Oldest]);
		ClientInstances.RemoveAt(Oldest);
		--Live;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Ready check (server)

bool UMapForgeSubsystem::StartReadyCheck(APlayerController* Instigator, const FMapForgeRolledLink& Link, AMapForgePortal* Portal)
{
	if (ReadyCheck.bActive)
	{
		return false;
	}
	ReadyCheck = FReadyCheckState();
	ReadyCheck.bActive = true;
	ReadyCheck.Link = Link;
	ReadyCheck.Instigator = Instigator;
	ReadyCheck.Portal = Portal;
	const float Timeout = UMapForgeSettings::Get().ReadyCheckTimeoutSeconds;
	ReadyCheck.Deadline = FPlatformTime::Seconds() + Timeout;
	const FString Prompt = FString::Printf(TEXT("%s wants to enter %s."), Instigator && Instigator->PlayerState ? *Instigator->PlayerState->GetPlayerName() : TEXT("A player"), *Link.ToNode.ToString());
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Ready check: %s -> %s"), *Link.FromNode.ToString(), *Link.ToNode.ToString());
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (!PC)
		{
			continue;
		}
		ReadyCheck.Participants.Add(PC);
		if (PC == Instigator)
		{
			ReadyCheck.Accepted.Add(PC); // Using the portal is the instigator's yes.
		}
		else
		{
			EnsureTravelComponent(PC)->ClientReadyCheckPrompt(Prompt, Timeout);
		}
	}
	TickReadyCheck();
	return true;
}

void UMapForgeSubsystem::AnswerReadyCheck(APlayerController* Player, bool bAccept)
{
	if (!ReadyCheck.bActive || !Player || !ReadyCheck.Participants.Contains(Player))
	{
		return;
	}
	if (!bAccept)
	{
		const FString Name = Player->PlayerState ? Player->PlayerState->GetPlayerName() : GetNameSafe(Player);
		FinishReadyCheck(false, FString::Printf(TEXT("%s is not ready."), *Name));
		return;
	}
	ReadyCheck.Accepted.AddUnique(Player);
	TickReadyCheck();
}

void UMapForgeSubsystem::TickReadyCheck()
{
	if (!ReadyCheck.bActive)
	{
		return;
	}
	// Players that left do not block it.
	ReadyCheck.Participants.RemoveAll([](const TWeakObjectPtr<APlayerController>& P) { return !P.IsValid(); });
	const bool bAll = ReadyCheck.Participants.Num() > 0 && Algo::AllOf(ReadyCheck.Participants, [this](const TWeakObjectPtr<APlayerController>& P)
	{
		return ReadyCheck.Accepted.Contains(P);
	});
	if (bAll)
	{
		FinishReadyCheck(true, FString());
	}
	else if (FPlatformTime::Seconds() > ReadyCheck.Deadline)
	{
		FinishReadyCheck(false, TEXT("Not everyone answered the ready check."));
	}
}

void UMapForgeSubsystem::FinishReadyCheck(bool bPassed, const FString& Reason)
{
	const FReadyCheckState Finished = MoveTemp(ReadyCheck);
	ReadyCheck = FReadyCheckState();
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("Ready check for %s: %s %s"), *Finished.Link.ToNode.ToString(), bPassed ? TEXT("passed") : TEXT("cancelled."), *Reason);
	AMapForgePortal* Portal = Finished.Portal.Get();
	const float DepartureDelay = Portal ? Portal->DepartureDelay : 0.f;
	if (bPassed && Portal)
	{
		Portal->MulticastPortalUsed();
	}
	int32 Index = 0;
	for (const TWeakObjectPtr<APlayerController>& Weak : Finished.Participants)
	{
		APlayerController* PC = Weak.Get();
		UMapForgeTravelComponent* Travel = PC ? EnsureTravelComponent(PC) : nullptr;
		if (!Travel)
		{
			continue;
		}
		Travel->ClientReadyCheckFinished(bPassed, Reason);
		if (bPassed)
		{
			// Whole party (all players), wherever they are.
			Travel->StartTravel(Finished.Link.ToNode, Finished.Link.ToPortal, Index++, DepartureDelay);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Pre-warming

void UMapForgeSubsystem::PrewarmMapType(const UMapForgeMapType* MapType)
{
	if (!MapType)
	{
		return;
	}
	FPrewarm& Prewarm = Prewarms.FindOrAdd(MapType);
	Prewarm.LastRequestSeconds = FPlatformTime::Seconds();
	if (Prewarm.Handles.IsEmpty() && !Prewarm.bComplete)
	{
		StartPrewarmRound(MapType);
	}
}

bool UMapForgeSubsystem::IsPrewarmComplete(const UMapForgeMapType* MapType) const
{
	const FPrewarm* Prewarm = Prewarms.Find(MapType);
	return Prewarm && Prewarm->bComplete;
}

void UMapForgeSubsystem::StartPrewarmRound(const UMapForgeMapType* MapType)
{
	FPrewarm* Prewarm = Prewarms.Find(MapType);
	if (!Prewarm)
	{
		return; // Released meanwhile.
	}
	/**
	 * Round 1: everything reachable from the Map Type.
	 * Later rounds: what the data assets loaded by the previous round reference (room kit -> module prefabs).
	 * Three rounds cover every chain MapForge assets build.
	 */
	TArray<FSoftObjectPath> Paths;
	MapType->GatherPrewarmAssets(Paths);
	Paths.RemoveAll([Prewarm](const FSoftObjectPath& Path) { return Prewarm->Requested.Contains(Path) || Path.ResolveObject() != nullptr; });
	if (Paths.IsEmpty() || Prewarm->Handles.Num() >= 3)
	{
		Prewarm->bComplete = true;
		UE_LOG(LogMapForge, Verbose, TEXT("Pre-warming %s complete (%d round(s), %d asset(s))."), *MapType->GetName(), Prewarm->Handles.Num(), Prewarm->Requested.Num());
		return;
	}
	Prewarm->Requested.Append(Paths);
	UE_LOG(LogMapForge, Verbose, TEXT("Pre-warming %d asset(s) of %s (round %d)."), Paths.Num(), *MapType->GetName(), Prewarm->Handles.Num() + 1);
	static FStreamableManager PrewarmManager;
	TWeakObjectPtr<UMapForgeSubsystem> WeakThis(this);
	TWeakObjectPtr<const UMapForgeMapType> WeakType(MapType);
	Prewarm->Handles.Add(PrewarmManager.RequestAsyncLoad(MoveTemp(Paths), FStreamableDelegate::CreateLambda([WeakThis, WeakType]()
	{
		if (WeakThis.IsValid() && WeakType.IsValid())
		{
			WeakThis->StartPrewarmRound(WeakType.Get());
		}
	}), FStreamableManager::AsyncLoadHighPriority, /*bManageActiveHandle*/ false, /*bStartStalled*/ false, TEXT("MapForgePrewarm")));
}
