#include "Tests/MapForgeTestNodes.h"

#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNodeContext.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeMapType.h"
#include "Misc/AutomationTest.h"
#include "Nodes/MapForgeNode_Bounds.h"
#include "Nodes/MapForgeNode_LayoutOutput.h"
#include "Nodes/MapForgeNode_NoiseHeight.h"
#include "Nodes/MapForgeNode_PoissonPoints.h"
#include "Nodes/MapForgeNode_VoronoiRegions.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

void UMapForgeTestNode_PointsPassThrough::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("In"), EMapForgeDataType::Points);
	Pins.AddOutput(TEXT("Out"), EMapForgeDataType::Points);
}

EMapForgeNodeResult UMapForgeTestNode_PointsPassThrough::Execute(FMapForgeNodeContext& Ctx) const
{
	if (Ctx.GetAttempt() < FailUntilAttempt)
	{
		Ctx.Warning(TEXT("Test validation failure."));
		return EMapForgeNodeResult::Fail;
	}
	const TSharedPtr<const FMapForgePointsData> In = Ctx.GetInput<FMapForgePointsData>(TEXT("In"));
	if (In.IsValid())
	{
		Ctx.SetOutput(TEXT("Out"), In.ToSharedRef());
	}
	else
	{
		Ctx.SetOutput(TEXT("Out"), MakeShared<FMapForgePointsData>());
	}
	return EMapForgeNodeResult::Success;
}

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::Tests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** Bounds -> Poisson -> Voronoi, Bounds -> Noise Height, all into Layout Output. Smaller than the example for speed. */
	TStrongObjectPtr<UMapForgeGraph> MakeBasicGraph(bool bWithPassThrough = false, int32 FailUntilAttempt = 0)
	{
		TStrongObjectPtr<UMapForgeGraph> Graph(NewObject<UMapForgeGraph>(GetTransientPackage()));

		UMapForgeNode_Bounds* Bounds = CastChecked<UMapForgeNode_Bounds>(Graph->AddNode(UMapForgeNode_Bounds::StaticClass(), TEXT("Bounds")));
		Bounds->SizeX = 30000.f;
		Bounds->SizeY = 24000.f;

		UMapForgeNode_PoissonPoints* Poisson = CastChecked<UMapForgeNode_PoissonPoints>(Graph->AddNode(UMapForgeNode_PoissonPoints::StaticClass(), TEXT("Poisson")));
		Poisson->MinDistance = 3000.f;

		Graph->AddNode(UMapForgeNode_VoronoiRegions::StaticClass(), TEXT("Voronoi"));

		UMapForgeNode_NoiseHeight* Height = CastChecked<UMapForgeNode_NoiseHeight>(Graph->AddNode(UMapForgeNode_NoiseHeight::StaticClass(), TEXT("Height")));
		Height->CellSize = 200.f;

		Graph->AddNode(UMapForgeNode_LayoutOutput::StaticClass(), TEXT("Output"));

		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Poisson"), TEXT("Domain"));
		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Voronoi"), TEXT("Domain"));
		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Height"), TEXT("Domain"));
		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Output"), TEXT("Domain"));
		Graph->AddLink(TEXT("Height"), TEXT("HeightField"), TEXT("Output"), TEXT("HeightField"));
		Graph->AddLink(TEXT("Voronoi"), TEXT("Regions"), TEXT("Output"), TEXT("Regions"));

		if (bWithPassThrough)
		{
			UMapForgeTestNode_PointsPassThrough* Pass = CastChecked<UMapForgeTestNode_PointsPassThrough>(
				Graph->AddNode(UMapForgeTestNode_PointsPassThrough::StaticClass(), TEXT("Pass")));
			Pass->FailUntilAttempt = FailUntilAttempt;
			Graph->AddLink(TEXT("Poisson"), TEXT("Points"), TEXT("Pass"), TEXT("In"));
			Graph->AddLink(TEXT("Pass"), TEXT("Out"), TEXT("Voronoi"), TEXT("Points"));
		}
		else
		{
			Graph->AddLink(TEXT("Poisson"), TEXT("Points"), TEXT("Voronoi"), TEXT("Points"));
		}
		return Graph;
	}

	FMapForgeGenerateResult Run(const TSharedPtr<const FMapForgeCompiledGraph>& Compiled, int32 Seed, bool bParallel, int32 MaxAttempts = 8)
	{
		FMapForgeGenerateRequest Request;
		Request.Graph = Compiled;
		Request.Seed = Seed;
		Request.MapTypeId = TEXT("Test");
		Request.bParallel = bParallel;
		Request.MaxAttempts = MaxAttempts;
		return FMapForgeExecutor::Generate(Request);
	}

	bool ContainsMessage(const TArray<FMapForgeDiagnostic>& Diagnostics, const TCHAR* Text)
	{
		return Diagnostics.ContainsByPredicate([Text](const FMapForgeDiagnostic& D)
		{
			return D.Severity == EMapForgeSeverity::Error && D.Message.Contains(Text);
		});
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeLayoutDeterminismTest, "MapForge.Layout.Determinism", UE::MapForge::Tests::TestFlags)
bool FMapForgeLayoutDeterminismTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::Tests;

	TStrongObjectPtr<UMapForgeGraph> Graph = MakeBasicGraph();
	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(Diagnostics);
	if (!TestTrue(TEXT("Basic graph compiles"), Compiled.IsValid()))
	{
		return false;
	}

	// Run A in parallel, run B serially from a fresh compile: same seed must give the same hash either way.
	TArray<FMapForgeDiagnostic> Diagnostics2;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled2 = Graph->Compile(Diagnostics2);
	TestEqual(TEXT("Graph version is stable across compiles"), Compiled2->GraphVersion, Compiled->GraphVersion);

	int32 Mismatches = 0;
	for (int32 Seed = 1; Seed <= 100; ++Seed)
	{
		const FMapForgeGenerateResult A = Run(Compiled, Seed, /*bParallel*/ true);
		const FMapForgeGenerateResult B = Run(Compiled2, Seed, /*bParallel*/ false);
		if (!A.IsSuccess() || !B.IsSuccess())
		{
			AddError(FString::Printf(TEXT("Seed %d failed to generate."), Seed));
			return false;
		}
		if (A.Layout.Header.LayoutHash != B.Layout.Header.LayoutHash)
		{
			++Mismatches;
			AddError(FString::Printf(TEXT("Seed %d: hash %s != %s"), Seed,
				*UE::MapForge::LayoutHashToString(A.Layout.Header.LayoutHash), *UE::MapForge::LayoutHashToString(B.Layout.Header.LayoutHash)));
		}
		// The stored hash must equal a recomputation.
		TestEqual(TEXT("Stored hash matches recomputation"), UE::MapForge::ComputeLayoutHash(A.Layout), A.Layout.Header.LayoutHash);
	}
	TestEqual(TEXT("Hash mismatches over 100 seeds"), Mismatches, 0);

	const FMapForgeGenerateResult Sample = Run(Compiled, 1, true);
	TestTrue(TEXT("Layout has regions"), Sample.Layout.Regions.Num() > 10);
	TestTrue(TEXT("Layout has a heightfield"), Sample.Layout.HeightField.IsValid());
	TestTrue(TEXT("Layout has an organic boundary"), Sample.Layout.Header.Boundary.Num() >= 16);
	TestEqual(TEXT("First attempt succeeds"), Sample.Attempts, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeLayoutSeedVariationTest, "MapForge.Layout.SeedVariation", UE::MapForge::Tests::TestFlags)
bool FMapForgeLayoutSeedVariationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::Tests;

	TStrongObjectPtr<UMapForgeGraph> Graph = MakeBasicGraph();
	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(Diagnostics);
	if (!TestTrue(TEXT("Basic graph compiles"), Compiled.IsValid()))
	{
		return false;
	}

	TSet<uint64> Hashes;
	constexpr int32 NumSeeds = 100;
	for (int32 Seed = 1; Seed <= NumSeeds; ++Seed)
	{
		const FMapForgeGenerateResult Result = Run(Compiled, Seed, true);
		if (!TestTrue(FString::Printf(TEXT("Seed %d generates"), Seed), Result.IsSuccess()))
		{
			return false;
		}
		Hashes.Add(Result.Layout.Header.LayoutHash);
	}
	TestEqual(TEXT("Distinct hashes for distinct seeds"), Hashes.Num(), NumSeeds);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeLayoutCompilerCycleTest, "MapForge.Layout.Compiler.RejectsCycle", UE::MapForge::Tests::TestFlags)
bool FMapForgeLayoutCompilerCycleTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::Tests;

	TStrongObjectPtr<UMapForgeGraph> Graph = MakeBasicGraph();
	Graph->AddNode(UMapForgeTestNode_PointsPassThrough::StaticClass(), TEXT("LoopA"));
	Graph->AddNode(UMapForgeTestNode_PointsPassThrough::StaticClass(), TEXT("LoopB"));
	Graph->AddLink(TEXT("LoopA"), TEXT("Out"), TEXT("LoopB"), TEXT("In"));
	Graph->AddLink(TEXT("LoopB"), TEXT("Out"), TEXT("LoopA"), TEXT("In"));

	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(Diagnostics);
	TestFalse(TEXT("Graph with a cycle does not compile"), Compiled.IsValid());
	TestTrue(TEXT("Cycle error reported"), ContainsMessage(Diagnostics, TEXT("Cycle detected")));
	TestTrue(TEXT("Cycle error names the nodes"), ContainsMessage(Diagnostics, TEXT("LoopA")) && ContainsMessage(Diagnostics, TEXT("LoopB")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeLayoutCompilerTypeMismatchTest, "MapForge.Layout.Compiler.RejectsPinTypeMismatch", UE::MapForge::Tests::TestFlags)
bool FMapForgeLayoutCompilerTypeMismatchTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::Tests;

	TStrongObjectPtr<UMapForgeGraph> Graph = MakeBasicGraph();
	// Domain -> Points input of a second Voronoi.
	Graph->AddNode(UMapForgeNode_VoronoiRegions::StaticClass(), TEXT("BadVoronoi"));
	Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("BadVoronoi"), TEXT("Points"));
	Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("BadVoronoi"), TEXT("Domain"));

	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(Diagnostics);
	TestFalse(TEXT("Graph with a pin type mismatch does not compile"), Compiled.IsValid());
	const FMapForgeDiagnostic* Mismatch = Diagnostics.FindByPredicate([](const FMapForgeDiagnostic& D)
	{
		return D.Severity == EMapForgeSeverity::Error && D.Message.Contains(TEXT("Pin type mismatch"));
	});
	if (TestNotNull(TEXT("Mismatch error reported"), Mismatch))
	{
		TestTrue(TEXT("Mismatch error names the node"), Mismatch->NodeTitle.Contains(TEXT("BadVoronoi")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeLayoutRetryTest, "MapForge.Layout.Retries", UE::MapForge::Tests::TestFlags)
bool FMapForgeLayoutRetryTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::Tests;

	{
		TStrongObjectPtr<UMapForgeGraph> Graph = MakeBasicGraph(/*bWithPassThrough*/ true, /*FailUntilAttempt*/ 2);
		TArray<FMapForgeDiagnostic> Diagnostics;
		const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(Diagnostics);
		if (!TestTrue(TEXT("Retry graph compiles"), Compiled.IsValid()))
		{
			return false;
		}

		const FMapForgeGenerateResult A = Run(Compiled, 7, true);
		const FMapForgeGenerateResult B = Run(Compiled, 7, false);
		TestTrue(TEXT("Succeeds after retries"), A.IsSuccess());
		TestEqual(TEXT("Three attempts"), A.Attempts, 3);
		TestEqual(TEXT("Header records attempt index 2"), A.Layout.Header.Attempt, 2);
		TestEqual(TEXT("Retried result is deterministic"), A.Layout.Header.LayoutHash, B.Layout.Header.LayoutHash);
	}
	{
		TStrongObjectPtr<UMapForgeGraph> Graph = MakeBasicGraph(true, 100);
		TArray<FMapForgeDiagnostic> Diagnostics;
		const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(Diagnostics);
		const FMapForgeGenerateResult Result = Run(Compiled, 7, true, /*MaxAttempts*/ 4);
		TestTrue(TEXT("Reports failure after max attempts"), Result.Status == EMapForgeGenerateStatus::Failed);
		TestEqual(TEXT("Made max attempts"), Result.Attempts, 4);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeLayoutExampleAssetTest, "MapForge.Layout.ExampleAsset", UE::MapForge::Tests::TestFlags)
bool FMapForgeLayoutExampleAssetTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::Tests;

	const UMapForgeMapType* MapType = LoadObject<UMapForgeMapType>(nullptr, TEXT("/MapForge/Examples/Basic/MFMT_Example_Basic.MFMT_Example_Basic"));
	if (!MapType)
	{
		AddWarning(TEXT("MFMT_Example_Basic not found; run Plugins/MapForge/Scripts/create_example_content.py."));
		return true;
	}
	if (!TestNotNull(TEXT("Example Map Type has a graph"), MapType->Graph.Get()))
	{
		return false;
	}

	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = MapType->Graph->Compile(Diagnostics);
	if (!TestTrue(TEXT("Example graph compiles"), Compiled.IsValid()))
	{
		return false;
	}

	FMapForgeGenerateRequest Request;
	Request.Graph = Compiled;
	Request.Seed = 1;
	Request.MapTypeId = MapType->GetMapTypeId();
	Request.ParameterOverrides = MapType->ParameterOverrides;
	const FMapForgeGenerateResult Default = FMapForgeExecutor::Generate(Request);
	TestTrue(TEXT("Example generates"), Default.IsSuccess());
	TestTrue(TEXT("Example has regions"), Default.Layout.Regions.Num() > 20);
	TestTrue(TEXT("Example has a heightfield"), Default.Layout.HeightField.IsValid());

	// A larger RegionSpacing override must reach the bound Poisson property: fewer regions.
	Request.ParameterOverrides.Add(FMapForgeParameter(TEXT("RegionSpacing"), 8000.0));
	const FMapForgeGenerateResult Sparse = FMapForgeExecutor::Generate(Request);
	TestTrue(TEXT("Override generates"), Sparse.IsSuccess());
	TestTrue(TEXT("RegionSpacing override reduces region count"), Sparse.Layout.Regions.Num() < Default.Layout.Regions.Num());
	TestNotEqual(TEXT("Override changes the hash"), Sparse.Layout.Header.LayoutHash, Default.Layout.Header.LayoutHash);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
