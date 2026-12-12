#include "Realization/MapForgeRealizer_NavMesh.h"

#include "AI/NavDataGenerator.h"
#include "Algo/AnyOf.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/BoxComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "MapForgeModule.h"
#include "MapForgeSettings.h"
#include "NavigationSystem.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Realization/MapForgeInstance.h"

namespace UE::MapForge::NavMesh::Private
{
	/** Navigation tick step used while blocking (the world does not tick then). */
	constexpr float BlockingTickSeconds = 1.f / 30.f;

	const TCHAR* GenerationName(ERuntimeGenerationType Type)
	{
		switch (Type)
		{
		case ERuntimeGenerationType::Static: return TEXT("Static");
		case ERuntimeGenerationType::DynamicModifiersOnly: return TEXT("DynamicModifiersOnly");
		case ERuntimeGenerationType::Dynamic: return TEXT("Dynamic");
		default: return TEXT("?");
		}
	}

	/** Lets game-thread completions (async collision cooking) and worker results arrive while blocking. */
	void PumpWhileBlocking()
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FPlatformProcess::Sleep(0.001f);
	}
}

bool UMapForgeRealizer_NavMesh::ShouldBuildIn(const UWorld* World)
{
	// Never in editor worlds: the navigation system would spawn navmesh data into the edited level.
	if (!World || !World->IsGameWorld())
	{
		return false;
	}
	return World->GetNetMode() != NM_Client || UMapForgeSettings::Get().bBuildNavMeshOnClients;
}

void UMapForgeRealizer_NavMesh::Prepare(FMapForgePrepareContext& Ctx)
{
	const FMapLayout& Layout = Ctx.Layout;
	const FMapHeightField& HF = Layout.HeightField;
	float MinZ = TNumericLimits<float>::Max();
	float MaxZ = TNumericLimits<float>::Lowest();
	for (const FMapHeightFieldChunk& Chunk : HF.Chunks)
	{
		for (const float H : Chunk.Heights)
		{
			MinZ = FMath::Min(MinZ, H);
			MaxZ = FMath::Max(MaxZ, H);
		}
	}
	if (MinZ > MaxZ)
	{
		MinZ = MaxZ = 0.f;
	}

	FBox2D XY = Layout.Header.Bounds;
	if (!XY.bIsValid && HF.NumVertsX > 1 && HF.NumVertsY > 1)
	{
		XY = FBox2D(HF.Origin, HF.Origin + FVector2D(HF.NumVertsX - 1, HF.NumVertsY - 1) * HF.CellSize);
	}
	if (!XY.bIsValid)
	{
		Ctx.Warning(TEXT("The layout has no bounds; no navigation is built."));
		LocalBounds = FBox(ForceInit);
		return;
	}
	LocalBounds = FBox(FVector(XY.Min.X - BoundsMarginXY, XY.Min.Y - BoundsMarginXY, MinZ - BoundsMarginBelow),
		FVector(XY.Max.X + BoundsMarginXY, XY.Max.Y + BoundsMarginXY, MaxZ + BoundsMarginAbove));
}

bool UMapForgeRealizer_NavMesh::IsContentPending(const FMapForgeApplyContext& Ctx, bool bBlocking) const
{
	bool bPending = false;
	for (UMapForgeRealizer* Realizer : Ctx.Instance.GetRealizers())
	{
		if (Realizer == this)
		{
			break; // Realizers after this one (Anchors) wait for the navmesh instead.
		}
		Realizer->PumpAsyncWork(bBlocking);
		bPending |= Realizer->IsAsyncWorkPending();
	}
	return bPending;
}

