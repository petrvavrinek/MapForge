#include "Realization/MapForgeRealizer_RoomKit.h"

#include "Algo/Count.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MapForgeModule.h"
#include "Realization/MapForgeCutawayComponent.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeTheme.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Rooms/MapForgeRoomPlacement.h"

namespace UE::MapForge::Private
{
	FStreamableManager& RoomKitStreamable()
	{
		static FStreamableManager Manager;
		return Manager;
	}

	/** Uniform [0, 1) from an id, the same on every machine. */
	float IdFraction(FMapForgeId Id, uint64 Salt)
	{
		uint64 H = Id.Value ^ (Salt * 0x9e3779b97f4a7c15ull);
		H ^= H >> 33;
		H *= 0xff51afd7ed558ccdull;
		H ^= H >> 33;
		return float(H >> 40) / float(1 << 24);
	}
}

void UMapForgeRealizer_RoomKit::Prepare(FMapForgePrepareContext& Ctx)
{
	const FMapLayout& Layout = Ctx.Layout;
	if (!Layout.Rooms.IsPlaced())
	{
		return;
	}
	Rooms = Layout.Rooms;
	// Pieces are keyed by the heightfield chunk grid (the same tiles terrain and nav use).
	const FMapHeightField& Height = Layout.HeightField;
	ChunkOrigin = Height.Origin;
	ChunkSize = FMath::Max(double(Height.ChunkCells) * Height.CellSize, 100.0);
	CutawayBounds = Layout.Header.Bounds.bIsValid ? Layout.Header.Bounds : FBox2D(ChunkOrigin, ChunkOrigin + FVector2D(Height.NumVertsX, Height.NumVertsY) * Height.CellSize);
	// The kit hard-references its modules, so they load with it. Prefab classes load in Apply, once the kit is readable.
	Ctx.RequestAsset(Rooms.Kit);
}

FIntPoint UMapForgeRealizer_RoomKit::ChunkOf(const FVector2D& Position) const
{
	return FIntPoint(FMath::FloorToInt32((Position.X - ChunkOrigin.X) / ChunkSize), FMath::FloorToInt32((Position.Y - ChunkOrigin.Y) / ChunkSize));
}

