#include "Realization/MapForgeRealizer_Prefabs.h"

#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "MapForgeModule.h"
#include "Realization/MapForgeAnchorMarker.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "Realization/MapForgeTheme.h"
#include "Util/MapForgeNodeUtil.h"

namespace UE::MapForge::Private
{
	FString TagLeafName(const FGameplayTag& Tag)
	{
		FString Name = Tag.GetTagName().ToString();
		int32 Dot;
		return Name.FindLastChar(TEXT('.'), Dot) ? Name.RightChop(Dot + 1) : Name;
	}
}

void UMapForgeRealizer_Prefabs::GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const
{
	OutDependencies.Add(UMapForgeRealizer_Terrain::StaticClass());
}

FMapForgeId UMapForgeRealizer_Prefabs::MakeMarkerAnchorId(FMapForgeId POIId, const FString& MarkerName)
{
	// SplitMix64 over the POI id and the name's CRC: identical on every machine, independent of spawn order.
	uint64 H = POIId.Value ^ (uint64(FCrc::StrCrc32(*MarkerName)) * 0x9e3779b97f4a7c15ull) ^ 0x4d46416e63686f72ull;
	H ^= H >> 30;
	H *= 0xbf58476d1ce4e5b9ull;
	H ^= H >> 27;
	H *= 0x94d049bb133111ebull;
	H ^= H >> 31;
	return FMapForgeId(H != 0 ? H : 1);
}

void UMapForgeRealizer_Prefabs::Prepare(FMapForgePrepareContext& Ctx)
{
	using namespace UE::MapForge;

	const FMapLayout& Layout = Ctx.Layout;
	for (const FMapPOI& POI : Layout.POIs)
	{
		FMapPOIContent Content;
		if (!UMapForgeTheme::ResolvePOIContent(Ctx.Theme, POI, Content))
		{
			Ctx.Warning(FString::Printf(TEXT("POI %s (%s) has no content (set its content or a theme prefab set for %s)."),
				*POI.Id.ToString(), *POI.Type.ToString(), *(POI.Content.ThemeKey.IsValid() ? POI.Content.ThemeKey : POI.Type).ToString()));
			continue;
		}
		const bool bActor = !Content.PrefabActor.IsNull();
		const bool bLevel = !bActor && bLevelInstances && !Content.PrefabLevel.IsNull();
		if (!bActor && !bLevel)
		{
			continue; // PCG-only content (MapForgePCG dresses it).
		}
		FPlacement& Placement = Placements.AddDefaulted_GetRef();
		Placement.POIId = POI.Id;
		Placement.Type = POI.Type;
		Placement.AreaLevel = POI.AreaLevel;
		// The pad is flat (Flatten Footprints), so its centre height is the ground under the whole prefab.
		const FVector2D Center = NodeUtil::Pos2D(POI.Transform);
		Placement.Transform = FTransform(POI.Transform.GetRotation(), FVector(Center.X, Center.Y, Layout.HeightField.SampleHeight(Center) + HeightOffset));
		if (bActor)
		{
			Placement.ActorClass = Content.PrefabActor.ToSoftObjectPath();
			Ctx.RequestAsset(Placement.ActorClass);
		}
		else
		{
			// Streamed by the level streaming system itself; nothing to preload.
			Placement.Level = Content.PrefabLevel.ToSoftObjectPath();
		}
	}
	Placements.Sort([](const FPlacement& A, const FPlacement& B) { return A.POIId < B.POIId; });
	NextPlacement = 0;
}