void UMapForgeRealizer_NavMesh::AddBounds(FMapForgeApplyContext& Ctx, UNavigationSystemV1& NavSys)
{
	AMapForgeInstance& Instance = Ctx.Instance;
	UWorld* World = Instance.GetWorld();
	WorldBounds = LocalBounds.TransformBy(Instance.GetActorTransform());

	/**
	 * Components register before their geometry exists (terrain chunks get their mesh and cooked collision later), so their navigation octree entries still
	 * have the bounds of an empty mesh.
	 * Refresh them now that everything is built.
	 */
	TArray<AActor*> Actors;
	Actors.Add(&Instance);
	for (UMapForgeRealizer* Realizer : Instance.GetRealizers())
	{
		if (Realizer == this)
		{
			break;
		}
		Realizer->GetOwnedActors(Actors);
	}
	int32 Refreshed = 0;
	for (AActor* Actor : Actors)
	{
		Actor->ForEachComponent<UPrimitiveComponent>(/*bIncludeFromChildActors*/ false, [&Refreshed](UPrimitiveComponent* Component)
		{
			if (Component->IsRegistered() && Component->CanEverAffectNavigation())
			{
				UNavigationSystemV1::UpdateComponentInNavOctree(*Component);
				++Refreshed;
			}
		});
	}

	/**
	 * One bounds volume per instance.
	 * A runtime-spawned volume has no brush, so a box component gives it its extent (the navigation system reads volume bounds through
	 * AActor::GetComponentsBoundingBox).
	 * The volume reports itself when it registers (still without the box: an empty area the navigation system skips); the update below carries the real bounds
	 * and is applied in the same navigation tick.
	 */
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient | RF_DuplicateTransient | RF_TextExportTransient;
	Params.OverrideLevel = Instance.GetLevel();
	Params.Owner = &Instance;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const FTransform VolumeTransform(FQuat::Identity, WorldBounds.GetCenter());
	ANavMeshBoundsVolume* Volume = World->SpawnActor<ANavMeshBoundsVolume>(ANavMeshBoundsVolume::StaticClass(), VolumeTransform, Params);
	if (!Volume)
	{
		Finish(Ctx, false, TEXT("could not spawn the navigation bounds volume"));
		return;
	}
	UBoxComponent* Box = NewObject<UBoxComponent>(Volume, TEXT("NavBounds"), RF_Transient);
	Box->SetBoxExtent(WorldBounds.GetExtent(), /*bUpdateOverlaps*/ false);
	Box->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
	Box->SetGenerateOverlapEvents(false);
	Box->SetCanEverAffectNavigation(false);
	Box->SetHiddenInGame(true);
	Box->SetupAttachment(Volume->GetRootComponent());
	Volume->AddInstanceComponent(Box);
	Box->RegisterComponent();
#if WITH_EDITOR
	Volume->SetActorLabel(FString::Printf(TEXT("NavMeshBounds_%s"), *Instance.GetActorNameOrLabel()), /*bMarkDirty*/ false);
#endif
	BoundsVolume = Volume;
	NavSys.OnNavigationBoundsUpdated(Volume);

	UE_LOG(LogMapForge, Verbose, TEXT("%s: navigation bounds %s, volume reports %s (%d primitives refreshed in the navigation octree)"),
		*Instance.GetActorNameOrLabel(), *WorldBounds.ToString(), *Volume->GetComponentsBoundingBox(/*bNonColliding*/ true).ToString(), Refreshed);
}

bool UMapForgeRealizer_NavMesh::IsBuildDone(UNavigationSystemV1& NavSys) const
{
	// The navigation system applies bounds requests on its tick; until then the generator does not know the area.
	const uint32 VolumeId = BoundsVolume ? BoundsVolume->GetUniqueID() : 0;
	const bool bRegistered = BoundsVolume && Algo::AnyOf(NavSys.GetNavigationBounds(), [VolumeId](const FNavigationBounds& Bounds) { return Bounds.UniqueID == VolumeId; });
	if (!bRegistered || NavSys.HasDirtyAreasQueued())
	{
		return false;
	}
	bool bAnyNavMesh = false;
	for (TActorIterator<ARecastNavMesh> It(NavSys.GetWorld()); It; ++It)
	{
		const FRecastNavMeshGenerator* Generator = static_cast<const FRecastNavMeshGenerator*>(It->GetGenerator());
		if (!Generator)
		{
			continue;
		}
		bAnyNavMesh = true;
		if (Generator->HasDirtyTiles(WorldBounds))
		{
			return false;
		}
	}
	return bAnyNavMesh;
}