bool UMapForgeRealizer_RoomKit::ResolvePieces(FMapForgeApplyContext& Ctx)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::Private;

	Kit = Cast<UMapForgeRoomKit>(Rooms.Kit.ResolveObject());
	if (!Kit)
	{
		Kit = Cast<UMapForgeRoomKit>(Rooms.Kit.TryLoad());
	}
	if (!Kit)
	{
		UE_LOG(LogMapForge, Warning, TEXT("%s: room kit %s could not be loaded; the dungeon stays empty."), *Ctx.Instance.GetActorNameOrLabel(), *Rooms.Kit.ToString());
		return false;
	}
	const FString Prefix = Ctx.Instance.GetActorNameOrLabel();
	const FVector Lift(0.0, 0.0, HeightOffset);

	auto FindModule = [this](const FSoftObjectPath& Path) -> const UMapForgeRoomModule*
	{
		for (const UMapForgeRoomModule* Module : Kit->Modules)
		{
			if (Module && FSoftObjectPath(Module) == Path)
			{
				return Module;
			}
		}
		return nullptr;
	};
	auto SocketTransform = [](const UMapForgeRoomModule& Module, const FTransform& Room, int32 Socket)
	{
		const FMapForgeRoomSocket& S = Module.Sockets[Socket];
		const Rooms::FPose Pose = Rooms::FPose::FromTransform(Room);
		const FVector2D Location = Pose.TransformPoint(S.Location);
		return FTransform(FRotator(0.0, Rooms::NormalizeYaw(Pose.Yaw + S.Yaw), 0.0), FVector(Location.X, Location.Y, 0.0));
	};

	TArray<const UMapForgeRoomModule*> Modules;
	for (int32 R = 0; R < Rooms.Rooms.Num(); ++R)
	{
		const FMapRoomPlacement& Room = Rooms.Rooms[R];
		const UMapForgeRoomModule* Module = FindModule(Room.Module);
		Modules.Add(Module);
		if (!Module)
		{
			UE_LOG(LogMapForge, Warning, TEXT("%s: module %s of room %d is not in kit %s."), *Prefix, *Room.Module.ToString(), R, *Kit->GetName());
			continue;
		}
		// The room.
		FPiece& Piece = Pieces.AddDefaulted_GetRef();
		Piece.Kind = EPieceKind::Room;
		Piece.Owner = R;
		Piece.Transform = Room.Transform;
		Piece.Transform.AddToTranslation(Lift);
		Piece.Chunk = ChunkOf(FVector2D(Room.Transform.GetLocation()));
		Piece.Class = Module->Prefab.ToSoftObjectPath();
		if (const FMapForgeThemePrefabSet* Set = Ctx.Theme && Module->ThemeKey.IsValid() ? Ctx.Theme->FindPrefabSet(Module->ThemeKey) : nullptr)
		{
			const int32 Variant = Set->PickVariant(IdFraction(Room.Id, 1));
			if (Set->Variants.IsValidIndex(Variant) && !Set->Variants[Variant].PrefabActor.IsNull())
			{
				Piece.Class = Set->Variants[Variant].PrefabActor.ToSoftObjectPath();
			}
		}
		Piece.Label = FString::Printf(TEXT("%s_Room%02d_%s"), *Prefix, R, *Module->GetName());

		// Caps in every socket no connection uses (the portal socket included: the portal stands in front of a wall).
		for (int32 S = 0; S < Module->Sockets.Num(); ++S)
		{
			if (Room.UsedSockets.Contains(S))
			{
				continue;
			}
			FPiece& Cap = Pieces.AddDefaulted_GetRef();
			Cap.Kind = EPieceKind::Cap;
			Cap.Owner = R;
			Cap.Socket = S;
			Cap.Transform = SocketTransform(*Module, Room.Transform, S);
			Cap.Transform.AddToTranslation(Lift);
			Cap.Chunk = ChunkOf(FVector2D(Cap.Transform.GetLocation()));
			const FMapForgeRoomCap* Entry = Kit->FindCap(Module->Sockets[S].SizeTag);
			Cap.Class = Entry ? Entry->WallCap.ToSoftObjectPath() : FSoftObjectPath();
			Cap.Label = FString::Printf(TEXT("%s_Room%02d_Cap%d"), *Prefix, R, S);
		}
	}
	for (int32 C = 0; bSpawnDoors && C < Rooms.Connections.Num(); ++C)
	{
		const FMapRoomConnection& Connection = Rooms.Connections[C];
		const UMapForgeRoomModule* Module = Modules.IsValidIndex(Connection.RoomA) ? Modules[Connection.RoomA] : nullptr;
		if (!Module || !Module->Sockets.IsValidIndex(Connection.SocketA))
		{
			continue;
		}
		const FMapForgeRoomCap* Entry = Kit->FindCap(Module->Sockets[Connection.SocketA].SizeTag);
		if (!Entry || Entry->Door.IsNull())
		{
			continue;
		}
		FPiece& Door = Pieces.AddDefaulted_GetRef();
		Door.Kind = EPieceKind::Door;
		Door.Owner = C;
		Door.Socket = Connection.SocketA;
		Door.Transform = SocketTransform(*Module, Rooms.Rooms[Connection.RoomA].Transform, Connection.SocketA);
		Door.Transform.AddToTranslation(Lift);
		Door.Chunk = ChunkOf(FVector2D(Door.Transform.GetLocation()));
		Door.Class = Entry->Door.ToSoftObjectPath();
		Door.Label = FString::Printf(TEXT("%s_Door%02d"), *Prefix, C);
	}

	Pieces.Sort([](const FPiece& A, const FPiece& B)
	{
		if (A.Chunk.Y != B.Chunk.Y) { return A.Chunk.Y < B.Chunk.Y; }
		if (A.Chunk.X != B.Chunk.X) { return A.Chunk.X < B.Chunk.X; }
		if (A.Kind != B.Kind) { return A.Kind < B.Kind; }
		if (A.Owner != B.Owner) { return A.Owner < B.Owner; }
		return A.Socket < B.Socket;
	});

	TArray<FSoftObjectPath> ToLoad;
	for (const FPiece& Piece : Pieces)
	{
		if (Piece.Class.IsValid() && !Piece.Class.ResolveObject())
		{
			ToLoad.AddUnique(Piece.Class);
		}
	}
	if (!ToLoad.IsEmpty())
	{
		LoadHandle = RoomKitStreamable().RequestAsyncLoad(MoveTemp(ToLoad), FStreamableDelegate(), FStreamableManager::AsyncLoadHighPriority);
	}
	return true;
}

void UMapForgeRealizer_RoomKit::SetUpCutaway(FMapForgeApplyContext& Ctx)
{
	const UWorld* World = Ctx.Instance.GetWorld();
	if (!bCutaway || !World || !World->IsGameWorld() || World->GetNetMode() == NM_DedicatedServer || Pieces.IsEmpty())
	{
		return;
	}
	Cutaway = CreateComponent<UMapForgeCutawayComponent>(Ctx);
	Cutaway->Radius = CutawayRadius;
	Cutaway->Height = CutawayHeight;
	Cutaway->Softness = CutawaySoftness;
	Cutaway->CameraOffset = CutawayCameraOffset;
	Cutaway->FadeTime = CutawayFadeTime;
	const FTransform& ToWorld = Ctx.Instance.GetActorTransform();
	FBox2D WorldBounds(ForceInit);
	for (const FVector2D& Corner : { CutawayBounds.Min, CutawayBounds.Max, FVector2D(CutawayBounds.Min.X, CutawayBounds.Max.Y), FVector2D(CutawayBounds.Max.X, CutawayBounds.Min.Y) })
	{
		const FVector P = ToWorld.TransformPosition(FVector(Corner.X, Corner.Y, 0.0));
		WorldBounds += FVector2D(P.X, P.Y);
	}
	Cutaway->Bounds = WorldBounds;
	Cutaway->RegisterComponent();
	Cutaway->ClearCut();
}

