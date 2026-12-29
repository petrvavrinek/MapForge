#include "MapForgeSubsystem.h"

#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Hash/CityHash.h"
#include "Kismet/GameplayStatics.h"
#include "Layout/MapForgeLayout.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeMapType.h"
#include "MapForgeModule.h"
#include "Minimap/MapForgeMinimapSubsystem.h"
#include "Realization/MapForgeInstance.h"
#include "VisualLogger/VisualLogger.h"
#include "World/MapForgeTravelComponent.h"

FString UMapForgeSubsystem::GetPlayerSaveKey(const APlayerController* Player)
{
	if (!Player)
	{
		return FString();
	}
	if (const APlayerState* PlayerState = Player->PlayerState)
	{
		const FUniqueNetIdRepl& NetId = PlayerState->GetUniqueId();
		if (NetId.IsValid())
		{
			return NetId.ToString();
		}
	}
	int32 Index = 0;
	if (const UWorld* World = Player->GetWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It, ++Index)
		{
			if (It->Get() == Player)
			{
				break;
			}
		}
	}
	return FString::Printf(TEXT("Player%d"), Index);
}

uint64 UMapForgeSubsystem::ComputeWorldHash(const FMapForgeRolledWorld& World)
{
	FString Text = FString::Printf(TEXT("%d;"), World.WorldSeed);
	for (const FMapForgeRolledNode& Node : World.Nodes)
	{
		Text += FString::Printf(TEXT("%s|%s|%d;"), *Node.Id.ToString(), *FSoftObjectPath(Node.MapType.Get()).ToString(), Node.Seed);
	}
	const FTCHARToUTF8 Utf8(*Text);
	return CityHash64(Utf8.Get(), Utf8.Length());
}

bool UMapForgeSubsystem::DidLayoutChangeSinceSave(FName WorldNode) const
{
	const FMapForgeInstanceRecord* Record = FindRecord(WorldNode);
	return Record && Record->bLayoutChangedSinceSave;
}

bool UMapForgeSubsystem::ExportSession(FMapForgeSessionSave& OutSave) const
{
	OutSave = FMapForgeSessionSave();
	if (!HasSession())
	{
		return false;
	}
	OutSave.WorldAsset = WorldAsset.Get();
	OutSave.WorldSeed = Rolled.WorldSeed;
	OutSave.Options = SessionOptions;
	OutSave.WorldHash = ComputeWorldHash(Rolled);

	for (const FMapForgeInstanceRecord& Record : Records)
	{
		FMapForgeSavedNode& Node = OutSave.Nodes.AddDefaulted_GetRef();
		Node.Id = Record.Node.Id;
		Node.MapType = FSoftObjectPath(Record.Node.MapType.Get());
		Node.Seed = Record.Node.Seed;
		// Not generated since a load: keep the hash the state was saved against.
		Node.LayoutHash = Record.LayoutHash ? Record.LayoutHash : Record.SavedLayoutHash;
		Node.State = Record.State;
	}

	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (!PC)
		{
			continue;
		}
		FMapForgeSavedPlayer Player;
		Player.PlayerKey = GetPlayerSaveKey(PC);
		const UMapForgeTravelComponent* Travel = PC->FindComponentByClass<UMapForgeTravelComponent>();
		if (Travel && Travel->IsTravelling())
		{
			// Mid-travel: resume at the destination's player starts.
			Player.WorldNode = Travel->GetTravelDestination();
		}
		else
		{
			Player.WorldNode = GetPlayerInstance(PC);
			const AMapForgeInstance* Instance = GetInstance(Player.WorldNode);
			const APawn* Pawn = PC->GetPawn();
			if (Instance && Pawn)
			{
				const FTransform Local = Pawn->GetActorTransform().GetRelativeTransform(Instance->GetActorTransform());
				Player.bHasLocation = true;
				Player.LocalLocation = Local.GetLocation();
				Player.LocalYaw = float(Local.Rotator().Yaw);
			}
		}
		if (!Player.WorldNode.IsNone())
		{
			OutSave.Players.Add(MoveTemp(Player));
		}
	}
	if (const UMapForgeMinimapSubsystem* Minimap = GetWorld()->GetSubsystem<UMapForgeMinimapSubsystem>())
	{
		Minimap->ExportExploration(OutSave.Exploration);
	}
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("MapForge session exported: %s, seed %d, %d node(s), %d player(s)."), *GetNameSafe(WorldAsset), OutSave.WorldSeed,
		OutSave.Nodes.Num(), OutSave.Players.Num());
	return true;
}

