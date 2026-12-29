#include "Minimap/MapForgeMinimapSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Layout/MapForgeLayout.h"
#include "MapForgeMapType.h"
#include "MapForgeSettings.h"
#include "MapForgeSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Minimap/MapForgeMinimapMarkerComponent.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeTheme.h"
#include "TextureResource.h"
#include "UObject/Package.h"
#include "World/MapForgeTravelComponent.h"

namespace UE::MapForge::MinimapPrivate
{
	UTexture2D* MakeTexture(const FMapForgeGrid& Grid, const TArray<FColor>& Pixels, const FName Name, const bool bSRGB = false)
	{
		// A second texture with the same name would take the place of the first. In the editor the host and the clients share one process.
		const FName UniqueName = MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), Name);
		UTexture2D* Texture = UTexture2D::CreateTransient(Grid.SizeX, Grid.SizeY, PF_B8G8R8A8, UniqueName);
		if (!Texture)
		{
			return nullptr;
		}
		Texture->SRGB = bSRGB;
		Texture->Filter = TF_Bilinear;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->NeverStream = true;
		FTexture2DMipMap& Mip = Texture->GetPlatformData()->Mips[0];
		FMemory::Memcpy(Mip.BulkData.Lock(LOCK_READ_WRITE), Pixels.GetData(), Pixels.Num() * sizeof(FColor));
		Mip.BulkData.Unlock();
		Texture->UpdateResource();
		return Texture;
	}

	/** UV = Position * zw + xy. Sample (0, 0) is the centre of the first texel. */
	FLinearColor MakeTransform(const FMapForgeGrid& Grid)
	{
		const FVector2D Scale(1.0 / (Grid.CellSize * Grid.SizeX), 1.0 / (Grid.CellSize * Grid.SizeY));
		return FLinearColor(float(0.5 / Grid.SizeX - Grid.Origin.X * Scale.X), float(0.5 / Grid.SizeY - Grid.Origin.Y * Scale.Y), float(Scale.X), float(Scale.Y));
	}
}

bool UMapForgeMinimapSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UMapForgeMinimapSubsystem::Deinitialize()
{
	if (BuildTask.IsValid())
	{
		BuildTask.Wait();
	}
	BuildTask = {};
	Super::Deinitialize();
}

bool UMapForgeMinimapSubsystem::IsTickable() const
{
	return UMapForgeSettings::Get().bEnableMinimap && !IsRunningDedicatedServer() && Super::IsTickable();
}

TStatId UMapForgeMinimapSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMapForgeMinimapSubsystem, STATGROUP_Tickables);
}

AMapForgeInstance* UMapForgeMinimapSubsystem::FindPlayerMap(const APlayerController& Player, FName& OutNode) const
{
	const UMapForgeSubsystem* Session = GetWorld()->GetSubsystem<UMapForgeSubsystem>();
	if (!Session)
	{
		return nullptr;
	}
	AMapForgeInstance* Instance = nullptr;
	if (GetWorld()->GetNetMode() == NM_Client)
	{
		// A remote client plays in its own copy of the map.
		OutNode = Session->GetLocalPlayerNode();
		const FMapForgeClientInstance* Client = Session->FindClientInstance(OutNode);
		Instance = Client ? Client->Instance.Get() : nullptr;
	}
	else
	{
		OutNode = Session->GetPlayerInstance(&Player);
		Instance = Session->GetInstance(OutNode);
	}
	return Instance && Instance->IsRealized() && Instance->GetLayout() ? Instance : nullptr;
}

void UMapForgeMinimapSubsystem::Tick(const float DeltaTime)
{
	Super::Tick(DeltaTime);

	const APlayerController* Player = GEngine->GetFirstLocalPlayerController(GetWorld());
	const UMapForgeTravelComponent* Travel = Player ? Player->FindComponentByClass<UMapForgeTravelComponent>() : nullptr;
	if (!Player || (Travel && Travel->IsTravelling()))
	{
		return; // The last map stays until the player arrives somewhere.
	}

	FName Node;
	AMapForgeInstance* Instance = FindPlayerMap(*Player, Node);
	if (!Instance)
	{
		CloseMap();
		return;
	}
	if (Instance != MapInstance || Node != MapNode || Instance->GetLayout()->Header.LayoutHash != MapLayoutHash)
	{
		ShowMap(Instance, Node);
	}
	if (BuildTask.IsValid())
	{
		if (!BuildTask.IsCompleted())
		{
			return;
		}
		FinishMap();
	}
	if (!HasMap())
	{
		return;
	}

	const UMapForgeSettings& Settings = UMapForgeSettings::Get();
	if (bExplorationPaused)
	{
		if (LastLook)
		{
			// A look with no radius sees nothing. Without a last look the player looks around at once after the pause.
			Fog.Look(Image, *LastLook, 0.0);
			LastLook.Reset();
		}
	}
	else if (const APawn* Pawn = Player->GetPawn())
	{
		const FVector2D Position = WorldToMap(Pawn->GetActorLocation());
		if (!LastLook || FVector2D::Distance(*LastLook, Position) > Fog.GetGrid().CellSize * 0.5)
		{
			LastLook = Position;
			Fog.Look(Image, Position, Settings.MinimapViewRadius);
		}
	}
	FIntRect Changed;
	if (Fog.Step(DeltaTime, Settings.MinimapFogFadeSeconds, Changed))
	{
		UploadFog(Changed);
	}
}