void UMapForgeRealizer_NavMesh::FeedTileGenerator(const FMapForgeApplyContext& Ctx, UWorld& World) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MapForgeNavMeshFeedTileGenerator);
	// A tick adds every finished tile to the navmesh on the game thread: only start one that fits in what is left.
	double LongestTickSeconds = 0.0005;
	while (Ctx.GetRemainingSeconds() > 2.0 * LongestTickSeconds)
	{
		bool bAnyTasks = false;
		for (TActorIterator<ARecastNavMesh> It(&World); It; ++It)
		{
			const FNavDataGenerator* Generator = It->GetGenerator();
			if (Generator && Generator->GetNumRemaningBuildTasks() > 0)
			{
				bAnyTasks = true;
				// Collects finished tiles and starts new tasks up to the generator's worker limit.
				const double Start = FPlatformTime::Seconds();
				It->TickAsyncBuild(0.f);
				LongestTickSeconds = FMath::Max(LongestTickSeconds, FPlatformTime::Seconds() - Start);
			}
		}
		if (!bAnyTasks)
		{
			return;
		}
		// Give the workers time to finish tiles before collecting again.
		FPlatformProcess::SleepNoStats(0.0005f);
	}
}

int32 UMapForgeRealizer_NavMesh::CountPendingTiles(UWorld& World) const
{
	int32 Count = 0;
	for (TActorIterator<ARecastNavMesh> It(&World); It; ++It)
	{
		if (const FRecastNavMeshGenerator* Generator = static_cast<const FRecastNavMeshGenerator*>(It->GetGenerator()))
		{
			Count += Generator->GetDirtyTilesCount(WorldBounds);
		}
	}
	return Count;
}

void UMapForgeRealizer_NavMesh::Finish(FMapForgeApplyContext& Ctx, bool bInReady, const FString& Message)
{
	bReady = bInReady;
	Step = EStep::Done;
	if (!Message.IsEmpty())
	{
		UE_LOG(LogMapForge, Warning, TEXT("%s: NavMesh: %s"), *Ctx.Instance.GetActorNameOrLabel(), *Message);
	}
}