bool UMapForgeSubsystem::ImportSession(const FMapForgeSessionSave& Save, bool bRestorePlayers)
{
	if (Save.Version > FMapForgeSessionSave::CurrentVersion)
	{
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("ImportSession: save version %d is newer than this build (%d)."), Save.Version, FMapForgeSessionSave::CurrentVersion);
		return false;
	}
	UMapForgeWorldAsset* LoadedWorld = Save.WorldAsset.LoadSynchronous();
	if (!LoadedWorld)
	{
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("ImportSession: cannot load world asset '%s'."), *Save.WorldAsset.ToString());
		return false;
	}
	// A running travel would keep its player out of the restore (StartTravel refuses while travelling).
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const UMapForgeTravelComponent* Travel = It->Get() ? It->Get()->FindComponentByClass<UMapForgeTravelComponent>() : nullptr;
		if (Travel && Travel->IsTravelling())
		{
			UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("ImportSession: %s is travelling; load after the travel ends."), *GetNameSafe(It->Get()));
			return false;
		}
	}
	if (!StartSessionWithOptions(LoadedWorld, Save.WorldSeed, Save.Options))
	{
		return false;
	}
	// A persistent node can be older than the world around it, so its seed does not come from the world seed.
	for (const FMapForgeSavedNode& Node : Save.Nodes)
	{
		FMapForgeInstanceRecord* Record = FindRecord(Node.Id);
		FMapForgeRolledNode* RolledNode = Rolled.Nodes.FindByPredicate([&Node](const FMapForgeRolledNode& N) { return N.Id == Node.Id; });
		if (Record && RolledNode && Record->Node.bPersistent && FSoftObjectPath(Record->Node.MapType.Get()) == Node.MapType)
		{
			Record->Node.Seed = Node.Seed;
			RolledNode->Seed = Node.Seed;
		}
	}

	const uint64 WorldHash = ComputeWorldHash(Rolled);
	if (Save.WorldHash != 0 && Save.WorldHash != WorldHash)
	{
		UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("ImportSession: world '%s' changed since the save (rolled world hash %s, saved %s). State of nodes that still match is kept."),
			*LoadedWorld->GetName(), *UE::MapForge::LayoutHashToString(WorldHash), *UE::MapForge::LayoutHashToString(Save.WorldHash));
	}
	int32 Restored = 0;
	for (const FMapForgeSavedNode& Node : Save.Nodes)
	{
		FMapForgeInstanceRecord* Record = FindRecord(Node.Id);
		if (!Record)
		{
			UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("ImportSession: node '%s' no longer exists; its saved state is dropped."), *Node.Id.ToString());
			continue;
		}
		if (FSoftObjectPath(Record->Node.MapType.Get()) != Node.MapType)
		{
			UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("ImportSession: node '%s' now uses Map Type '%s' (saved with '%s'); its saved state is dropped."), *Node.Id.ToString(),
				*GetNameSafe(Record->Node.MapType), *Node.MapType.ToString());
			continue;
		}
		if (Record->Node.Seed != Node.Seed)
		{
			// Same Map Type, another seed: element ids are stable, the layout check after generation prunes what moved away.
			UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("ImportSession: node '%s' rolled seed %d, saved with seed %d."), *Node.Id.ToString(), Record->Node.Seed, Node.Seed);
		}
		Record->State = Node.State;
		Record->SavedLayoutHash = Node.LayoutHash;
		++Restored;
	}
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("MapForge session imported: %s, seed %d, state of %d/%d saved node(s) restored."), *LoadedWorld->GetName(), Save.WorldSeed, Restored,
		Save.Nodes.Num());
	if (UMapForgeMinimapSubsystem* Minimap = GetWorld()->GetSubsystem<UMapForgeMinimapSubsystem>())
	{
		Minimap->ImportExploration(Save.Exploration);
	}
	OnSessionImported.Broadcast(Save);

	if (!bRestorePlayers)
	{
		SendAllPlayersToStart();
		return true;
	}
	PendingPlayerRestores = Save.Players;
	TArray<APlayerController*> Unmatched;
	int32 Index = 0;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It, ++Index)
	{
		if (APlayerController* PC = It->Get())
		{
			if (!RestorePlayer(PC, /*bAnyEntry*/ false, Index))
			{
				Unmatched.Add(PC);
			}
		}
	}
	// Keys can change between sessions (no online subsystem, another PIE instance): the rest take the remaining places in order.
	const FName Start = WorldAsset->GetStartNode();
	for (APlayerController* PC : Unmatched)
	{
		if (!RestorePlayer(PC, /*bAnyEntry*/ true, Index))
		{
			EnsureTravelComponent(PC)->StartTravel(Start, NAME_None, Index);
		}
		++Index;
	}
	return true;
}