void UMapForgeMinimapSubsystem::ShowMap(AMapForgeInstance* Instance, const FName Node)
{
	CloseMap();
	MapInstance = Instance;
	MapNode = Node;
	MapLayoutHash = Instance->GetLayout()->Header.LayoutHash;

	const UMapForgeSettings& Settings = UMapForgeSettings::Get();
	const UMapForgeMapType* MapType = Instance->GetMapType();
	TArray<FMapForgeThemeMinimapColor> Colors = MapType && MapType->Theme ? MapType->Theme->MinimapGroundColors : TArray<FMapForgeThemeMinimapColor>();
	BuildTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Layout = Instance->GetLayout(), Colors = MoveTemp(Colors), CellSize = Settings.MinimapCellSize, MaxSize = Settings.MinimapMaxSize]
	{
		FPictures Pictures;
		Pictures.Image = FMapForgeMinimapImage::Build(*Layout, CellSize, MaxSize);
		// Regions are large, so coarse pixels are enough.
		Pictures.Ground = FMapForgeMinimapGround::Build(*Layout, Colors, CellSize * 4.0, MaxSize);
		return Pictures;
	});
}

void UMapForgeMinimapSubsystem::FinishMap()
{
	using namespace UE::MapForge::MinimapPrivate;

	FPictures Pictures = MoveTemp(BuildTask.GetResult());
	BuildTask = {};
	Image = MoveTemp(Pictures.Image);
	GroundGrid = Pictures.Ground.Grid;
	const AMapForgeInstance* Instance = MapInstance.Get();
	if (!Image.Grid.IsValid() || !Instance)
	{
		return;
	}

	const FMapLayout& Layout = *Instance->GetLayout();
	LayoutMarkers.Reset();
	auto AddMarker = [this](const FGameplayTag& Tag, const FMapForgeId Id, const FTransform& Transform)
	{
		FMapForgeMinimapMarker& Marker = LayoutMarkers.AddDefaulted_GetRef();
		Marker.Tag = Tag;
		Marker.Id = Id;
		Marker.Position = FVector2D(Transform.GetLocation());
	};
	for (const FMapPortal& Portal : Layout.Portals)
	{
		AddMarker(Portal.Kind, Portal.Id, Portal.Transform);
	}
	for (const FMapPOI& POI : Layout.POIs)
	{
		AddMarker(POI.Type, POI.Id, POI.Transform);
	}
	TArray<FMapAnchor> Anchors;
	Instance->GatherAnchors(Anchors);
	for (const FMapAnchor& Anchor : Anchors)
	{
		AddMarker(Anchor.Tag, Anchor.Id, Anchor.Transform);
	}

	const UMapForgeSettings& Settings = UMapForgeSettings::Get();
	const FVector2D Size = FVector2D(Image.Grid.SizeX - 1, Image.Grid.SizeY - 1) * Image.Grid.CellSize;
	Fog.Init(FMapForgeGrid::FromBounds(FBox2D(Image.Grid.Origin, Image.Grid.Origin + Size), FMath::Max<double>(Settings.MinimapFogCellSize, Image.Grid.CellSize)));
	if (const FMapForgeSavedExploration* Saved = Explorations.Find(MapNode); Saved && Saved->LayoutHash == MapLayoutHash)
	{
		Fog.Restore(*Saved);
	}
	LastLook.Reset();
	MapTexture = MakeTexture(Image.Grid, Image.Pixels, TEXT("MapForgeMinimap"));
	GroundTexture = MakeTexture(GroundGrid, Pictures.Ground.Pixels, TEXT("MapForgeMinimapGround"), true);
	FogTexture = MakeTexture(Fog.GetGrid(), Fog.GetPixels(), TEXT("MapForgeMinimapFog"));
	OnMapChanged.Broadcast();
}