EMapForgeApplyResult UMapForgeRealizer_Prefabs::Apply(FMapForgeApplyContext& Ctx)
{
	using namespace UE::MapForge::Private;

	UWorld* World = Ctx.Instance.GetWorld();
	InstanceTransform = Ctx.Instance.GetActorTransform();
	InstanceName = Ctx.Instance.GetName();
	bool bStartedLevels = false;

	while (Placements.IsValidIndex(NextPlacement))
	{
		const int32 Index = NextPlacement++;
		const FPlacement& Placement = Placements[Index];
		const FString Label = FString::Printf(TEXT("%s_%s_%s"), *Ctx.Instance.GetActorNameOrLabel(), *TagLeafName(Placement.Type), *Placement.POIId.ToString().Right(6));

		if (Placement.ActorClass.IsValid())
		{
			UClass* Class = Cast<UClass>(Placement.ActorClass.ResolveObject());
			AActor* Actor = Class ? SpawnActor(Ctx, Class, Placement.Transform, Label) : nullptr;
			if (!Actor)
			{
				UE_LOG(LogMapForge, Warning, TEXT("%s: could not spawn prefab %s for POI %s."), *Ctx.Instance.GetActorNameOrLabel(), *Placement.ActorClass.ToString(), *Placement.POIId.ToString());
			}
			else
			{
				TArray<UMapForgeAnchorMarker*> Components;
				Actor->GetComponents<UMapForgeAnchorMarker>(Components);
				TArray<FFoundMarker> Markers;
				for (const UMapForgeAnchorMarker* Marker : Components)
				{
					Markers.Add({ Marker->MarkerName.IsNone() ? Marker->GetName() : Marker->MarkerName.ToString(), Marker });
				}
				AddMarkerAnchors(Placement, Markers);
			}
		}
		else if (World && Placement.Level.IsValid())
		{
			ULevelStreamingDynamic::FLoadLevelInstanceParams Params(World, Placement.Level.GetLongPackageName(), Placement.Transform * InstanceTransform);
			// One unique name per instance and POI. Must match on every machine for networking.
			const FString LevelName = FString::Printf(TEXT("%s_%s"), *InstanceName, *Placement.POIId.ToString());
			Params.OptionalLevelNameOverride = &LevelName;
			// Editor previews must not create packages that look like real content.
			Params.bLoadAsTempPackage = !World->IsGameWorld();
			bool bSuccess = false;
			ULevelStreamingDynamic* Streaming = ULevelStreamingDynamic::LoadLevelInstance(Params, bSuccess);
			if (!bSuccess || !Streaming)
			{
				UE_LOG(LogMapForge, Warning, TEXT("%s: could not stream level %s for POI %s."), *Ctx.Instance.GetActorNameOrLabel(), *Placement.Level.ToString(), *Placement.POIId.ToString());
			}
			else
			{
				Streaming->OnLevelShown.AddUniqueDynamic(this, &UMapForgeRealizer_Prefabs::HandleLevelShown);
				StreamedLevels.Add(Streaming);
				StreamedPlacement.Add(Index);
				StreamedDone.Add(false);
				bStartedLevels = true;
			}
		}

		if (Ctx.ShouldYield())
		{
			break;
		}
	}

	if (bStartedLevels && World && !World->IsGameWorld())
	{
		// Editor worlds do not stream levels on their own: load the preview's Level Instances right away.
		World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
		CollectLoadedLevels();
	}
	return Placements.IsValidIndex(NextPlacement) ? EMapForgeApplyResult::Continue : EMapForgeApplyResult::Done;
}

void UMapForgeRealizer_Prefabs::AddMarkerAnchors(const FPlacement& Placement, TArray<FFoundMarker>& Markers)
{
	// Name order (then position) makes duplicate-name suffixes deterministic.
	Markers.Sort([](const FFoundMarker& A, const FFoundMarker& B)
	{
		if (A.Name != B.Name)
		{
			return A.Name < B.Name;
		}
		const FVector PA = A.Marker->GetComponentLocation();
		const FVector PB = B.Marker->GetComponentLocation();
		return PA.X != PB.X ? PA.X < PB.X : (PA.Y != PB.Y ? PA.Y < PB.Y : PA.Z < PB.Z);
	});

	TArray<FMapForgeId>& Ids = POIAnchors.FindOrAdd(Placement.POIId);
	for (int32 I = 0; I < Markers.Num(); ++I)
	{
		const UMapForgeAnchorMarker* Marker = Markers[I].Marker;
		if (!Marker->Tag.IsValid())
		{
			UE_LOG(LogMapForge, Warning, TEXT("Anchor marker %s in the prefab of POI %s has no tag; skipped."), *Markers[I].Name, *Placement.POIId.ToString());
			continue;
		}
		FString Name = Markers[I].Name;
		int32 Duplicate = 0;
		for (int32 J = I - 1; J >= 0 && Markers[J].Name == Markers[I].Name; --J)
		{
			++Duplicate;
		}
		if (Duplicate > 0)
		{
			UE_LOG(LogMapForge, Warning, TEXT("Anchor marker name '%s' is used more than once in the prefab of POI %s; give markers unique names."), *Name, *Placement.POIId.ToString());
			Name += FString::Printf(TEXT("_%d"), Duplicate);
		}

		FMapAnchor& Anchor = Anchors.AddDefaulted_GetRef();
		Anchor.Id = MakeMarkerAnchorId(Placement.POIId, Name);
		Anchor.Tag = Marker->Tag;
		FTransform Local = Marker->GetComponentTransform().GetRelativeTransform(InstanceTransform);
		Local.SetScale3D(FVector::OneVector);
		Anchor.Transform = Local;
		Anchor.Radius = Marker->Radius;
		Anchor.AreaLevel = Placement.AreaLevel;
		Anchor.Params = Marker->Params;
		Ids.Add(Anchor.Id);
	}
	Ids.Sort();
	Anchors.StableSort([](const FMapAnchor& A, const FMapAnchor& B) { return A.Id < B.Id; });
}