bool UMapForgeSubsystem::RestorePlayer(APlayerController* Player, bool bAnyEntry, int32 ArrivalIndex)
{
	if (!Player || PendingPlayerRestores.IsEmpty())
	{
		return false;
	}
	int32 Found = INDEX_NONE;
	if (bAnyEntry)
	{
		// Only places whose key no connected player can claim any more.
		for (int32 i = 0; i < PendingPlayerRestores.Num() && Found == INDEX_NONE; ++i)
		{
			bool bClaimed = false;
			for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It && !bClaimed; ++It)
			{
				bClaimed = It->Get() && It->Get() != Player && GetPlayerSaveKey(It->Get()) == PendingPlayerRestores[i].PlayerKey;
			}
			Found = bClaimed ? INDEX_NONE : i;
		}
	}
	else
	{
		const FString Key = GetPlayerSaveKey(Player);
		Found = PendingPlayerRestores.IndexOfByPredicate([&Key](const FMapForgeSavedPlayer& P) { return P.PlayerKey == Key; });
	}
	if (Found == INDEX_NONE)
	{
		return false;
	}
	const FMapForgeSavedPlayer Saved = PendingPlayerRestores[Found];
	PendingPlayerRestores.RemoveAt(Found);

	FName Node = Saved.WorldNode;
	bool bHasLocation = Saved.bHasLocation;
	if (!FindRecord(Node))
	{
		UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("%s: saved node '%s' no longer exists; going to the start."), *GetNameSafe(Player), *Node.ToString());
		Node = WorldAsset->GetStartNode();
		bHasLocation = false;
	}
	UMapForgeTravelComponent* Travel = EnsureTravelComponent(Player);
	UE_VLOG_UELOG(this, LogMapForge, Log, TEXT("%s: restoring saved place '%s' in %s."), *GetNameSafe(Player), *Saved.PlayerKey, *Node.ToString());
	return bHasLocation ? Travel->StartTravelToLocation(Node, Saved.LocalLocation, Saved.LocalYaw, ArrivalIndex) : Travel->StartTravel(Node, NAME_None, ArrivalIndex);
}

void UMapForgeSubsystem::CheckLayoutAgainstSave(FMapForgeInstanceRecord& Record, const FMapLayout& Layout)
{
	const uint64 Saved = Record.SavedLayoutHash;
	Record.SavedLayoutHash = 0;
	if (Saved == 0 || Saved == Layout.Header.LayoutHash)
	{
		return;
	}
	Record.bLayoutChangedSinceSave = true;

	TSet<FMapForgeId> Ids;
	for (const FMapRegion& Region : Layout.Regions)
	{
		Ids.Add(Region.Id);
	}
	for (const FMapPath& Path : Layout.Paths)
	{
		Ids.Add(Path.Id);
	}
	for (const FMapPOI& POI : Layout.POIs)
	{
		Ids.Add(POI.Id);
		Ids.Append(POI.Anchors);
	}
	for (const FMapPortal& Portal : Layout.Portals)
	{
		Ids.Add(Portal.Id);
	}
	for (const FMapAnchor& Anchor : Layout.Anchors)
	{
		Ids.Add(Anchor.Id);
	}
	for (const FMapRoomPlacement& Room : Layout.Rooms.Rooms)
	{
		Ids.Add(Room.Id);
	}
	int32 Dropped = 0;
	for (auto It = Record.State.ElementState.CreateIterator(); It; ++It)
	{
		if (!Ids.Contains(It.Key()))
		{
			It.RemoveCurrent();
			++Dropped;
		}
	}
	UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("Instance %s: layout %s differs from the saved %s (the graph changed since the save). Dropped %d element state(s) whose id is gone; saved player positions here are not used."),
		*Record.Node.Id.ToString(), *UE::MapForge::LayoutHashToString(Layout.Header.LayoutHash), *UE::MapForge::LayoutHashToString(Saved), Dropped);
}

bool UMapForgeSubsystem::SaveSessionToSlot(const FString& SlotName, int32 UserIndex)
{
	UMapForgeSaveGame* SaveGame = Cast<UMapForgeSaveGame>(UGameplayStatics::CreateSaveGameObject(UMapForgeSaveGame::StaticClass()));
	if (!SaveGame || !ExportSession(SaveGame->Session))
	{
		return false;
	}
	if (!UGameplayStatics::SaveGameToSlot(SaveGame, SlotName, UserIndex))
	{
		UE_VLOG_UELOG(this, LogMapForge, Error, TEXT("SaveSessionToSlot: writing slot '%s' failed."), *SlotName);
		return false;
	}
	return true;
}

bool UMapForgeSubsystem::LoadSessionFromSlot(const FString& SlotName, int32 UserIndex, bool bRestorePlayers)
{
	const UMapForgeSaveGame* SaveGame = Cast<UMapForgeSaveGame>(UGameplayStatics::LoadGameFromSlot(SlotName, UserIndex));
	if (!SaveGame || !SaveGame->Session.IsValid())
	{
		UE_VLOG_UELOG(this, LogMapForge, Warning, TEXT("LoadSessionFromSlot: slot '%s' holds no MapForge session."), *SlotName);
		return false;
	}
	return ImportSession(SaveGame->Session, bRestorePlayers);
}