void UMapForgeRealizer_RoomKit::AddToCutaway(AActor& Actor)
{
	if (!Cutaway)
	{
		return;
	}
	TInlineComponentArray<UPrimitiveComponent*> Primitives(&Actor);
	for (UPrimitiveComponent* Primitive : Primitives)
	{
		bool bCut = false;
		for (int32 Slot = 0; Slot < Primitive->GetNumMaterials(); ++Slot)
		{
			UMaterialInterface* Material = Primitive->GetMaterial(Slot);
			if (!Material || Material->IsA<UMaterialInstanceDynamic>())
			{
				continue;
			}
			TObjectPtr<UMaterialInstanceDynamic>* Found = CutawayMaterials.Find(Material);
			if (!Found)
			{
				float Unused = 0.f;
				UMaterialInstanceDynamic* Dynamic = nullptr;
				if (Material->GetScalarParameterValue(FHashedMaterialParameterInfo(UMapForgeCutawayComponent::RadiusParameter), Unused))
				{
					Dynamic = UMaterialInstanceDynamic::Create(Material, this);
					Cutaway->Materials.Add(Dynamic);
				}
				Found = &CutawayMaterials.Add(Material, Dynamic);
			}
			if (*Found)
			{
				Primitive->SetMaterial(Slot, *Found);
				bCut = true;
			}
		}
		if (bCut && Primitive->IsCollisionEnabled())
		{
			Cutaway->Occluders.Add(Primitive);
		}
	}
}

EMapForgeApplyResult UMapForgeRealizer_RoomKit::Apply(FMapForgeApplyContext& Ctx)
{
	if (!Rooms.IsPlaced())
	{
		return EMapForgeApplyResult::Done;
	}
	if (!bResolved)
	{
		bResolved = true;
		if (!ResolvePieces(Ctx))
		{
			return EMapForgeApplyResult::Done;
		}
		SetUpCutaway(Ctx);
	}
	if (LoadHandle.IsValid() && LoadHandle->IsLoadingInProgress())
	{
		if (!Ctx.IsBlocking())
		{
			return EMapForgeApplyResult::Continue;
		}
		LoadHandle->WaitUntilComplete();
	}

	while (Pieces.IsValidIndex(NextPiece))
	{
		FPiece& Piece = Pieces[NextPiece++];
		UClass* Class = Piece.Class.IsValid() ? Cast<UClass>(Piece.Class.ResolveObject()) : nullptr;
		if (!Class)
		{
			if (Piece.Class.IsValid())
			{
				UE_LOG(LogMapForge, Warning, TEXT("%s: could not load %s for %s."), *Ctx.Instance.GetActorNameOrLabel(), *Piece.Class.ToString(), *Piece.Label);
			}
		}
		else if (AActor* Actor = SpawnActor(Ctx, Class, Piece.Transform, Piece.Label))
		{
			Piece.Actor = Actor;
			AddToCutaway(*Actor);
		}
		else
		{
			UE_LOG(LogMapForge, Warning, TEXT("%s: could not spawn %s."), *Ctx.Instance.GetActorNameOrLabel(), *Piece.Label);
		}
		if (Ctx.ShouldYield())
		{
			break;
		}
	}
	return Pieces.IsValidIndex(NextPiece) ? EMapForgeApplyResult::Continue : EMapForgeApplyResult::Done;
}

int32 UMapForgeRealizer_RoomKit::GetPieceCount(EPieceKind Kind) const
{
	return Algo::CountIf(Pieces, [Kind](const FPiece& P) { return P.Kind == Kind; });
}

int32 UMapForgeRealizer_RoomKit::GetSpawnedCount(EPieceKind Kind) const
{
	return Algo::CountIf(Pieces, [Kind](const FPiece& P) { return P.Kind == Kind && P.Actor.IsValid(); });
}

TArray<FIntPoint> UMapForgeRealizer_RoomKit::GetChunkKeys() const
{
	TArray<FIntPoint> Keys;
	for (const FPiece& Piece : Pieces)
	{
		if (Keys.IsEmpty() || Keys.Last() != Piece.Chunk)
		{
			Keys.Add(Piece.Chunk); // Pieces are sorted by chunk.
		}
	}
	return Keys;
}

TArray<AActor*> UMapForgeRealizer_RoomKit::GetChunkActors(const FIntPoint& Chunk) const
{
	TArray<AActor*> Out;
	for (const FPiece& Piece : Pieces)
	{
		if (Piece.Chunk == Chunk && Piece.Actor.IsValid())
		{
			Out.Add(Piece.Actor.Get());
		}
	}
	return Out;
}

void UMapForgeRealizer_RoomKit::Teardown()
{
	if (LoadHandle.IsValid())
	{
		LoadHandle->CancelHandle();
		LoadHandle.Reset();
	}
	Super::Teardown();
}

void UMapForgeRealizer_RoomKit::ResetPreparedData()
{
	Rooms = FMapRoomGraph();
	Pieces.Reset();
	NextPiece = 0;
	bResolved = false;
	Kit = nullptr;
	Cutaway = nullptr;
	CutawayMaterials.Reset();
	CutawayBounds = FBox2D(ForceInit);
}
