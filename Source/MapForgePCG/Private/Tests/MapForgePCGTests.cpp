#include "Async/TaskGraphInterfaces.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeMapType.h"
#include "MapForgeRealizer_PCGScatter.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"
#include "Realization/MapForgeRealizer_Anchors.h"
#include "Realization/MapForgeRealizer_NavMesh.h"
#include "Misc/AutomationTest.h"
#include "PCGComponent.h"
#include "PCGGraph.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_Prefabs.h"
#include "Realization/MapForgeTheme.h"
#include "Subsystems/PCGSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "Util/MapForgeNodeUtil.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::PCGTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
	const TCHAR* ExampleMapType = TEXT("/MapForge/Examples/Forest/MFMT_Example_Forest.MFMT_Example_Forest");

	/** A temporary game world, destroyed with this object. */
	struct FTestWorld
	{
		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MapForgePCGTest"));
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
		}

		~FTestWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(/*bInformEngineOfWorld*/ false);
		}

		AMapForgeInstance* SpawnInstance(const FTransform& Transform) const
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags = RF_Transient;
			return World->SpawnActor<AMapForgeInstance>(AMapForgeInstance::StaticClass(), Transform, Params);
		}

		UWorld* World = nullptr;
	};

	TSharedPtr<FMapForgeGenerateResult> Generate(const UMapForgeMapType& MapType, int32 Seed)
	{
		TArray<FMapForgeDiagnostic> Diagnostics;
		FMapForgeGenerateRequest Request;
		Request.Graph = MapType.Compile(Diagnostics);
		if (!Request.Graph)
		{
			return nullptr;
		}
		Request.Seed = Seed;
		Request.MapTypeId = MapType.GetMapTypeId();
		Request.MaxAttempts = MapType.MaxAttempts;
		return MakeShared<FMapForgeGenerateResult>(FMapForgeExecutor::Generate(Request));
	}

	/** ISM components on the instance that no realizer created itself (i.e. spawned by the PCG graphs). */
	TArray<UInstancedStaticMeshComponent*> GetScatterISMs(const AMapForgeInstance& Instance)
	{
		TSet<const UActorComponent*> Own;
		for (const UMapForgeRealizer* Realizer : Instance.GetRealizers())
		{
			for (const UActorComponent* C : Realizer->GetCreatedComponents())
			{
				Own.Add(C);
			}
		}
		TArray<UInstancedStaticMeshComponent*> All;
		Instance.GetComponents<UInstancedStaticMeshComponent>(All);
		return All.FilterByPredicate([&Own](const UInstancedStaticMeshComponent* C) { return !Own.Contains(C); });
	}

	enum class EKind : uint8 { Tree, Rock, Grass, Other };

	/** The example graphs use engine shapes: big cones = trees, small cones = grass, spheres = rocks. */
	EKind Classify(const UInstancedStaticMeshComponent& ISM, const FTransform& InstanceTransform)
	{
		const FString Mesh = ISM.GetStaticMesh() ? ISM.GetStaticMesh()->GetName() : FString();
		if (Mesh == TEXT("Sphere"))
		{
			return EKind::Rock;
		}
		if (Mesh == TEXT("Cone") && ISM.GetInstanceCount() > 0)
		{
			FTransform T;
			ISM.GetInstanceTransform(0, T, /*bWorldSpace*/ true);
			return T.GetScale3D().Z > 3.0 ? EKind::Tree : EKind::Grass;
		}
		return EKind::Other;
	}

	struct FScatterSummary
	{
		int32 Counts[4] = { 0, 0, 0, 0 };
		uint64 Checksum = 0;
		/** Instance-local XY of the scatter that blocks movement (affects navigation: trees, forest rocks). */
		TArray<FVector2D> Blocking;
		/** Instance-local XY of the cosmetic scatter (no navigation: grass, clearing rocks at the POI edge). */
		TArray<FVector2D> Cosmetic;
	};

	/** Order-independent summary of every scattered instance (quantized to 1 cm, instance-local). */
	FScatterSummary Summarize(const AMapForgeInstance& Instance)
	{
		FScatterSummary Summary;
		const FTransform& Origin = Instance.GetActorTransform();
		TArray<uint64> Hashes;
		for (const UInstancedStaticMeshComponent* ISM : GetScatterISMs(Instance))
		{
			const EKind Kind = Classify(*ISM, Origin);
			const uint32 MeshHash = GetTypeHash(ISM->GetStaticMesh() ? ISM->GetStaticMesh()->GetName() : FString());
			for (int32 I = 0; I < ISM->GetInstanceCount(); ++I)
			{
				FTransform T;
				ISM->GetInstanceTransform(I, T, /*bWorldSpace*/ true);
				const FVector Local = Origin.InverseTransformPosition(T.GetLocation());
				const FVector Scale = T.GetScale3D();
				++Summary.Counts[uint8(Kind)];
				if (ISM->CanEverAffectNavigation())
				{
					Summary.Blocking.Add(FVector2D(Local));
				}
				else
				{
					Summary.Cosmetic.Add(FVector2D(Local));
				}
				uint64 H = MeshHash;
				for (const double V : { Local.X, Local.Y, Local.Z, Scale.X * 100.0, Scale.Z * 100.0 })
				{
					H = H * 0x100000001b3ull ^ uint64(int64(FMath::RoundToDouble(V)));
				}
				Hashes.Add(H);
			}
		}
		Hashes.Sort();
		for (const uint64 H : Hashes)
		{
			Summary.Checksum = (Summary.Checksum ^ H) * 0x100000001b3ull;
		}
		return Summary;
	}

	/**
	 * Tears the instance down and purges its streamed-out levels.
	 * In game worlds the engine refuses new level loads while an unloaded level waits for GC (UWorld::AllowLevelLoadRequests); the engine forces that GC in a
	 * real frame loop, but a test runs inside one frame.
	 */
	void TeardownAndPurge(AMapForgeInstance* Instance)
	{
		Instance->Teardown();
		Instance->Destroy();
		Instance->GetWorld()->UpdateLevelStreaming();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	/** Drives a budgeted run like the game loop: one realization step per frame, then what the engine tick does. */
	bool DriveLikeGameLoop(AMapForgeInstance& Instance, UWorld& World, double TimeoutSeconds, int32& OutFrames, double& OutMaxFrameMs)
	{
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		OutFrames = 0;
		OutMaxFrameMs = 0.0;
		while (Instance.IsRealizing() && FPlatformTime::Seconds() < Deadline)
		{
			const double Start = FPlatformTime::Seconds();
			Instance.StepRealization();
			OutMaxFrameMs = FMath::Max(OutMaxFrameMs, (FPlatformTime::Seconds() - Start) * 1000.0);
			ProcessAsyncLoading(/*bUseTimeLimit*/ true, /*bUseFullTimeLimit*/ false, 0.005);
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			World.UpdateLevelStreaming();
			if (UPCGSubsystem* PCG = UPCGSubsystem::GetInstance(&World))
			{
				PCG->Tick(1.f / 60.f);
			}
			++OutFrames;
		}
		return Instance.IsRealized();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgePCGForestExampleTest, "MapForge.PCG.ForestExample", UE::MapForge::PCGTests::TestFlags)
bool FMapForgePCGForestExampleTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::PCGTests;

	UMapForgeMapType* MapType = LoadObject<UMapForgeMapType>(nullptr, ExampleMapType);
	if (!TestNotNull(TEXT("MFMT_Example_Forest loads (run Scripts/create_example_content.py)"), MapType))
	{
		return false;
	}
	TestTrue(TEXT("Example stack has PCG Scatter"), MapType->Realizers.ContainsByPredicate([](const UMapForgeRealizer* R) { return R && R->IsA<UMapForgeRealizer_PCGScatter>(); }));
	const TSharedPtr<FMapForgeGenerateResult> Result = Generate(*MapType, 1);
	if (!TestTrue(TEXT("Seed 1 generates"), Result && Result->IsSuccess()))
	{
		return false;
	}
	const FMapLayout& Layout = Result->Layout;
	const TSharedPtr<const FMapLayout> LayoutPtr(Result, &Result->Layout);

	FTestWorld TestWorld;
	const FTransform OriginA(FRotator::ZeroRotator, FVector(1000.0, -2000.0, 500.0));
	AMapForgeInstance* Instance = TestWorld.SpawnInstance(OriginA);
	FMapForgeRealizeOptions Options;
	Options.BudgetMilliseconds = 0.f;
	TestTrue(TEXT("Realization starts"), Instance->StartRealization(LayoutPtr, *MapType, Options));
	if (!TestTrue(TEXT("Realization finishes"), Instance->FinishRealizationBlocking(180.0)))
	{
		Instance->Teardown();
		Instance->Destroy();
		return false;
	}
	for (const FString& Line : Instance->GetStats().ToLines())
	{
		AddInfo(Line);
	}
	for (const FString& Message : Instance->GetStats().Messages)
	{
		AddWarning(Message);
	}

	// --- Prefabs on their pads, Level Instance, marker anchors ---------------------------------------------------------
	const UMapForgeRealizer_Prefabs* Prefabs = Instance->FindRealizer<UMapForgeRealizer_Prefabs>();
	int32 Camps = 0, Shrines = 0, Ruins = 0;
	for (const FMapPOI& POI : Layout.POIs)
	{
		Camps += POI.Type == MapForgeTags::POI_Camp ? 1 : 0;
		Shrines += POI.Type == MapForgeTags::POI_Shrine ? 1 : 0;
		Ruins += POI.Type == MapForgeTags::POI_Ruins ? 1 : 0;
	}
	TestTrue(TEXT("Prefabs realizer ran"), Prefabs != nullptr);
	TestEqual(TEXT("Blueprint prefabs: one per camp and shrine"), Prefabs ? Prefabs->GetSpawnedActors().Num() : -1, Camps + Shrines);
	TestEqual(TEXT("Level Instances: one per ruins"), Prefabs ? Prefabs->GetLevelInstanceCount() : -1, Ruins);
	TArray<FMapAnchor> Anchors;
	Instance->GatherAnchors(Anchors);
	auto CountMarkers = [&](const FGameplayTag& Tag) { return Prefabs ? Prefabs->GetRealizedAnchors().FilterByPredicate([&](const FMapAnchor& A) { return A.Tag == Tag; }).Num() : 0; };
	TestEqual(TEXT("Chest marker anchors (camps)"), CountMarkers(MapForgeTags::Anchor_Chest), Camps);
	TestEqual(TEXT("Shrine marker anchors"), CountMarkers(MapForgeTags::Anchor_Shrine), Shrines);
	TestEqual(TEXT("EnemyCamp marker anchors (ruins Level Instance)"), CountMarkers(MapForgeTags::Anchor_EnemyCamp), Ruins);
	TestEqual(TEXT("Gathered anchors = layout + markers"), Anchors.Num(), Layout.Anchors.Num() + (Prefabs ? Prefabs->GetRealizedAnchors().Num() : 0));
	AddInfo(FString::Printf(TEXT("POIs: %d camps, %d shrines, %d ruins; %d marker anchors"), Camps, Shrines, Ruins, Prefabs ? Prefabs->GetRealizedAnchors().Num() : 0));

	// --- PCG scatter --------------------------------------------------------------------------------------------------
	const UMapForgeRealizer_PCGScatter* Scatter = Instance->FindRealizer<UMapForgeRealizer_PCGScatter>();
	TestTrue(TEXT("PCG Scatter realizer ran"), Scatter != nullptr);
	if (Scatter)
	{
		TestEqual(TEXT("One PCG component per prepared spec"), Scatter->GetPCGComponents().Num(), Scatter->GetPreparedComponentCount());
		TestEqual(TEXT("Clearing components for camps and shrines"), Scatter->GetPreparedClearingCount(), Camps + Shrines);
		int32 Generated = 0;
		bool bSeedsDiffer = true;
		TSet<int32> Seeds;
		for (const UPCGComponent* C : Scatter->GetPCGComponents())
		{
			Generated += C && C->bGenerated && !C->IsGenerating() ? 1 : 0;
			if (C && (!C->bGenerated || C->IsGenerating()))
			{
				AddInfo(FString::Printf(TEXT("PCG component %s (graph %s) did not finish: generating %d, generated %d, seed %d"), *C->GetName(), *GetNameSafe(C->GetGraph()), C->IsGenerating(), C->bGenerated, C->Seed));
			}
			bSeedsDiffer &= C && C->GenerationTrigger == EPCGComponentGenerationTrigger::GenerateOnDemand;
			Seeds.Add(C ? C->Seed : 0);
		}
		TestEqual(TEXT("Every PCG component generated"), Generated, Scatter->GetPCGComponents().Num());
		TestTrue(TEXT("Components are GenerateOnDemand"), bSeedsDiffer);
		TestTrue(TEXT("Components have their own seeds"), Seeds.Num() > Scatter->GetPCGComponents().Num() * 9 / 10);
		AddInfo(FString::Printf(TEXT("PCG components: %d (%d clearings)"), Scatter->GetPCGComponents().Num(), Scatter->GetPreparedClearingCount()));
	}
	const FScatterSummary A = Summarize(*Instance);
	AddInfo(FString::Printf(TEXT("Scatter instances: %d trees, %d rocks, %d grass, %d other"), A.Counts[0], A.Counts[1], A.Counts[2], A.Counts[3]));
	TestTrue(TEXT("Trees scattered"), A.Counts[uint8(EKind::Tree)] > 100);
	TestTrue(TEXT("Rocks scattered"), A.Counts[uint8(EKind::Rock)] > 0);
	TestTrue(TEXT("Grass scattered"), A.Counts[uint8(EKind::Grass)] > 1000);

	// Trees and rocks respect roads, trails, the river and POIs.
	TArray<NodeUtil::FPathShape> Shapes;
	for (const FMapPath& Path : Layout.Paths)
	{
		Shapes.Add(NodeUtil::MakePathShape(Path));
	}
	int32 OnPath = 0, InPOI = 0;
	for (const FVector2D& P : A.Blocking)
	{
		const double PathDistance = NodeUtil::DistanceToPathEdges(Shapes, P);
		const FMapPOI* POI = Layout.POIs.FindByPredicate([&P](const FMapPOI& Candidate) { return NodeUtil::DistanceToFootprint(Candidate, P) <= 0.0; });
		OnPath += PathDistance <= 0.0 ? 1 : 0;
		InPOI += POI ? 1 : 0;
		if (PathDistance <= 0.0 || POI)
		{
			AddInfo(FString::Printf(TEXT("Blocking scatter at (%.0f, %.0f): path edge distance %.0f, POI %s (footprint distance %.0f)"),
				P.X, P.Y, PathDistance, POI ? *POI->Id.ToString() : TEXT("-"), POI ? NodeUtil::DistanceToFootprint(*POI, P) : 0.0));
		}
	}
	AddInfo(FString::Printf(TEXT("Blocking scatter: %d, cosmetic: %d"), A.Blocking.Num(), A.Cosmetic.Num()));
	TestEqual(TEXT("No blocking scatter (trees, forest rocks) on a road, trail or river"), OnPath, 0);
	TestEqual(TEXT("No blocking scatter inside a POI footprint"), InPOI, 0);

	// Grass jittered across a chunk border must see the exclusion there too. The clearing graphs scatter inside POIs on purpose.
	int32 CosmeticOnPath = 0;
	for (const FVector2D& P : A.Cosmetic)
	{
		if (NodeUtil::DistanceToPathEdges(Shapes, P) <= 0.0
			&& !Layout.POIs.ContainsByPredicate([&P](const FMapPOI& POI) { return NodeUtil::DistanceToFootprint(POI, P) <= 0.0; }))
		{
			++CosmeticOnPath;
			AddInfo(FString::Printf(TEXT("Cosmetic scatter on a path at (%.0f, %.0f)"), P.X, P.Y));
		}
	}
	TestEqual(TEXT("No cosmetic scatter on a road, trail or river outside POIs"), CosmeticOnPath, 0);

	// Scattered anchors (enemy camps) keep their radius clear.
	int32 InAnchor = 0, ClearedAnchors = 0;
	for (const FMapAnchor& Anchor : Layout.Anchors)
	{
		if (Anchor.Tag != MapForgeTags::Anchor_EnemyCamp || Anchor.Radius <= 0.f)
		{
			continue;
		}
		++ClearedAnchors;
		const FVector2D Center = NodeUtil::Pos2D(Anchor.Transform);
		for (const FVector2D& P : A.Blocking)
		{
			if (FVector2D::Distance(P, Center) < Anchor.Radius)
			{
				++InAnchor;
				AddInfo(FString::Printf(TEXT("Blocking scatter at (%.0f, %.0f) is %.0f cm from anchor %s (radius %.0f)"),
					P.X, P.Y, FVector2D::Distance(P, Center), *Anchor.Id.ToString(), Anchor.Radius));
			}
		}
	}
	TestTrue(TEXT("The forest has enemy camp anchors"), ClearedAnchors > 0);
	TestEqual(TEXT("No blocking scatter inside an enemy camp anchor's radius"), InAnchor, 0);

	// Navigation: cosmetic grass never affects the navmesh, trees do.
	int32 GrassNav = 0, TreeNav = 0, Trees = 0;
	for (const UInstancedStaticMeshComponent* ISM : GetScatterISMs(*Instance))
	{
		const EKind Kind = Classify(*ISM, OriginA);
		GrassNav += Kind == EKind::Grass && ISM->CanEverAffectNavigation() ? 1 : 0;
		TreeNav += Kind == EKind::Tree && ISM->CanEverAffectNavigation() ? 1 : 0;
		Trees += Kind == EKind::Tree ? 1 : 0;
	}
	TestEqual(TEXT("Grass ISMs never affect navigation"), GrassNav, 0);
	TestEqual(TEXT("Tree ISMs affect navigation"), TreeNav, Trees);

	// --- Same seed, other slot: same scatter. Other seed: different scatter. -------------------------------------------
	AMapForgeInstance* InstanceB = TestWorld.SpawnInstance(FTransform(FRotator::ZeroRotator, FVector(250000.0, 0.0, -1000.0)));
	TestTrue(TEXT("Second realization finishes"), InstanceB->StartRealization(LayoutPtr, *MapType, Options) && InstanceB->FinishRealizationBlocking(180.0));
	const FScatterSummary B = Summarize(*InstanceB);
	TestEqual(TEXT("Same seed: same tree count"), B.Counts[0], A.Counts[0]);
	TestEqual(TEXT("Same seed: same grass count"), B.Counts[2], A.Counts[2]);
	TestTrue(TEXT("Same seed: identical scatter (checksum)"), B.Checksum == A.Checksum);
	InstanceB->Teardown();
	InstanceB->Destroy();

	const TSharedPtr<FMapForgeGenerateResult> Result2 = Generate(*MapType, 2);
	if (TestTrue(TEXT("Seed 2 generates"), Result2 && Result2->IsSuccess()))
	{
		AMapForgeInstance* InstanceC = TestWorld.SpawnInstance(FTransform(FVector(-250000.0, 0.0, 0.0)));
		TestTrue(TEXT("Seed 2 realization finishes"), InstanceC->StartRealization(TSharedPtr<const FMapLayout>(Result2, &Result2->Layout), *MapType, Options) && InstanceC->FinishRealizationBlocking(180.0));
		TestTrue(TEXT("Other seed: different scatter"), Summarize(*InstanceC).Checksum != A.Checksum);
		InstanceC->Teardown();
		InstanceC->Destroy();
	}

	// --- Teardown removes the PCG output too ------------------------------------------------------------------------------
	Instance->Teardown();
	TArray<UActorComponent*> Remaining;
	Instance->GetComponents(Remaining);
	TestEqual(TEXT("After teardown only the root remains"), Remaining.Num(), 1);
	Instance->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgePCGBudgetTest, "MapForge.PCG.Budget", UE::MapForge::PCGTests::TestFlags)
bool FMapForgePCGBudgetTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::PCGTests;

	// Strong: the test collects garbage between runs.
	const TStrongObjectPtr<UMapForgeMapType> MapTypeRef(LoadObject<UMapForgeMapType>(nullptr, ExampleMapType));
	UMapForgeMapType* MapType = MapTypeRef.Get();
	if (!TestNotNull(TEXT("MFMT_Example_Forest loads (run Scripts/create_example_content.py)"), MapType))
	{
		return false;
	}
	auto Report = [this](const FString& Line)
	{
		AddInfo(Line);
		UE_LOG(LogTemp, Display, TEXT("MapForge budget: %s"), *Line);
	};

	FTestWorld TestWorld;
	// Warm-up: loads the theme assets once so the seeds below measure generation, not first-time disk loads.
	{
		const TSharedPtr<FMapForgeGenerateResult> Warm = Generate(*MapType, 100);
		AMapForgeInstance* Instance = TestWorld.SpawnInstance(FTransform::Identity);
		FMapForgeRealizeOptions Options;
		Options.BudgetMilliseconds = 0.f;
		if (Warm && Warm->IsSuccess() && Instance->StartRealization(TSharedPtr<const FMapLayout>(Warm, &Warm->Layout), *MapType, Options))
		{
			Instance->FinishRealizationBlocking(180.0);
			for (const FString& Line : Instance->GetStats().ToLines())
			{
				Report(TEXT("  warm-up ") + Line);
			}
			if (const UMapForgeRealizer_Prefabs* Prefabs = Instance->FindRealizer<UMapForgeRealizer_Prefabs>())
			{
				Report(FString::Printf(TEXT("  warm-up level instances %d, POIs %d"), Prefabs->GetLevelInstanceCount(), Warm->Layout.POIs.Num()));
			}
		}
		TeardownAndPurge(Instance);
	}

	for (const int32 Seed : { 1, 2, 3 })
	{
		// Layout (worker thread in the game; timed here on the test thread).
		const double Start = FPlatformTime::Seconds();
		const TSharedPtr<FMapForgeGenerateResult> Result = Generate(*MapType, Seed);
		const double LayoutWallMs = (FPlatformTime::Seconds() - Start) * 1000.0;
		if (!TestTrue(FString::Printf(TEXT("Seed %d generates"), Seed), Result && Result->IsSuccess()))
		{
			continue;
		}

		// Realization budgeted at 12 ms/frame (loading screen), driven like the game loop.
		AMapForgeInstance* Instance = TestWorld.SpawnInstance(FTransform::Identity);
		FMapForgeRealizeOptions Options;
		Options.BudgetMilliseconds = 12.f;
		TestTrue(TEXT("Realization starts"), Instance->StartRealization(TSharedPtr<const FMapLayout>(Result, &Result->Layout), *MapType, Options));
		int32 Frames = 0;
		double MaxFrameMs = 0.0;
		const bool bDone = DriveLikeGameLoop(*Instance, *TestWorld.World, 180.0, Frames, MaxFrameMs);
		TestTrue(FString::Printf(TEXT("Seed %d budgeted realization finishes"), Seed), bDone);
		const double TotalMs = (FPlatformTime::Seconds() - Start) * 1000.0;

		Report(FString::Printf(TEXT("=== 1 km forest, seed %d: Generate -> fully realized %.0f ms (layout %.0f ms in %d attempt(s), realization %.0f ms over %d frames, longest MapForge step %.1f ms) | budget 3000 ms: %s"),
			Seed, TotalMs, LayoutWallMs, Result->Attempts, Instance->GetStats().TotalMilliseconds, Frames, MaxFrameMs, TotalMs <= 3000.0 ? TEXT("OK") : TEXT("OVER")));
		TArray<FMapForgeNodeTiming> Nodes = Result->NodeTimings;
		Nodes.Sort([](const FMapForgeNodeTiming& L, const FMapForgeNodeTiming& R) { return L.Milliseconds > R.Milliseconds; });
		for (int32 I = 0; I < Nodes.Num(); ++I)
		{
			Report(FString::Printf(TEXT("  node %-28s %8.1f ms"), *Nodes[I].NodeTitle, Nodes[I].Milliseconds));
		}
		for (const FString& Line : Instance->GetStats().ToLines())
		{
			Report(TEXT("  realizer ") + Line);
		}
		if (const UMapForgeRealizer_PCGScatter* Scatter = Instance->FindRealizer<UMapForgeRealizer_PCGScatter>())
		{
			const FScatterSummary Summary = Summarize(*Instance);
			Report(FString::Printf(TEXT("  scatter: %d PCG components, %d trees, %d rocks, %d grass"), Scatter->GetPCGComponents().Num(), Summary.Counts[0], Summary.Counts[1], Summary.Counts[2]));
		}
		TestEqual(TEXT("No realization warnings"), Instance->GetStats().Messages.Num(), 0);
		TeardownAndPurge(Instance);
	}
	return true;
}