void UMapForgeRealizer_Prefabs::HandleLevelShown()
{
	CollectLoadedLevels();
}

void UMapForgeRealizer_Prefabs::CollectLoadedLevels()
{
	for (int32 I = 0; I < StreamedLevels.Num(); ++I)
	{
		if (StreamedDone[I])
		{
			continue;
		}
		ULevelStreamingDynamic* Streaming = StreamedLevels[I];
		if (!Streaming || Streaming->GetLevelStreamingState() == ELevelStreamingState::FailedToLoad)
		{
			StreamedDone[I] = true;
			UE_LOG(LogMapForge, Warning, TEXT("Level Instance for POI %s failed to load."), *Placements[StreamedPlacement[I]].POIId.ToString());
			continue;
		}
		ULevel* Level = Streaming->GetLoadedLevel();
		if (!Level || !Streaming->IsLevelVisible())
		{
			continue;
		}
		StreamedDone[I] = true;
		TArray<FFoundMarker> Markers;
		for (AActor* Actor : Level->Actors)
		{
			if (!Actor)
			{
				continue;
			}
			TArray<UMapForgeAnchorMarker*> Components;
			Actor->GetComponents<UMapForgeAnchorMarker>(Components);
			for (const UMapForgeAnchorMarker* Marker : Components)
			{
				// Actor names are the same in every copy of the level, so they keep ids stable.
				Markers.Add({ Marker->MarkerName.IsNone() ? FString::Printf(TEXT("%s.%s"), *Actor->GetName(), *Marker->GetName()) : Marker->MarkerName.ToString(), Marker });
			}
		}
		AddMarkerAnchors(Placements[StreamedPlacement[I]], Markers);
	}
}

bool UMapForgeRealizer_Prefabs::IsAsyncWorkPending() const
{
	for (int32 I = 0; I < StreamedLevels.Num(); ++I)
	{
		const ULevelStreamingDynamic* Streaming = StreamedLevels[I];
		if (StreamedDone[I] || !Streaming)
		{
			continue;
		}
		if (Streaming->GetLevelStreamingState() == ELevelStreamingState::FailedToLoad)
		{
			continue;
		}
		return true;
	}
	return false;
}

void UMapForgeRealizer_Prefabs::PumpAsyncWork(bool bBlocking)
{
	// Non-blocking: the engine streams the levels; only pick up the ones that became visible.
	UWorld* World = bBlocking && GetTypedOuter<AMapForgeInstance>() ? GetTypedOuter<AMapForgeInstance>()->GetWorld() : nullptr;
	if (World)
	{
		World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
	}
	CollectLoadedLevels();
}

void UMapForgeRealizer_Prefabs::Teardown()
{
	UWorld* World = nullptr;
	for (ULevelStreamingDynamic* Streaming : StreamedLevels)
	{
		if (IsValid(Streaming))
		{
			Streaming->OnLevelShown.RemoveAll(this);
			Streaming->SetIsRequestingUnloadAndRemoval(true);
			World = Streaming->GetWorld();
		}
	}
	const bool bHadLevels = !StreamedLevels.IsEmpty();
	StreamedLevels.Reset();
	StreamedPlacement.Reset();
	StreamedDone.Reset();
	if (bHadLevels && World && !World->IsGameWorld() && !World->bIsTearingDown)
	{
		// Editor worlds do not stream on their own: unload the preview's Level Instances now.
		World->FlushLevelStreaming(EFlushLevelStreamingType::Full);
	}
	Super::Teardown();
}

void UMapForgeRealizer_Prefabs::GetOwnedActors(TArray<AActor*>& OutActors) const
{
	Super::GetOwnedActors(OutActors);
	for (const ULevelStreamingDynamic* Streaming : StreamedLevels)
	{
		if (const ULevel* Level = IsValid(Streaming) ? Streaming->GetLoadedLevel() : nullptr)
		{
			for (AActor* Actor : Level->Actors)
			{
				if (IsValid(Actor))
				{
					OutActors.Add(Actor);
				}
			}
		}
	}
}

void UMapForgeRealizer_Prefabs::ResetPreparedData()
{
	Placements.Reset();
	NextPlacement = 0;
	Anchors.Reset();
	POIAnchors.Reset();
}
