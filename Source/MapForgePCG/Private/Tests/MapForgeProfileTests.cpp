#include "Async/TaskGraphInterfaces.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Realization/MapForgeRealizer.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "MapForgeMapType.h"
#include "MapForgeSettings.h"
#include "Realization/MapForgeRealizer_NavMesh.h"
#include "Misc/AutomationTest.h"
#include "NavigationSystem.h"
#include "ProfilingDebugging/MiscTrace.h"
#include "Realization/MapForgeInstance.h"
#include "Subsystems/PCGSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::ProfileTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	struct FExample
	{
		const TCHAR* Name;
		const TCHAR* Path;
	};
	const FExample Examples[] = {
		{ TEXT("Forest"), TEXT("/MapForge/Examples/Forest/MFMT_Example_Forest.MFMT_Example_Forest") },
		{ TEXT("Cave"), TEXT("/MapForge/Examples/Cave/MFMT_Example_Cave.MFMT_Example_Cave") },
		{ TEXT("Crypt"), TEXT("/MapForge/Examples/Crypt/MFMT_Example_Crypt.MFMT_Example_Crypt") },
	};

	/** A game world with a navigation system (the cave and crypt stacks build a NavMesh). */
	struct FTestWorld
	{
		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MapForgeProfileTest"));
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
			FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode);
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
		Request.Graph = MapType.Graph ? MapType.Graph->Compile(Diagnostics) : nullptr;
		if (!Request.Graph)
		{
			return nullptr;
		}
		Request.Seed = Seed;
		Request.MapTypeId = MapType.GetMapTypeId();
		Request.ParameterOverrides = MapType.ParameterOverrides;
		Request.MaxAttempts = MapType.MaxAttempts;
		return MakeShared<FMapForgeGenerateResult>(FMapForgeExecutor::Generate(Request));
	}

	/** A fingerprint of everything the PCG graphs scattered: mesh and instance transforms (cm), order-independent. */
	FString ScatterFingerprint(const AMapForgeInstance& Instance, int32& OutInstances)
	{
		TSet<const UActorComponent*> Own;
		for (const UMapForgeRealizer* Realizer : Instance.GetRealizers())
		{
			for (const UActorComponent* C : Realizer->GetCreatedComponents())
			{
				Own.Add(C);
			}
		}
		TArray<UInstancedStaticMeshComponent*> ISMs;
		Instance.GetComponents<UInstancedStaticMeshComponent>(ISMs);
		TArray<FString> Lines;
		for (const UInstancedStaticMeshComponent* ISM : ISMs)
		{
			if (Own.Contains(ISM))
			{
				continue;
			}
			const FString Mesh = ISM->GetStaticMesh() ? ISM->GetStaticMesh()->GetName() : FString();
			for (int32 I = 0; I < ISM->GetInstanceCount(); ++I)
			{
				FTransform T;
				ISM->GetInstanceTransform(I, T, /*bWorldSpace*/ true);
				const FVector L = T.GetLocation();
				const FVector S = T.GetScale3D() * 100.0;
				Lines.Add(FString::Printf(TEXT("%s %d %d %d %d %d %d"), *Mesh, FMath::RoundToInt(L.X), FMath::RoundToInt(L.Y), FMath::RoundToInt(L.Z),
					FMath::RoundToInt(S.X), FMath::RoundToInt(S.Y), FMath::RoundToInt(S.Z)));
			}
		}
		Lines.Sort();
		OutInstances = Lines.Num();
		return FString::Printf(TEXT("%08x"), FCrc::StrCrc32(*FString::Join(Lines, TEXT("\n"))));
	}

	void TeardownAndPurge(AMapForgeInstance* Instance)
	{
		Instance->Teardown();
		Instance->Destroy();
		Instance->GetWorld()->UpdateLevelStreaming();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}

	/**
	 * Drives a budgeted realization like a 60 Hz loading screen: one realization step per frame, then what the engine tick does (async loading, game-thread
	 * tasks, level streaming, PCG and navigation ticks), and the frame is padded to 16.7 ms (rendering and the rest of the game frame happen in that time).
	 */
	bool DriveLikeLoadingScreen(AMapForgeInstance& Instance, UWorld& World, double TimeoutSeconds, int32& OutFrames, double& OutMaxStepMs)
	{
		UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(&World);
		const double Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
		OutFrames = 0;
		OutMaxStepMs = 0.0;
		while (Instance.IsRealizing() && FPlatformTime::Seconds() < Deadline)
		{
			const double FrameStart = FPlatformTime::Seconds();
			Instance.StepRealization();
			OutMaxStepMs = FMath::Max(OutMaxStepMs, (FPlatformTime::Seconds() - FrameStart) * 1000.0);
			ProcessAsyncLoading(/*bUseTimeLimit*/ true, /*bUseFullTimeLimit*/ false, 0.002);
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
			const double Remaining = 1.0 / 60.0 - (FPlatformTime::Seconds() - FrameStart);
			if (Remaining > 0.0)
			{
				FPlatformProcess::Sleep(float(Remaining));
			}
			++OutFrames;
		}
		return Instance.IsRealized();
	}

	/** Pre-warm rounds as the subsystem runs them, but loading synchronously. Returns the final set. */
	TArray<FSoftObjectPath> PrewarmSynchronously(const UMapForgeMapType& MapType, int32& OutRounds)
	{
		TArray<FSoftObjectPath> Paths;
		OutRounds = 0;
		for (; OutRounds < 3; ++OutRounds)
		{
			const int32 Before = Paths.Num();
			MapType.GatherPrewarmAssets(Paths);
			bool bAnyLoaded = false;
			for (const FSoftObjectPath& Path : Paths)
			{
				if (!Path.ResolveObject())
				{
					Path.TryLoad();
					bAnyLoaded = true;
				}
			}
			if (!bAnyLoaded && Paths.Num() == Before)
			{
				break;
			}
		}
		return Paths;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgePrewarmCoverageTest, "MapForge.Prewarm.Coverage", UE::MapForge::ProfileTests::TestFlags)
bool FMapForgePrewarmCoverageTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::ProfileTests;
	FTestWorld TestWorld;
	for (const FExample& Example : Examples)
	{
		const TStrongObjectPtr<UMapForgeMapType> MapType(LoadObject<UMapForgeMapType>(nullptr, Example.Path));
		if (!TestNotNull(FString::Printf(TEXT("%s loads (run Scripts/create_example_content.py)"), Example.Name), MapType.Get()))
		{
			continue;
		}
		int32 Rounds = 0;
		const TArray<FSoftObjectPath> Prewarmed = PrewarmSynchronously(*MapType, Rounds);
		const TSet<FSoftObjectPath> PrewarmSet(Prewarmed);

		for (const int32 Seed : { 1, 2 })
		{
			const TSharedPtr<FMapForgeGenerateResult> Result = Generate(*MapType, Seed);
			if (!TestTrue(FString::Printf(TEXT("%s seed %d generates"), Example.Name, Seed), Result && Result->IsSuccess()))
			{
				continue;
			}
			AMapForgeInstance* Instance = TestWorld.SpawnInstance(FTransform(FVector(Seed * 2000000.0, 0.0, 0.0)));
			FMapForgeRealizeOptions Options;
			Options.BudgetMilliseconds = 0.f;
			TestTrue(TEXT("Realization starts"), Instance->StartRealization(TSharedPtr<const FMapLayout>(Result, &Result->Layout), *MapType, Options));
			Instance->FinishRealizationBlocking(120.0);
			TestTrue(FString::Printf(TEXT("%s seed %d realizes"), Example.Name, Seed), Instance->IsRealized());
			const FMapForgeRealizationStats& Stats = Instance->GetStats();
			TArray<FString> NotCovered;
			for (const FSoftObjectPath& Path : Stats.RequestedAssets)
			{
				if (!PrewarmSet.Contains(Path))
				{
					NotCovered.Add(Path.ToString());
				}
			}
			TestEqual(FString::Printf(TEXT("%s seed %d: every requested asset is pre-warmed"), Example.Name, Seed), FString::Join(NotCovered, TEXT(", ")), FString());
			TestEqual(FString::Printf(TEXT("%s seed %d: nothing cold after pre-warming"), Example.Name, Seed), Stats.ColdAssetCount, 0);
			AddInfo(FString::Printf(TEXT("%s seed %d: pre-warm %d assets in %d round(s); realization requested %d"), Example.Name, Seed, Prewarmed.Num(), Rounds,
				Stats.RequestedAssets.Num()));
			TeardownAndPurge(Instance);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeProfileExamplesTest, "MapForge.Profile.Examples", UE::MapForge::ProfileTests::TestFlags)
bool FMapForgeProfileExamplesTest::RunTest(const FString& Parameters)
{
	/**
	 * Generate -> fully realized for every example Map Type, as the game does it: layout (a worker thread in the game, here the test thread), then realization
	 * budgeted at 12 ms per 60 Hz frame.
	 * "Listen/standalone" runs the whole stack, "client" the stack without the navmesh (unless bBuildNavMeshOnClients), "dedicated" skips cosmetic realizers.
	 * The first run of each Map Type in a fresh process loads its assets from disk (in the game portal pre-warming hides that); later seeds are warm.
	 * Run alone, with -trace=cpu, for an Insights capture.
	 */
	using namespace UE::MapForge::ProfileTests;
	constexpr double BudgetMs = 3000.0;
	auto Report = [this](const FString& Line)
	{
		AddInfo(Line);
		UE_LOG(LogTemp, Display, TEXT("MapForge profile: %s"), *Line);
	};

	FTestWorld TestWorld;
	TArray<FString> Table;
	Table.Add(TEXT("| Map | Stack | Seed | Assets | Layout ms (attempts) | Realization ms (frames) | Generate -> realized ms | < 3 s |"));
	Table.Add(TEXT("|---|---|---|---|---|---|---|---|"));
	for (const FExample& Example : Examples)
	{
		const TStrongObjectPtr<UMapForgeMapType> MapType(LoadObject<UMapForgeMapType>(nullptr, Example.Path));
		if (!TestNotNull(FString::Printf(TEXT("%s loads"), Example.Name), MapType.Get()))
		{
			continue;
		}
		// A client runs the whole stack except the navmesh, unless the project builds navmeshes on clients.
		const TStrongObjectPtr<UMapForgeMapType> ClientMapType(DuplicateObject<UMapForgeMapType>(MapType.Get(), GetTransientPackage()));
		if (!UMapForgeSettings::Get().bBuildNavMeshOnClients)
		{
			ClientMapType->Realizers.RemoveAll([](const UMapForgeRealizer* R) { return R && R->IsA<UMapForgeRealizer_NavMesh>(); });
		}
		TMap<FString, double> NodeTotals;
		TMap<FString, double> RealizerTotals;
		int32 Runs = 0;
		enum class EStack : uint8 { Listen, Client, Dedicated };
		for (const EStack Stack : { EStack::Listen, EStack::Client, EStack::Dedicated })
		{
			const bool bDedicated = Stack == EStack::Dedicated;
			const UMapForgeMapType& StackMapType = Stack == EStack::Client ? *ClientMapType : *MapType;
			const TCHAR* StackName = Stack == EStack::Listen ? TEXT("listen/standalone") : Stack == EStack::Client ? TEXT("client") : TEXT("dedicated");
			for (const int32 Seed : { 1, 2, 3 })
			{
				const FString Bookmark = FString::Printf(TEXT("MapForge %s %s seed %d"), Example.Name, StackName, Seed);
				TRACE_BOOKMARK(TEXT("%s"), *Bookmark);
				const double Start = FPlatformTime::Seconds();
				const TSharedPtr<FMapForgeGenerateResult> Result = Generate(*MapType, Seed);
				const double LayoutMs = (FPlatformTime::Seconds() - Start) * 1000.0;
				if (!TestTrue(Bookmark + TEXT(" generates"), Result && Result->IsSuccess()))
				{
					continue;
				}
				AMapForgeInstance* Instance = TestWorld.SpawnInstance(FTransform(FVector(Seed * 2000000.0, 0.0, 0.0)));
				FMapForgeRealizeOptions Options;
				Options.BudgetMilliseconds = 12.f;
				Options.bSkipCosmetic = bDedicated;
				TestTrue(TEXT("Realization starts"), Instance->StartRealization(TSharedPtr<const FMapLayout>(Result, &Result->Layout), StackMapType, Options));
				int32 Frames = 0;
				double MaxStepMs = 0.0;
				const bool bDone = DriveLikeLoadingScreen(*Instance, *TestWorld.World, 120.0, Frames, MaxStepMs);
				TestTrue(Bookmark + TEXT(" realizes"), bDone);
				const double TotalMs = (FPlatformTime::Seconds() - Start) * 1000.0;
				const FMapForgeRealizationStats& Stats = Instance->GetStats();
				const bool bCold = Stats.ColdAssetCount > 0;
				Table.Add(FString::Printf(TEXT("| %s | %s | %d | %d (%d cold, load %.0f ms) | %.0f (%d) | %.0f (%d, longest step %.1f ms) | %.0f | %s |"), Example.Name,
					StackName, Seed, Stats.AssetCount, Stats.ColdAssetCount, Stats.LoadMilliseconds, LayoutMs, Result->Attempts,
					Stats.TotalMilliseconds, Frames, MaxStepMs, TotalMs, TotalMs <= BudgetMs ? TEXT("yes") : TEXT("**no**")));
				if (!bCold && TotalMs > BudgetMs)
				{
					AddError(FString::Printf(TEXT("%s: %.0f ms, over the 3 s budget"), *Bookmark, TotalMs));
				}
				int32 Scattered = 0;
				const FString Fingerprint = ScatterFingerprint(*Instance, Scattered);
				Report(FString::Printf(TEXT("%s: scatter %d instances, fingerprint %s"), *Bookmark, Scattered, *Fingerprint));
				if (Seed == 1)
				{
					for (const FString& Line : Stats.ToLines())
					{
						Report(Bookmark + TEXT(":   ") + Line);
					}
				}
				if (Stack == EStack::Listen)
				{
					++Runs;
					for (const FMapForgeNodeTiming& Node : Result->NodeTimings)
					{
						NodeTotals.FindOrAdd(Node.NodeTitle) += Node.Milliseconds;
					}
					for (const FMapForgeRealizerTiming& R : Stats.Realizers)
					{
						RealizerTotals.FindOrAdd(R.Name) += R.ApplyMilliseconds + R.AsyncMilliseconds;
					}
				}
				for (const FString& Message : Stats.Messages)
				{
					AddWarning(Bookmark + TEXT(": ") + Message);
				}
				TeardownAndPurge(Instance);
			}
		}
		// Top offenders (average over the listen/standalone seeds).
		NodeTotals.ValueSort([](double A, double B) { return A > B; });
		RealizerTotals.ValueSort([](double A, double B) { return A > B; });
		int32 Shown = 0;
		for (const TPair<FString, double>& Pair : NodeTotals)
		{
			if (Shown++ == 5) { break; }
			Report(FString::Printf(TEXT("%s top node: %-36s %8.1f ms avg"), Example.Name, *Pair.Key, Pair.Value / FMath::Max(Runs, 1)));
		}
		Shown = 0;
		for (const TPair<FString, double>& Pair : RealizerTotals)
		{
			if (Shown++ == 5) { break; }
			Report(FString::Printf(TEXT("%s top realizer (apply + async): %-24s %8.1f ms avg"), Example.Name, *Pair.Key, Pair.Value / FMath::Max(Runs, 1)));
		}
	}
	for (const FString& Line : Table)
	{
		Report(Line);
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
