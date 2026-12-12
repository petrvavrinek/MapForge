#include "Async/TaskGraphInterfaces.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SplineMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "RHIGlobals.h"
#include "Examples/MapForgeExampleLibrary.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeMapType.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "MapForgeTestPrefab.h"
#include "Realization/MapForgeAnchorMarker.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_Cliffs.h"
#include "Realization/MapForgeRealizer_PathSurface.h"
#include "Realization/MapForgeRealizer_Prefabs.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "Realization/MapForgeRealizer_Water.h"
#include "Realization/MapForgeTheme.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Util/MapForgeNodeUtil.h"

AMapForgeTestPrefab::AMapForgeTestPrefab()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Guard = CreateDefaultSubobject<UMapForgeAnchorMarker>(TEXT("Guard"));
	Guard->SetupAttachment(RootComponent);
	Guard->SetRelativeLocationAndRotation(FVector(300.0, 0.0, 0.0), FRotator(0.0, 90.0, 0.0));
	Guard->Tag = MapForgeTags::Anchor_EnemyCamp;
	Guard->Radius = 500.f;
	Loot = CreateDefaultSubobject<UMapForgeAnchorMarker>(TEXT("Loot"));
	Loot->SetupAttachment(RootComponent);
	Loot->SetRelativeLocation(FVector(-200.0, 150.0, 0.0));
	Loot->Tag = MapForgeTags::Anchor_Chest;
	Loot->MarkerName = TEXT("Chest");
}

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::RealizationTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** A temporary game world (async collision cooking, physics scene) that is destroyed with this object. */
	struct FTestWorld
	{
		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MapForgeRealizationTest"));
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
		}

		~FTestWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(/*bInformEngineOfWorld*/ false);
		}

		UWorld* World = nullptr;
	};

	/** Forest example Map Type with the default realizer stack and a theme of engine placeholder meshes. */
	struct FForestSetup
	{
		explicit FForestSetup(FAutomationTestBase& Test)
		{
			Graph = TStrongObjectPtr<UMapForgeGraph>(NewObject<UMapForgeGraph>(GetTransientPackage()));
			Test.TestTrue(TEXT("Forest graph builds"), UMapForgeExampleLibrary::BuildForestExampleGraph(Graph.Get()));
			TArray<FMapForgeDiagnostic> Diagnostics;
			Compiled = Graph->Compile(Diagnostics);
			Test.TestTrue(TEXT("Forest graph compiles"), Compiled.IsValid());

			Theme = TStrongObjectPtr<UMapForgeTheme>(NewObject<UMapForgeTheme>(GetTransientPackage()));
			const TSoftObjectPtr<UStaticMesh> Cube(FSoftObjectPath(TEXT("/Engine/BasicShapes/Cube.Cube")));
			for (const FGameplayTag Tag : { FGameplayTag(MapForgeTags::Theme_Cliff), FGameplayTag(MapForgeTags::Theme_PathEdge_Road) })
			{
				FMapForgeThemeMeshSet& Set = Theme->MeshSets.AddDefaulted_GetRef();
				Set.Tag = Tag;
				Set.Meshes.AddDefaulted_GetRef().Mesh = Cube;
			}
			Theme->TerrainRegionLayers = { MapForgeTags::Region_Clearing, MapForgeTags::Region_DenseForest, MapForgeTags::Region_Swamp, MapForgeTags::Region_Rim };

			MapType = TStrongObjectPtr<UMapForgeMapType>(NewObject<UMapForgeMapType>(GetTransientPackage()));
			MapType->Graph = Graph.Get();
			MapType->Theme = Theme.Get();
			// The terrain stack (the default stack also has Prefabs and, with MapForgePCG, PCG Scatter).
			for (UClass* Class : { UMapForgeRealizer_Terrain::StaticClass(), UMapForgeRealizer_Water::StaticClass(), UMapForgeRealizer_PathSurface::StaticClass(), UMapForgeRealizer_Cliffs::StaticClass() })
			{
				MapType->Realizers.Add(NewObject<UMapForgeRealizer>(MapType.Get(), Class));
			}
		}

		TSharedPtr<FMapForgeGenerateResult> Generate(int32 Seed, double MapSize) const
		{
			FMapForgeGenerateRequest Request;
			Request.Graph = Compiled;
			Request.Seed = Seed;
			Request.MapTypeId = TEXT("RealizationTest");
			Request.ParameterOverrides.Add(FMapForgeParameter(TEXT("MapSize"), MapSize));
			return MakeShared<FMapForgeGenerateResult>(FMapForgeExecutor::Generate(Request));
		}

		TStrongObjectPtr<UMapForgeGraph> Graph;
		TStrongObjectPtr<UMapForgeTheme> Theme;
		TStrongObjectPtr<UMapForgeMapType> MapType;
		TSharedPtr<const FMapForgeCompiledGraph> Compiled;
	};

	template <typename T>
	T* FindRealizer(const AMapForgeInstance& Instance)
	{
		for (UMapForgeRealizer* R : Instance.GetRealizers())
		{
			if (T* Typed = Cast<T>(R))
			{
				return Typed;
			}
		}
		return nullptr;
	}

	template <typename T>
	int32 CountComponents(const AMapForgeInstance& Instance)
	{
		TArray<T*> Components;
		Instance.GetComponents<T>(Components);
		return Components.Num();
	}

	/** Sum of all terrain vertex heights: differs between landscapes. */
	double TerrainChecksum(const AMapForgeInstance& Instance)
	{
		double Sum = 0.0;
		TArray<UDynamicMeshComponent*> Components;
		Instance.GetComponents<UDynamicMeshComponent>(Components);
		for (UDynamicMeshComponent* C : Components)
		{
			if (!C->IsCollisionEnabled())
			{
				continue; // Water.
			}
			C->ProcessMesh([&Sum](const UE::Geometry::FDynamicMesh3& Mesh)
			{
				for (const int32 V : Mesh.VertexIndicesItr())
				{
					Sum += Mesh.GetVertex(V).Z;
				}
			});
		}
		return Sum;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeRealizeForestTest, "MapForge.Realization.Forest", UE::MapForge::RealizationTests::TestFlags)
bool FMapForgeRealizeForestTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::RealizationTests;

	FForestSetup Setup(*this);
	if (!Setup.Compiled)
	{
		return false;
	}
	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;

	constexpr double MapSize = 100000.0; // 1 km
	const TSharedPtr<FMapForgeGenerateResult> Result = Setup.Generate(1, MapSize);
	if (!TestTrue(TEXT("Seed 1 generates"), Result->IsSuccess()))
	{
		return false;
	}
	const FMapLayout& Layout = Result->Layout;

	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	AMapForgeInstance* Instance = World->SpawnActor<AMapForgeInstance>(AMapForgeInstance::StaticClass(), FTransform(FVector(1000.0, -2000.0, 500.0)), Params);
	FMapForgeRealizeOptions Options;
	Options.BudgetMilliseconds = 0.f;
	Options.MaxStage = EMapForgeRealizerStage::Full;
	TestTrue(TEXT("Realization starts"), Instance->StartRealization(TSharedPtr<const FMapLayout>(Result, &Result->Layout), *Setup.MapType, Options));
	if (!TestTrue(TEXT("Realization finishes"), Instance->FinishRealizationBlocking(120.0)))
	{
		Instance->Teardown();
		Instance->Destroy();
		return false;
	}

	const FMapForgeRealizationStats& Stats = Instance->GetStats();
	AddInfo(FString::Printf(TEXT("1 km forest, seed 1: layout %.1f ms (%d attempt(s))"), Result->TotalMilliseconds, Result->Attempts));
	for (const FString& Line : Stats.ToLines())
	{
		AddInfo(Line);
		UE_LOG(LogTemp, Display, TEXT("MapForge realization timing: %s"), *Line);
	}
	for (const FString& Message : Stats.Messages)
	{
		AddWarning(Message);
	}

	// Apply order respects dependencies (Terrain first).
	TestTrue(TEXT("Terrain is applied first"), Instance->GetRealizers().Num() == 4 && Instance->GetRealizers()[0]->IsA<UMapForgeRealizer_Terrain>());

	// Terrain: one component per heightfield chunk, all with cooked collision.
	const FMapHeightField& HF = Layout.HeightField;
	TArray<UDynamicMeshComponent*> Meshes;
	Instance->GetComponents<UDynamicMeshComponent>(Meshes);
	int32 TerrainChunks = 0;
	int32 Cooked = 0;
	for (UDynamicMeshComponent* C : Meshes)
	{
		if (C->IsCollisionEnabled())
		{
			++TerrainChunks;
			Cooked += C->GetBodySetup() && !C->GetBodySetup()->TriMeshGeometries.IsEmpty() ? 1 : 0;
		}
	}
	TestEqual(TEXT("One terrain component per heightfield chunk"), TerrainChunks, HF.NumChunksX * HF.NumChunksY);
	TestEqual(TEXT("Every terrain chunk has cooked collision"), Cooked, TerrainChunks);

	const UMapForgeRealizer_Water* Water = FindRealizer<UMapForgeRealizer_Water>(*Instance);
	const UMapForgeRealizer_Cliffs* Cliffs = FindRealizer<UMapForgeRealizer_Cliffs>(*Instance);
	const UMapForgeRealizer_PathSurface* PathSurface = FindRealizer<UMapForgeRealizer_PathSurface>(*Instance);
	TestTrue(TEXT("Water bodies (the forest has a river)"), Water && Water->GetPreparedBodyCount() >= 1);
	TestEqual(TEXT("Water components"), Meshes.Num() - TerrainChunks, Water ? Water->GetPreparedBodyCount() : -1);
	TestTrue(TEXT("Rim cliff pieces"), Cliffs && Cliffs->GetPreparedPieceCount(/*bRim*/ true) > 100);
	TestTrue(TEXT("Plateau cliff pieces"), Cliffs && Cliffs->GetPreparedPieceCount(/*bRim*/ false) > 10);
	TestTrue(TEXT("Cliff ISMs"), CountComponents<UInstancedStaticMeshComponent>(*Instance) > 0);
	TestTrue(TEXT("Road edge pieces"), PathSurface && PathSurface->GetPreparedPieceCount() > 0 && CountComponents<USplineMeshComponent>(*Instance) == PathSurface->GetPreparedPieceCount());
	AddInfo(FString::Printf(TEXT("Components: %d terrain chunks, %d water bodies, %d cliff ISMs (%d riser + %d rim pieces), %d path edge pieces"),
		TerrainChunks, Meshes.Num() - TerrainChunks, CountComponents<UInstancedStaticMeshComponent>(*Instance),
		Cliffs ? Cliffs->GetPreparedPieceCount(false) : 0, Cliffs ? Cliffs->GetPreparedPieceCount(true) : 0, CountComponents<USplineMeshComponent>(*Instance)));

	// Walkable: a downward trace at the entry portal and every POI hits the terrain at the layout height.
	World->Tick(LEVELTICK_All, 0.016f);
	const FTransform& Origin = Instance->GetActorTransform();
	TArray<FVector2D> Probes;
	for (const FMapPortal& Portal : Layout.Portals) { Probes.Add(NodeUtil::Pos2D(Portal.Transform)); }
	for (const FMapPOI& POI : Layout.POIs) { Probes.Add(NodeUtil::Pos2D(POI.Transform)); }
	int32 Hits = 0;
	for (const FVector2D& P : Probes)
	{
		const double Expected = HF.SampleHeight(P);
		const FVector Top = Origin.TransformPosition(FVector(P.X, P.Y, Expected + 5000.0));
		const FVector Bottom = Origin.TransformPosition(FVector(P.X, P.Y, Expected - 5000.0));
		FHitResult Hit;
		FCollisionQueryParams Query(TEXT("MapForgeTest"), /*bTraceComplex*/ false);
		if (World->LineTraceSingleByChannel(Hit, Top, Bottom, ECC_Visibility, Query) && Hit.GetComponent() && Hit.GetComponent()->IsA<UDynamicMeshComponent>())
		{
			const double Local = Origin.InverseTransformPosition(Hit.ImpactPoint).Z;
			Hits += FMath::Abs(Local - Expected) < 30.0 ? 1 : 0;
			if (FMath::Abs(Local - Expected) >= 30.0)
			{
				AddWarning(FString::Printf(TEXT("Trace at (%.0f, %.0f) hit %.1f, layout height %.1f"), P.X, P.Y, Local, Expected));
			}
		}
		else
		{
			AddWarning(FString::Printf(TEXT("No terrain hit at (%.0f, %.0f)"), P.X, P.Y));
		}
	}
	TestEqual(TEXT("Traces hit the terrain at portals and POIs"), Hits, Probes.Num());

	// A new seed gives a different landscape.
	const double Checksum1 = TerrainChecksum(*Instance);
	const TSharedPtr<FMapForgeGenerateResult> Result2 = Setup.Generate(2, MapSize);
	if (TestTrue(TEXT("Seed 2 generates"), Result2->IsSuccess()))
	{
		Options.MaxStage = EMapForgeRealizerStage::Terrain;
		TestTrue(TEXT("Re-realization starts"), Instance->StartRealization(TSharedPtr<const FMapLayout>(Result2, &Result2->Layout), *Setup.MapType, Options));
		TestTrue(TEXT("Re-realization finishes"), Instance->FinishRealizationBlocking(120.0));
		TestEqual(TEXT("Terrain stage realizes only the terrain"), Instance->GetRealizers().Num(), 1);
		TestEqual(TEXT("Terrain stage: no cliff ISMs"), CountComponents<UInstancedStaticMeshComponent>(*Instance), 0);
		TestNotEqual(TEXT("Seed 2 terrain differs from seed 1"), TerrainChecksum(*Instance), Checksum1);
	}

	// Teardown removes everything.
	Instance->Teardown();
	TArray<UActorComponent*> Remaining;
	Instance->GetComponents(Remaining);
	TestEqual(TEXT("After teardown only the root remains"), Remaining.Num(), 1);
	TestEqual(TEXT("After teardown no realized components"), Instance->GetRealizedComponentCount(), 0);
	Instance->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeRealizeBudgetTest, "MapForge.Realization.Budgeted", UE::MapForge::RealizationTests::TestFlags)
bool FMapForgeRealizeBudgetTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::RealizationTests;

	FForestSetup Setup(*this);
	if (!Setup.Compiled)
	{
		return false;
	}
	FTestWorld TestWorld;
	const TSharedPtr<FMapForgeGenerateResult> Result = Setup.Generate(3, 100000.0);
	if (!TestTrue(TEXT("Seed 3 generates"), Result->IsSuccess()))
	{
		return false;
	}

	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	AMapForgeInstance* Instance = TestWorld.World->SpawnActor<AMapForgeInstance>(AMapForgeInstance::StaticClass(), FTransform::Identity, Params);
	FMapForgeRealizeOptions Options;
	Options.BudgetMilliseconds = 12.f;
	TestTrue(TEXT("Realization starts"), Instance->StartRealization(TSharedPtr<const FMapLayout>(Result, &Result->Layout), *Setup.MapType, Options));

	/**
	 * Drive it like the game loop: one realization frame (what its core ticker does), then game-thread tasks.
	 * (The automation worker itself runs inside the core ticker, so ticking FTSTicker here would do nothing.)
	 */
	const double Deadline = FPlatformTime::Seconds() + 120.0;
	double MaxFrameMs = 0.0;
	int32 Frames = 0;
	while (Instance->IsRealizing() && FPlatformTime::Seconds() < Deadline)
	{
		const double Start = FPlatformTime::Seconds();
		Instance->StepRealization();
		MaxFrameMs = FMath::Max(MaxFrameMs, (FPlatformTime::Seconds() - Start) * 1000.0);
		// What the engine tick does between frames: async loading and game-thread tasks (cook completions).
		ProcessAsyncLoading(/*bUseTimeLimit*/ true, /*bUseFullTimeLimit*/ false, 0.005);
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		FPlatformProcess::Sleep(0.002f);
		++Frames;
	}
	if (!TestTrue(TEXT("Budgeted realization finishes"), Instance->IsRealized()))
	{
		Instance->Teardown();
		Instance->Destroy();
		return false;
	}
	for (const FString& Line : Instance->GetStats().ToLines())
	{
		AddInfo(Line);
		UE_LOG(LogTemp, Display, TEXT("MapForge budgeted realization: %s"), *Line);
	}
	AddInfo(FString::Printf(TEXT("Budget 12 ms: %d frames, longest frame %.1f ms"), Frames, MaxFrameMs));
	UE_LOG(LogTemp, Display, TEXT("MapForge budgeted realization: %d frames, longest frame %.1f ms"), Frames, MaxFrameMs);
	TestTrue(TEXT("Apply is spread over several frames"), Instance->GetStats().Realizers.Num() > 0 && Instance->GetStats().Realizers[0].ApplyFrames > 1);
	// One work item (a chunk or an ISM batch) may overrun the slice; the frame must stay near the budget.
	TestTrue(TEXT("No frame far above the budget"), MaxFrameMs < 50.0);
	Instance->Teardown();
	Instance->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeRealizeExampleAssetTest, "MapForge.Realization.ExampleAsset", UE::MapForge::RealizationTests::TestFlags)
bool FMapForgeRealizeExampleAssetTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::RealizationTests;

	UMapForgeMapType* MapType = LoadObject<UMapForgeMapType>(nullptr, TEXT("/MapForge/Examples/Forest/MFMT_Example_Forest.MFMT_Example_Forest"));
	if (!TestNotNull(TEXT("MFMT_Example_Forest loads (run Scripts/create_example_content.py)"), MapType))
	{
		return false;
	}
	TestTrue(TEXT("Example Map Type has the default realizer stack (with Prefabs)"), MapType->Realizers.Num() >= 5
		&& MapType->Realizers.ContainsByPredicate([](const UMapForgeRealizer* R) { return R && R->IsA<UMapForgeRealizer_Prefabs>(); }));
	TestNotNull(TEXT("Example Map Type has a theme"), MapType->Theme.Get());

	// The plugin materials compile (only checkable with a real RHI; -nullrhi has no shader maps).
	for (const TCHAR* Path : { TEXT("/MapForge/Materials/M_MapForge_Terrain.M_MapForge_Terrain"), TEXT("/MapForge/Materials/M_MapForge_Water.M_MapForge_Water"), TEXT("/MapForge/Materials/M_MapForge_Rock.M_MapForge_Rock") })
	{
		UMaterial* Material = LoadObject<UMaterial>(nullptr, Path);
		if (!TestNotNull(FString::Printf(TEXT("%s loads"), Path), Material))
		{
			continue;
		}
		if (FMaterialResource* Resource = Material->GetMaterialResource(GMaxRHIShaderPlatform))
		{
			Resource->FinishCompilation();
			for (const FString& Error : Resource->GetCompileErrors())
			{
				AddError(FString::Printf(TEXT("%s: %s"), Path, *Error));
			}
			AddInfo(FString::Printf(TEXT("%s compiled (%d errors)"), Path, Resource->GetCompileErrors().Num()));
		}
	}

	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = MapType->Graph ? MapType->Graph->Compile(Diagnostics) : nullptr;
	if (!TestTrue(TEXT("Example graph compiles"), Compiled.IsValid()))
	{
		return false;
	}
	FMapForgeGenerateRequest Request;
	Request.Graph = Compiled;
	Request.Seed = 7;
	Request.MapTypeId = MapType->GetMapTypeId();
	Request.ParameterOverrides = MapType->ParameterOverrides;
	const TSharedPtr<FMapForgeGenerateResult> Result = MakeShared<FMapForgeGenerateResult>(FMapForgeExecutor::Generate(Request));
	if (!TestTrue(TEXT("Seed 7 generates"), Result->IsSuccess()))
	{
		return false;
	}

	FTestWorld TestWorld;
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	AMapForgeInstance* Instance = TestWorld.World->SpawnActor<AMapForgeInstance>(AMapForgeInstance::StaticClass(), FTransform::Identity, Params);
	FMapForgeRealizeOptions Options;
	Options.BudgetMilliseconds = 0.f;
	TestTrue(TEXT("Realization starts"), Instance->StartRealization(TSharedPtr<const FMapLayout>(Result, &Result->Layout), *MapType, Options));
	TestTrue(TEXT("Realization finishes"), Instance->FinishRealizationBlocking(120.0));
	TestEqual(TEXT("No realization warnings"), Instance->GetStats().Messages.Num(), 0);

	TArray<UDynamicMeshComponent*> Meshes;
	Instance->GetComponents<UDynamicMeshComponent>(Meshes);
	int32 WithThemeMaterial = 0;
	for (UDynamicMeshComponent* C : Meshes)
	{
		UMaterialInterface* M = C->GetMaterial(0);
		WithThemeMaterial += M && M != UMaterial::GetDefaultMaterial(MD_Surface) ? 1 : 0;
	}
	TestEqual(TEXT("Terrain and water use the theme / plugin materials"), WithThemeMaterial, Meshes.Num());
	TestTrue(TEXT("Cliff pieces placed"), CountComponents<UInstancedStaticMeshComponent>(*Instance) > 0);
	for (const FString& Line : Instance->GetStats().ToLines())
	{
		AddInfo(Line);
	}
	Instance->Teardown();
	Instance->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeRealizePrefabsTest, "MapForge.Realization.Prefabs", UE::MapForge::RealizationTests::TestFlags)
bool FMapForgeRealizePrefabsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::RealizationTests;

	FForestSetup Setup(*this);
	if (!Setup.Compiled)
	{
		return false;
	}
	// Every POI type resolves to the test prefab through the parent tag MapForge.POI.
	FMapForgeThemePrefabSet& Set = Setup.Theme->Prefabs.AddDefaulted_GetRef();
	Set.Tag = FGameplayTag::RequestGameplayTag(TEXT("MapForge.POI"));
	Set.Variants.AddDefaulted_GetRef().PrefabActor = AMapForgeTestPrefab::StaticClass();
	Setup.MapType->Realizers.Reset();
	Setup.MapType->Realizers.Add(NewObject<UMapForgeRealizer_Terrain>(Setup.MapType.Get()));
	Setup.MapType->Realizers.Add(NewObject<UMapForgeRealizer_Prefabs>(Setup.MapType.Get()));

	const TSharedPtr<FMapForgeGenerateResult> Result = Setup.Generate(1, 100000.0);
	if (!TestTrue(TEXT("Seed 1 generates"), Result->IsSuccess()))
	{
		return false;
	}
	const FMapLayout& Layout = Result->Layout;
	TestTrue(TEXT("The forest has POIs"), Layout.POIs.Num() >= 3);

	FTestWorld TestWorld;
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	const FTransform Origin1(FRotator::ZeroRotator, FVector(1000.0, -2000.0, 500.0));
	AMapForgeInstance* Instance = TestWorld.World->SpawnActor<AMapForgeInstance>(AMapForgeInstance::StaticClass(), Origin1, Params);
	FMapForgeRealizeOptions Options;
	Options.BudgetMilliseconds = 0.f;
	const TSharedPtr<const FMapLayout> LayoutPtr(Result, &Result->Layout);
	TestTrue(TEXT("Realization starts"), Instance->StartRealization(LayoutPtr, *Setup.MapType, Options));
	TestTrue(TEXT("Realization finishes"), Instance->FinishRealizationBlocking(120.0));
	TestEqual(TEXT("No warnings"), Instance->GetStats().Messages.Num(), 0);

	// One prefab per POI, on its pad.
	const UMapForgeRealizer_Prefabs* Prefabs = Instance->FindRealizer<UMapForgeRealizer_Prefabs>();
	TestEqual(TEXT("One prefab actor per POI"), Instance->GetRealizedActorCount(), Layout.POIs.Num());
	int32 OnPad = 0;
	for (const AActor* Actor : Prefabs->GetSpawnedActors())
	{
		const FVector Local = Origin1.InverseTransformPosition(Actor->GetActorLocation());
		const FMapPOI* POI = Layout.POIs.FindByPredicate([&](const FMapPOI& P) { return FVector2D::Distance(NodeUtil::Pos2D(P.Transform), FVector2D(Local)) < 1.0; });
		OnPad += POI && FMath::Abs(Local.Z - Layout.HeightField.SampleHeight(FVector2D(Local))) < 1.0 && Actor->GetOwner() == Instance ? 1 : 0;
	}
	TestEqual(TEXT("Every prefab sits on its POI pad, owned by the instance"), OnPad, Layout.POIs.Num());

	// Markers became anchors: two per POI, linked to it, unique ids, merged with the layout's anchors.
	TArray<FMapAnchor> All;
	Instance->GatherAnchors(All);
	TestEqual(TEXT("Anchors = layout + 2 markers per POI"), All.Num(), Layout.Anchors.Num() + 2 * Layout.POIs.Num());
	TSet<uint64> Ids;
	for (const FMapAnchor& A : All)
	{
		Ids.Add(A.Id.Value);
	}
	TestEqual(TEXT("Anchor ids are unique"), Ids.Num(), All.Num());
	TMap<uint64, FTransform> Marker1;
	int32 Linked = 0;
	for (const FMapPOI& POI : Layout.POIs)
	{
		const TArray<FMapForgeId>* POIAnchors = Prefabs->FindPOIAnchors(POI.Id);
		Linked += POIAnchors && POIAnchors->Num() == 2 && POIAnchors->Contains(UMapForgeRealizer_Prefabs::MakeMarkerAnchorId(POI.Id, TEXT("Chest"))) ? 1 : 0;
	}
	TestEqual(TEXT("Each POI links its marker anchors (named by MarkerName or component name)"), Linked, Layout.POIs.Num());
	for (const FMapAnchor& A : Prefabs->GetRealizedAnchors())
	{
		Marker1.Add(A.Id.Value, A.Transform);
		TestTrue(TEXT("Marker anchor tags"), A.Tag == MapForgeTags::Anchor_EnemyCamp || A.Tag == MapForgeTags::Anchor_Chest);
	}

	// Same layout at another slot origin: same ids and the same instance-local transforms.
	const FTransform Origin2(FRotator(0.0, 30.0, 0.0), FVector(-50000.0, 70000.0, -300.0));
	Instance->SetActorTransform(Origin2);
	TestTrue(TEXT("Re-realization starts"), Instance->StartRealization(LayoutPtr, *Setup.MapType, Options));
	TestTrue(TEXT("Re-realization finishes"), Instance->FinishRealizationBlocking(120.0));
	const UMapForgeRealizer_Prefabs* Prefabs2 = Instance->FindRealizer<UMapForgeRealizer_Prefabs>();
	int32 Same = 0;
	for (const FMapAnchor& A : Prefabs2->GetRealizedAnchors())
	{
		const FTransform* Before = Marker1.Find(A.Id.Value);
		Same += Before && Before->GetLocation().Equals(A.Transform.GetLocation(), 0.5) && Before->GetRotation().Equals(A.Transform.GetRotation(), 1e-3) ? 1 : 0;
	}
	TestEqual(TEXT("Marker anchors are stable across slots (ids and local transforms)"), Same, Marker1.Num());

	TArray<TWeakObjectPtr<AActor>> Spawned;
	for (AActor* Actor : Prefabs2->GetSpawnedActors())
	{
		Spawned.Add(Actor);
	}
	Instance->Teardown();
	TestEqual(TEXT("Teardown destroys the prefabs"), Spawned.FilterByPredicate([](const TWeakObjectPtr<AActor>& A) { return A.IsValid() && !A->IsActorBeingDestroyed(); }).Num(), 0);
	Instance->GatherAnchors(All);
	TestEqual(TEXT("Teardown drops the marker anchors"), All.Num(), 0);
	Instance->Destroy();
	return true;
}

#endif