namespace UE::MapForge::PCGTests
{
	/** A game world with a navigation system, as a loaded game map has (UWorld::CreateWorld makes none for games). */
	struct FNavTestWorld : FTestWorld
	{
		FNavTestWorld()
		{
			FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode);
		}

		UNavigationSystemV1* NavSys() const { return FNavigationSystem::GetCurrent<UNavigationSystemV1>(World); }
	};

	/** DriveLikeGameLoop plus the navigation system's tick (the world tick does that in the game). */
	bool DriveWithNavigation(AMapForgeInstance& Instance, UWorld& World, double TimeoutSeconds, int32& OutFrames, double& OutMaxFrameMs)
	{
		UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		OutFrames = 0;
		OutMaxFrameMs = 0.0;
		while (Instance.IsRealizing() && FPlatformTime::Seconds() < Deadline)
		{
			const double Start = FPlatformTime::Seconds();
			Instance.StepRealization();
			OutMaxFrameMs = FMath::Max(OutMaxFrameMs, (FPlatformTime::Seconds() - Start) * 1000.0);
			ProcessAsyncLoading(/*bUseTimeLimit*/ true, /*bUseFullTimeLimit*/ false, 0.005);
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			World.UpdateLevelStreaming();
			if (UPCGSubsystem* PCG = UPCGSubsystem::GetInstance(&World))
			{
				PCG->Tick(1.f / 60.f);
			}
			if (NavSys)
			{
				NavSys->Tick(1.f / 60.f);
			}
			// A frame of a 60 Hz loading screen: worker threads (tile builds) progress meanwhile.
			FPlatformProcess::Sleep(0.004f);
			++OutFrames;
		}
		return Instance.IsRealized();
	}

	/** The example forest Map Type with the NavMesh realizer before Anchors (the example stack has none). */
	UMapForgeMapType* MakeForestWithNavMesh()
	{
		UMapForgeMapType* Source = LoadObject<UMapForgeMapType>(nullptr, ExampleMapType);
		if (!Source)
		{
			return nullptr;
		}
		UMapForgeMapType* MapType = DuplicateObject<UMapForgeMapType>(Source, GetTransientPackage());
		MapType->Realizers.RemoveAll([](const UMapForgeRealizer* R) { return !R || R->IsA<UMapForgeRealizer_NavMesh>(); });
		const int32 AnchorsIndex = MapType->Realizers.IndexOfByPredicate([](const UMapForgeRealizer* R) { return R->IsA<UMapForgeRealizer_Anchors>(); });
		MapType->Realizers.Insert(NewObject<UMapForgeRealizer_NavMesh>(MapType), AnchorsIndex == INDEX_NONE ? MapType->Realizers.Num() : AnchorsIndex);
		return MapType;
	}

	/** Navigation at the ground of an instance-local XY (within +-ZTolerance of the terrain). */
	bool HasNavigationAtGround(UNavigationSystemV1& NavSys, const AMapForgeInstance& Instance, const FMapLayout& Layout, const FVector2D& Local, double Extent, double ZTolerance)
	{
		const double Ground = Layout.HeightField.SampleHeight(Local);
		const FVector World = Instance.GetActorTransform().TransformPosition(FVector(Local.X, Local.Y, Ground));
		FNavLocation Out;
		return NavSys.ProjectPointToNavigation(World, Out, FVector(Extent, Extent, ZTolerance));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgePCGNavMeshTest, "MapForge.PCG.NavMesh", UE::MapForge::PCGTests::TestFlags)
bool FMapForgePCGNavMeshTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::PCGTests;

	const TStrongObjectPtr<UMapForgeMapType> MapTypeRef(MakeForestWithNavMesh());
	UMapForgeMapType* MapType = MapTypeRef.Get();
	if (!TestNotNull(TEXT("MFMT_Example_Forest loads (run Scripts/create_example_content.py)"), MapType))
	{
		return false;
	}
	auto Report = [this](const FString& Line)
	{
		AddInfo(Line);
		UE_LOG(LogTemp, Display, TEXT("MapForge navmesh: %s"), *Line);
	};

	FNavTestWorld TestWorld;
	UNavigationSystemV1* NavSys = TestWorld.NavSys();
	if (!TestNotNull(TEXT("Navigation system"), NavSys))
	{
		return false;
	}
	const ARecastNavMesh* NavCDO = GetDefault<ARecastNavMesh>();
	Report(FString::Printf(TEXT("settings: runtime generation %d, tile %.0f cm, cell %.1f x %.1f cm, agent radius %.0f, fixed tile pool %d (%d), fully async gathering %d"),
		int32(NavCDO->GetRuntimeGenerationMode()), NavCDO->TileSizeUU, NavCDO->GetCellSize(ENavigationDataResolution::Default), NavCDO->GetCellHeight(ENavigationDataResolution::Default),
		NavCDO->AgentRadius, NavCDO->bFixedTilePoolSize ? 1 : 0, NavCDO->TilePoolSize, NavCDO->bDoFullyAsyncNavDataGathering ? 1 : 0));

	// Warm-up: theme assets load once (the slots below measure generation + realization + navigation).
	{
		const TSharedPtr<FMapForgeGenerateResult> Warm = Generate(*MapType, 100);
		AMapForgeInstance* Instance = TestWorld.SpawnInstance(FTransform(FVector(-4000000.0, 0.0, 0.0)));
		FMapForgeRealizeOptions Options;
		Options.BudgetMilliseconds = 0.f;
		if (Warm && Warm->IsSuccess() && Instance->StartRealization(TSharedPtr<const FMapLayout>(Warm, &Warm->Layout), *MapType, Options))
		{
			Instance->FinishRealizationBlocking(180.0);
		}
		TeardownAndPurge(Instance);
	}

	// Two slots, 20 km apart, both live (party split). B is built while A is in use: A's navigation must stay intact.
	struct FSlot
	{
		TSharedPtr<FMapForgeGenerateResult> Result;
		AMapForgeInstance* Instance = nullptr;
	};
	FSlot Slots[2];
	for (int32 S = 0; S < 2; ++S)
	{
		FSlot& Slot = Slots[S];
		const int32 Seed = S + 1;
		const double Start = FPlatformTime::Seconds();
		Slot.Result = Generate(*MapType, Seed);
		const double LayoutMs = (FPlatformTime::Seconds() - Start) * 1000.0;
		if (!TestTrue(FString::Printf(TEXT("Seed %d generates"), Seed), Slot.Result && Slot.Result->IsSuccess()))
		{
			return false;
		}
		const FMapLayout& Layout = Slot.Result->Layout;
		Slot.Instance = TestWorld.SpawnInstance(FTransform(FVector(2000000.0 * S, 0.0, 0.0)));
		FMapForgeRealizeOptions Options;
		Options.BudgetMilliseconds = 12.f;
		TestTrue(TEXT("Realization starts"), Slot.Instance->StartRealization(TSharedPtr<const FMapLayout>(Slot.Result, &Slot.Result->Layout), *MapType, Options));

		// While B builds, A keeps answering queries every frame (a resizable navmesh would be rebuilt from scratch here).
		int32 Frames = 0;
		double MaxFrameMs = 0.0;
		double MaxNavTickMs = 0.0;
		int32 LostFrames = 0;
		const FVector2D CenterA = S == 1 ? Slots[0].Result->Layout.Header.Bounds.GetCenter() : FVector2D::ZeroVector;
		const double Deadline = FPlatformTime::Seconds() + 120.0;
		while (Slot.Instance->IsRealizing() && FPlatformTime::Seconds() < Deadline)
		{
			double FrameMs = 0.0;
			// One frame at a time so A can be checked in between.
			const double Before = FPlatformTime::Seconds();
			Slot.Instance->StepRealization();
			FrameMs = (FPlatformTime::Seconds() - Before) * 1000.0;
			MaxFrameMs = FMath::Max(MaxFrameMs, FrameMs);
			ProcessAsyncLoading(true, false, 0.005);
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			TestWorld.World->UpdateLevelStreaming();
			if (UPCGSubsystem* PCG = UPCGSubsystem::GetInstance(TestWorld.World))
			{
				PCG->Tick(1.f / 60.f);
			}
			const double NavTickStart = FPlatformTime::Seconds();
			NavSys->Tick(1.f / 60.f);
			MaxNavTickMs = FMath::Max(MaxNavTickMs, (FPlatformTime::Seconds() - NavTickStart) * 1000.0);
			FPlatformProcess::Sleep(0.004f);
			++Frames;
			if (S == 1)
			{
				// Any walkable spot of A: its player start.
				bool bFound = false;
				for (const FMapAnchor& A : Slots[0].Result->Layout.Anchors)
				{
					if (A.Tag == MapForgeTags::Anchor_PlayerStart)
					{
						bFound = HasNavigationAtGround(*NavSys, *Slots[0].Instance, Slots[0].Result->Layout, FVector2D(A.Transform.GetLocation()), 100.0, 200.0);
						break;
					}
				}
				LostFrames += bFound ? 0 : 1;
			}
		}
		const double TotalMs = (FPlatformTime::Seconds() - Start) * 1000.0;
		if (!TestTrue(FString::Printf(TEXT("Slot %d realizes"), S), Slot.Instance->IsRealized()))
		{
			return false;
		}
		const UMapForgeRealizer_NavMesh* Nav = Slot.Instance->FindRealizer<UMapForgeRealizer_NavMesh>();
		TestTrue(FString::Printf(TEXT("Slot %d navmesh is ready"), S), Nav && Nav->IsNavMeshReady());
		if (S == 1)
		{
			TestEqual(TEXT("Slot A keeps its navigation while slot B builds"), LostFrames, 0);
		}
		Report(FString::Printf(TEXT("=== slot %d (1 km forest, seed %d): Generate -> realized incl. navmesh %.0f ms (layout %.0f ms, realization %.0f ms over %d frames, longest step %.1f ms, longest navigation tick %.1f ms) | navmesh: build %.0f ms after %.0f ms waiting for collision, bounds %.0f x %.0f m | budget 3000 ms: %s"),
			S, Seed, TotalMs, LayoutMs, Slot.Instance->GetStats().TotalMilliseconds, Frames, MaxFrameMs, MaxNavTickMs,
			Nav ? Nav->GetBuildMilliseconds() : -1.0, Nav ? Nav->GetContentWaitMilliseconds() : -1.0,
			Nav ? Nav->GetNavBounds().GetSize().X / 100.0 : 0.0, Nav ? Nav->GetNavBounds().GetSize().Y / 100.0 : 0.0, TotalMs <= 3000.0 ? TEXT("OK") : TEXT("OVER")));
		for (const FString& Line : Slot.Instance->GetStats().ToLines())
		{
			Report(TEXT("  realizer ") + Line);
		}
	}
	if (const ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance()))
	{
		Report(FString::Printf(TEXT("navmesh %s: %d tile slots, %d tiles with data, runtime generation %d"), *NavMesh->GetName(), NavMesh->GetNavMeshTilesCount(), NavMesh->GetNumActiveTiles(), int32(NavMesh->GetRuntimeGenerationMode())));
	}

	// --- What affects navigation (slot A) ---------------------------------------------------------------------------
	{
		const AMapForgeInstance& Instance = *Slots[0].Instance;
		const FMapLayout& Layout = Slots[0].Result->Layout;
		int32 Blocking = 0, BlockingFree = 0, Cosmetic = 0, CosmeticWalkable = 0, Trees = 0;
		for (const UInstancedStaticMeshComponent* ISM : GetScatterISMs(Instance))
		{
			const EKind Kind = Classify(*ISM, Instance.GetActorTransform());
			// Every 7th instance: enough samples, quick.
			for (int32 I = 0; I < ISM->GetInstanceCount(); I += 7)
			{
				FTransform T;
				ISM->GetInstanceTransform(I, T, /*bWorldSpace*/ true);
				const FVector2D Local(Instance.GetActorTransform().InverseTransformPosition(T.GetLocation()));
				if (ISM->CanEverAffectNavigation() && Kind == EKind::Tree)
				{
					++Trees;
					// No navigation right at a trunk (within 30 cm of the ground: tops of big objects can be walkable islands).
					BlockingFree += HasNavigationAtGround(*NavSys, Instance, Layout, Local, 5.0, 30.0) ? 0 : 1;
					++Blocking;
				}
				else if (!ISM->CanEverAffectNavigation())
				{
					++Cosmetic;
					CosmeticWalkable += HasNavigationAtGround(*NavSys, Instance, Layout, Local, 40.0, 60.0) ? 1 : 0;
				}
			}
		}
		Report(FString::Printf(TEXT("trees without navigation at the trunk: %d / %d; grass with navigation underneath: %d / %d"), BlockingFree, Blocking, CosmeticWalkable, Cosmetic));
		TestTrue(TEXT("Trees cut holes into the navmesh (>= 90% of sampled trunks)"), Blocking > 0 && BlockingFree >= Blocking * 9 / 10);
		TestTrue(TEXT("Grass does not (>= 70% of sampled grass stands on navigation)"), Cosmetic > 0 && CosmeticWalkable >= Cosmetic * 7 / 10);

		// The map can be crossed: player start -> every portal arrival point.
		FVector Start = FVector::ZeroVector;
		TArray<FVector> Goals;
		for (const FMapAnchor& A : Layout.Anchors)
		{
			const FVector2D L(A.Transform.GetLocation());
			const FVector W = Instance.GetActorTransform().TransformPosition(FVector(L.X, L.Y, Layout.HeightField.SampleHeight(L)));
			if (A.Tag == MapForgeTags::Anchor_PlayerStart)
			{
				Start = W;
			}
			else if (A.Tag == MapForgeTags::Anchor_PortalArrival)
			{
				Goals.Add(W);
			}
		}
		const ANavigationData* NavData = NavSys->GetDefaultNavDataInstance();
		int32 Reached = 0;
		for (const FVector& Goal : Goals)
		{
			FPathFindingQuery Query(nullptr, *NavData, Start, Goal);
			const FPathFindingResult Path = NavSys->FindPathSync(Query);
			const bool bReached = Path.IsSuccessful() && Path.Path.IsValid() && !Path.IsPartial();
			Reached += bReached ? 1 : 0;
			if (!bReached)
			{
				FNavLocation Projected;
				const bool bGoalOnNav = NavSys->ProjectPointToNavigation(Goal, Projected, FVector(50.0, 50.0, 200.0));
				const FVector End = Path.Path.IsValid() && Path.Path->GetPathPoints().Num() > 0 ? Path.Path->GetPathPoints().Last().Location : Start;
				Report(FString::Printf(TEXT("  unreachable arrival at local %s: on navigation %d, path %s, ends %.0f m away from it at local %s"),
					*Instance.GetActorTransform().InverseTransformPosition(Goal).ToCompactString(), bGoalOnNav ? 1 : 0,
					Path.IsSuccessful() ? (Path.IsPartial() ? TEXT("partial") : TEXT("ok")) : TEXT("failed"),
					FVector::Dist2D(End, Goal) / 100.0, *Instance.GetActorTransform().InverseTransformPosition(End).ToCompactString()));
			}
		}
		Report(FString::Printf(TEXT("paths player start -> portal arrivals: %d / %d"), Reached, Goals.Num()));
		TestTrue(TEXT("Every portal arrival is reachable from the player start"), Goals.Num() > 0 && Reached == Goals.Num());
	}

	// --- Unload A: its tiles are dropped, B is untouched --------------------------------------------------------------
	const FVector2D StartA = [&]()
	{
		for (const FMapAnchor& A : Slots[0].Result->Layout.Anchors)
		{
			if (A.Tag == MapForgeTags::Anchor_PlayerStart)
			{
				return FVector2D(A.Transform.GetLocation());
			}
		}
		return FVector2D::ZeroVector;
	}();
	const FMapLayout LayoutA = Slots[0].Result->Layout;
	AMapForgeInstance* InstanceA = Slots[0].Instance;
	const FTransform OriginA = InstanceA->GetActorTransform();
	TeardownAndPurge(InstanceA);
	const double DropStart = FPlatformTime::Seconds();
	while ((NavSys->HasDirtyAreasQueued() || NavSys->IsNavigationBuildInProgress()) && FPlatformTime::Seconds() - DropStart < 30.0)
	{
		NavSys->Tick(1.f / 60.f);
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FPlatformProcess::Sleep(0.004f);
	}
	FNavLocation Out;
	const FVector GroundA = OriginA.TransformPosition(FVector(StartA.X, StartA.Y, LayoutA.HeightField.SampleHeight(StartA)));
	TestFalse(TEXT("Unloaded slot A has no navigation left"), NavSys->ProjectPointToNavigation(GroundA, Out, FVector(200.0, 200.0, 500.0)));
	bool bStartB = false;
	for (const FMapAnchor& A : Slots[1].Result->Layout.Anchors)
	{
		if (A.Tag == MapForgeTags::Anchor_PlayerStart)
		{
			bStartB = HasNavigationAtGround(*NavSys, *Slots[1].Instance, Slots[1].Result->Layout, FVector2D(A.Transform.GetLocation()), 100.0, 200.0);
		}
	}
	TestTrue(TEXT("Slot B still has navigation"), bStartB);
	Report(FString::Printf(TEXT("tiles dropped in %.0f ms after unloading slot A"), (FPlatformTime::Seconds() - DropStart) * 1000.0));
	TeardownAndPurge(Slots[1].Instance);
	return true;
}

#endif