void UMapForgeMinimapSubsystem::CloseMap()
{
	const bool bHadMap = HasMap();
	StoreExploration();
	BuildTask = {};
	MapTexture = nullptr;
	GroundTexture = nullptr;
	FogTexture = nullptr;
	LayoutMarkers.Reset();
	MapInstance.Reset();
	ServerInstance.Reset();
	MapNode = NAME_None;
	MapLayoutHash = 0;
	if (bHadMap)
	{
		OnMapChanged.Broadcast();
	}
}

void UMapForgeMinimapSubsystem::StoreExploration()
{
	if (HasMap())
	{
		FMapForgeSavedExploration& Saved = Explorations.FindOrAdd(MapNode);
		Saved.WorldNode = MapNode;
		Saved.LayoutHash = MapLayoutHash;
		Fog.Save(Saved);
	}
}

void UMapForgeMinimapSubsystem::UploadFog(const FIntRect& Rect) const
{
	if (!FogTexture)
	{
		return;
	}
	// The render thread reads the data later, so it gets its own copy.
	const int32 Pitch = Rect.Width() * sizeof(FColor);
	uint8* Data = static_cast<uint8*>(FMemory::Malloc(SIZE_T(Pitch) * Rect.Height()));
	for (int32 Row = 0; Row < Rect.Height(); ++Row)
	{
		FMemory::Memcpy(Data + SIZE_T(Row) * Pitch, &Fog.GetPixels()[Fog.GetGrid().Index(Rect.Min.X, Rect.Min.Y + Row)], Pitch);
	}
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(Rect.Min.X, Rect.Min.Y, 0, 0, Rect.Width(), Rect.Height());
	FogTexture->UpdateTextureRegions(0, 1, Region, Pitch, sizeof(FColor), Data, [](uint8* SrcData, const FUpdateTextureRegion2D* Regions)
	{
		FMemory::Free(SrcData);
		delete Regions;
	});
}

FVector2D UMapForgeMinimapSubsystem::WorldToMap(const FVector& WorldLocation) const
{
	const AMapForgeInstance* Instance = MapInstance.Get();
	return Instance ? FVector2D(Instance->GetActorTransform().InverseTransformPosition(WorldLocation)) : FVector2D::ZeroVector;
}

bool UMapForgeMinimapSubsystem::IsExplored(const FVector& WorldLocation) const
{
	return HasMap() && Fog.IsExplored(WorldToMap(WorldLocation));
}

TArray<FMapForgeMinimapMarker> UMapForgeMinimapSubsystem::GetMarkers() const
{
	TArray<FMapForgeMinimapMarker> Markers;
	if (!HasMap())
	{
		return Markers;
	}
	const AMapForgeInstance* Server = GetServerInstance();
	for (const FMapForgeMinimapMarker& Marker : LayoutMarkers)
	{
		if (Fog.IsExplored(Marker.Position))
		{
			Markers.Add_GetRef(Marker).bDone = Server && Server->IsElementDone(Marker.Id);
		}
	}

	const FMapForgeGrid& Grid = Image.Grid;
	const FBox2D MapBox(Grid.Origin, Grid.Position(Grid.SizeX - 1, Grid.SizeY - 1));
	for (const TWeakObjectPtr<UMapForgeMinimapMarkerComponent>& Weak : ActorMarkers)
	{
		const UMapForgeMinimapMarkerComponent* Component = Weak.Get();
		AActor* Actor = Component ? Component->GetOwner() : nullptr;
		if (!Actor || !Component->bShowMarker || Actor->IsHidden())
		{
			continue;
		}
		const FVector2D Position = WorldToMap(Actor->GetActorLocation());
		// Actors of the other maps of the session are outside of this one.
		const bool bShown = MapBox.IsInside(Position)
			&& (Component->Visibility == EMapForgeMinimapVisibility::Always
				|| (Component->Visibility == EMapForgeMinimapVisibility::Explored && Fog.IsExplored(Position))
				|| (Component->Visibility == EMapForgeMinimapVisibility::InSight && Fog.IsVisible(Position)));
		if (bShown)
		{
			FMapForgeMinimapMarker& Marker = Markers.AddDefaulted_GetRef();
			Marker.Tag = Component->MarkerTag;
			Marker.Actor = Actor;
			Marker.Position = Position;
		}
	}
	return Markers;
}