EMapForgeApplyResult UMapForgeRealizer_NavMesh::Apply(FMapForgeApplyContext& Ctx)
{
	using namespace UE::MapForge::NavMesh::Private;
	AMapForgeInstance& Instance = Ctx.Instance;
	UWorld* World = Instance.GetWorld();
	if (Step == EStep::Done || !ShouldBuildIn(World) || !LocalBounds.IsValid)
	{
		Step = EStep::Done;
		return EMapForgeApplyResult::Done;
	}
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!NavSys)
	{
		if (World->GetNetMode() == NM_Client)
		{
			// The project asked for client navmeshes (bBuildNavMeshOnClients) but the engine created no navigation here.
			Finish(Ctx, false, TEXT("no navigation system on this client (enable Navigation System > Allow Client Side Navigation)"));
		}
		else
		{
			// A world without navigation is a valid choice (World Settings > Enable Navigation System): nothing to build.
			UE_LOG(LogMapForge, Log, TEXT("%s: NavMesh: no navigation system in this world, skipped"), *Instance.GetActorNameOrLabel());
			Finish(Ctx, false, FString());
		}
		return EMapForgeApplyResult::Done;
	}

	const bool bBlocking = Ctx.IsBlocking();
	for (;;)
	{
		const double Now = FPlatformTime::Seconds();
		if (StepStartSeconds <= 0.0)
		{
			StepStartSeconds = Now;
		}
		switch (Step)
		{
		case EStep::WaitForContent:
			if (IsContentPending(Ctx, bBlocking) && Now - StepStartSeconds < BuildTimeoutSeconds)
			{
				if (!bBlocking)
				{
					return EMapForgeApplyResult::Continue;
				}
				PumpWhileBlocking();
				break;
			}
			ContentWaitMilliseconds = (Now - StepStartSeconds) * 1000.0;
			if (IsContentPending(Ctx, bBlocking))
			{
				UE_LOG(LogMapForge, Warning, TEXT("%s: NavMesh: earlier realizers still have async work after %.1f s; building with what exists."),
					*Instance.GetActorNameOrLabel(), BuildTimeoutSeconds);
			}
			Step = EStep::AddBounds;
			break;

		case EStep::AddBounds:
			AddBounds(Ctx, *NavSys);
			if (Step == EStep::Done)
			{
				return EMapForgeApplyResult::Done;
			}
			Step = EStep::WaitForBuild;
			StepStartSeconds = Now;
			if (!bBlocking)
			{
				return EMapForgeApplyResult::Continue;
			}
			break;

		case EStep::WaitForBuild:
		{
			for (TActorIterator<ARecastNavMesh> It(World); It; ++It)
			{
				if (It->GetRuntimeGenerationMode() != ERuntimeGenerationType::Dynamic)
				{
					Finish(Ctx, false, FString::Printf(TEXT("%s has Runtime Generation = %s; MapForge instances need Dynamic (Project Settings > Navigation Mesh)."),
						*It->GetName(), GenerationName(It->GetRuntimeGenerationMode())));
					return EMapForgeApplyResult::Done;
				}
			}
			if (IsBuildDone(*NavSys))
			{
				BuildMilliseconds = (Now - StepStartSeconds) * 1000.0;
				Finish(Ctx, true, FString());
				UE_LOG(LogMapForge, Log, TEXT("%s: navmesh built in %.0f ms (waited %.0f ms for collision first), bounds %.0f x %.0f m"),
					*Instance.GetActorNameOrLabel(), BuildMilliseconds, ContentWaitMilliseconds,
					WorldBounds.GetSize().X / 100.0, WorldBounds.GetSize().Y / 100.0);
				return EMapForgeApplyResult::Done;
			}
			if (Now - StepStartSeconds >= BuildTimeoutSeconds)
			{
				int32 NavMeshes = 0;
				for (TActorIterator<ARecastNavMesh> It(World); It; ++It)
				{
					++NavMeshes;
				}
				Finish(Ctx, false, FString::Printf(TEXT("build not finished after %.1f s: %d tile(s) in the bounds still pending, %d navmesh(es), dirty areas queued: %s, building locked: %s, bounds %s.%s"),
					BuildTimeoutSeconds, CountPendingTiles(*World), NavMeshes, NavSys->HasDirtyAreasQueued() ? TEXT("yes") : TEXT("no"),
					NavSys->IsNavigationBuildingLocked() ? TEXT("yes") : TEXT("no"), *WorldBounds.ToString(),
					NavMeshes == 0 ? TEXT(" No navmesh was created: check Navigation System > Auto Create Navigation Data.") : TEXT("")));
				return EMapForgeApplyResult::Done;
			}
			if (!bBlocking)
			{
				if (bFeedTileGenerator && !NavSys->HasDirtyAreasQueued())
				{
					FeedTileGenerator(Ctx, *World);
				}
				return EMapForgeApplyResult::Continue;
			}
			// Blocking: nobody ticks the world, so advance the navigation system (bounds requests, dirty areas, tile results).
			NavSys->Tick(BlockingTickSeconds);
			PumpWhileBlocking();
			break;
		}

		case EStep::Done:
		default:
			return EMapForgeApplyResult::Done;
		}
	}
}

void UMapForgeRealizer_NavMesh::GetOwnedActors(TArray<AActor*>& OutActors) const
{
	Super::GetOwnedActors(OutActors);
	if (IsValid(BoundsVolume))
	{
		OutActors.Add(BoundsVolume);
	}
}

void UMapForgeRealizer_NavMesh::Teardown()
{
	check(IsInGameThread());
	// Removing the volume removes the bounds: the navigation system drops the instance's tiles.
	if (IsValid(BoundsVolume) && !BoundsVolume->IsActorBeingDestroyed())
	{
		BoundsVolume->Destroy(/*bNetForce*/ false, /*bShouldModifyLevel*/ false);
	}
	BoundsVolume = nullptr;
	Super::Teardown();
}

void UMapForgeRealizer_NavMesh::ResetPreparedData()
{
	LocalBounds = FBox(ForceInit);
	WorldBounds = FBox(ForceInit);
	Step = EStep::WaitForContent;
	StepStartSeconds = 0.0;
	BuildMilliseconds = 0.0;
	ContentWaitMilliseconds = 0.0;
	bReady = false;
}