TMap<APlayerState*, FVector2D> UMapForgeMinimapSubsystem::GetOtherPlayers() const
{
	TMap<APlayerState*, FVector2D> Players;
	const AGameStateBase* GameState = GetWorld()->GetGameState();
	const APlayerController* LocalPlayer = GEngine->GetFirstLocalPlayerController(GetWorld());
	if (!HasMap() || !GameState || !LocalPlayer)
	{
		return Players;
	}
	if (const AMapForgeInstance* Server = GetServerInstance())
	{
		for (const FMapForgePlayerPosition& Entry : Server->GetPlayerPositions())
		{
			if (Entry.Player && Entry.Player != LocalPlayer->PlayerState)
			{
				Players.Add(Entry.Player, FVector2D(Entry.Position));
			}
		}
	}
	const FMapForgeGrid& Grid = Image.Grid;
	const FBox2D MapBox(Grid.Origin, Grid.Position(Grid.SizeX - 1, Grid.SizeY - 1));
	for (APlayerState* Player : GameState->PlayerArray)
	{
		const APawn* Pawn = Player && Player != LocalPlayer->PlayerState ? Player->GetPawn() : nullptr;
		if (Pawn && !Pawn->IsHidden())
		{
			// Pawns in the other maps of the session are outside of this one.
			if (const FVector2D Position = WorldToMap(Pawn->GetActorLocation()); MapBox.IsInside(Position))
			{
				Players.Add(Player, Position);
			}
		}
	}
	return Players;
}

const AMapForgeInstance* UMapForgeMinimapSubsystem::GetServerInstance() const
{
	if (GetWorld()->GetNetMode() != NM_Client)
	{
		return MapInstance.Get();
	}
	if (!ServerInstance.IsValid())
	{
		for (TActorIterator<AMapForgeInstance> It(GetWorld()); It; ++It)
		{
			if (It->GetIsReplicated() && It->GetNetInfo().WorldNode == MapNode)
			{
				ServerInstance = *It;
				break;
			}
		}
	}
	return ServerInstance.Get();
}

void UMapForgeMinimapSubsystem::RegisterMarker(UMapForgeMinimapMarkerComponent& Marker)
{
	ActorMarkers.AddUnique(&Marker);
}

void UMapForgeMinimapSubsystem::UnregisterMarker(UMapForgeMinimapMarkerComponent& Marker)
{
	ActorMarkers.RemoveSwap(&Marker);
}

void UMapForgeMinimapSubsystem::SetMaterialParameters(UMaterialInstanceDynamic* Material) const
{
	if (!Material || !HasMap())
	{
		return;
	}
	Material->SetTextureParameterValue(TEXT("MapTexture"), MapTexture);
	Material->SetTextureParameterValue(TEXT("GroundTexture"), GroundTexture);
	Material->SetTextureParameterValue(TEXT("FogTexture"), FogTexture);
	Material->SetVectorParameterValue(TEXT("MapTransform"), UE::MapForge::MinimapPrivate::MakeTransform(Image.Grid));
	Material->SetVectorParameterValue(TEXT("GroundTransform"), UE::MapForge::MinimapPrivate::MakeTransform(GroundGrid));
	Material->SetVectorParameterValue(TEXT("FogTransform"), UE::MapForge::MinimapPrivate::MakeTransform(Fog.GetGrid()));
}

void UMapForgeMinimapSubsystem::ExportExploration(TArray<FMapForgeSavedExploration>& Out) const
{
	Out.Reset();
	for (const TPair<FName, FMapForgeSavedExploration>& Pair : Explorations)
	{
		if (!HasMap() || Pair.Key != MapNode)
		{
			Out.Add(Pair.Value);
		}
	}
	if (HasMap())
	{
		FMapForgeSavedExploration& Saved = Out.AddDefaulted_GetRef();
		Saved.WorldNode = MapNode;
		Saved.LayoutHash = MapLayoutHash;
		Fog.Save(Saved);
	}
}

void UMapForgeMinimapSubsystem::ImportExploration(const TArray<FMapForgeSavedExploration>& Saved)
{
	ResetExploration();
	for (const FMapForgeSavedExploration& Exploration : Saved)
	{
		Explorations.Add(Exploration.WorldNode, Exploration);
	}
}

void UMapForgeMinimapSubsystem::ResetExploration()
{
	// Closing stores the open map, so the list is emptied after it.
	CloseMap();
	Explorations.Reset();
}

void UMapForgeMinimapSubsystem::KeepExploration(const TConstArrayView<FName> WorldNodes)
{
	if (!MapNode.IsNone() && !WorldNodes.Contains(MapNode))
	{
		CloseMap();
	}
	for (auto It = Explorations.CreateIterator(); It; ++It)
	{
		if (!WorldNodes.Contains(It.Key()))
		{
			It.RemoveCurrent();
		}
	}
}
