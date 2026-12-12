#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeInspect.h"
#include "Misc/AutomationTest.h"
#include "Nodes/MapForgeNode_Bounds.h"
#include "Nodes/MapForgeNode_LayoutOutput.h"
#include "Nodes/MapForgeNode_PoissonPoints.h"
#include "Nodes/MapForgeNode_VoronoiRegions.h"
#include "Nodes/MapForgeNodes_Points.h"
#include "Nodes/MapForgeNodes_Subgraph.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::SubgraphTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** Subgraph Input (Points) -> Jitter Points -> Subgraph Output (Points). */
	TStrongObjectPtr<UMapForgeGraph> MakeJitterSubgraph()
	{
		TStrongObjectPtr<UMapForgeGraph> Graph(NewObject<UMapForgeGraph>(GetTransientPackage(), TEXT("MFG_Test_JitterSubgraph")));
		UMapForgeNode_SubgraphInput* In = CastChecked<UMapForgeNode_SubgraphInput>(Graph->AddNode(UMapForgeNode_SubgraphInput::StaticClass(), TEXT("In")));
		In->PinName = TEXT("Points");
		In->Type = EMapForgeDataType::Points;
		Graph->AddNode(UMapForgeNode_JitterPoints::StaticClass(), TEXT("Jitter"));
		UMapForgeNode_SubgraphOutput* Out = CastChecked<UMapForgeNode_SubgraphOutput>(Graph->AddNode(UMapForgeNode_SubgraphOutput::StaticClass(), TEXT("Out")));
		Out->PinName = TEXT("Points");
		Out->Type = EMapForgeDataType::Points;
		Graph->AddLink(TEXT("In"), UMapForgeNode_SubgraphInput::OutputPinName, TEXT("Jitter"), TEXT("Points"));
		Graph->AddLink(TEXT("Jitter"), TEXT("Points"), TEXT("Out"), UMapForgeNode_SubgraphOutput::InputPinName);
		return Graph;
	}

	/** Bounds -> Poisson -> SubA -> SubB -> Voronoi -> Layout Output, both Subgraph nodes running the jitter subgraph. */
	TStrongObjectPtr<UMapForgeGraph> MakeOuterGraph(UMapForgeGraph* Subgraph)
	{
		TStrongObjectPtr<UMapForgeGraph> Graph(NewObject<UMapForgeGraph>(GetTransientPackage()));
		UMapForgeNode_Bounds* Bounds = CastChecked<UMapForgeNode_Bounds>(Graph->AddNode(UMapForgeNode_Bounds::StaticClass(), TEXT("Bounds")));
		Bounds->SizeX = 20000.f;
		Bounds->SizeY = 20000.f;
		UMapForgeNode_PoissonPoints* Poisson = CastChecked<UMapForgeNode_PoissonPoints>(Graph->AddNode(UMapForgeNode_PoissonPoints::StaticClass(), TEXT("Poisson")));
		Poisson->MinDistance = 3000.f;
		CastChecked<UMapForgeNode_Subgraph>(Graph->AddNode(UMapForgeNode_Subgraph::StaticClass(), TEXT("SubA")))->Graph = Subgraph;
		CastChecked<UMapForgeNode_Subgraph>(Graph->AddNode(UMapForgeNode_Subgraph::StaticClass(), TEXT("SubB")))->Graph = Subgraph;
		Graph->AddNode(UMapForgeNode_VoronoiRegions::StaticClass(), TEXT("Voronoi"));
		Graph->AddNode(UMapForgeNode_LayoutOutput::StaticClass(), TEXT("Output"));

		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Poisson"), TEXT("Domain"));
		Graph->AddLink(TEXT("Poisson"), TEXT("Points"), TEXT("SubA"), TEXT("Points"));
		Graph->AddLink(TEXT("SubA"), TEXT("Points"), TEXT("SubB"), TEXT("Points"));
		Graph->AddLink(TEXT("SubB"), TEXT("Points"), TEXT("Voronoi"), TEXT("Points"));
		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Voronoi"), TEXT("Domain"));
		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Output"), TEXT("Domain"));
		Graph->AddLink(TEXT("Voronoi"), TEXT("Regions"), TEXT("Output"), TEXT("Regions"));
		return Graph;
	}

	FMapForgeGenerateResult Run(const TSharedPtr<const FMapForgeCompiledGraph>& Compiled, int32 Seed, bool bParallel, bool bCapture = false)
	{
		FMapForgeGenerateRequest Request;
		Request.Graph = Compiled;
		Request.Seed = Seed;
		Request.MapTypeId = TEXT("Test");
		Request.bParallel = bParallel;
		Request.bCaptureInspectShapes = bCapture;
		return FMapForgeExecutor::Generate(Request);
	}

	bool HasError(const TArray<FMapForgeDiagnostic>& Diagnostics, const TCHAR* Text)
	{
		return Diagnostics.ContainsByPredicate([Text](const FMapForgeDiagnostic& D) { return D.Severity == EMapForgeSeverity::Error && D.Message.Contains(Text); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeSubgraphRunTest, "MapForge.Graph.Subgraph.Run", UE::MapForge::SubgraphTests::TestFlags)
bool FMapForgeSubgraphRunTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::SubgraphTests;

	const TStrongObjectPtr<UMapForgeGraph> Inner = MakeJitterSubgraph();
	const TStrongObjectPtr<UMapForgeGraph> Outer = MakeOuterGraph(Inner.Get());

	TArray<FMapForgeDiagnostic> InnerDiagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> InnerCompiled = Inner->Compile(InnerDiagnostics);
	if (!TestTrue(TEXT("Subgraph compiles on its own (subgraph mode)"), InnerCompiled.IsValid()))
	{
		return false;
	}
	TestTrue(TEXT("Compiled as subgraph"), InnerCompiled->bIsSubgraph);
	TestEqual(TEXT("One interface input"), InnerCompiled->SubgraphInputs.Num(), 1);
	TestEqual(TEXT("One interface output"), InnerCompiled->SubgraphOutputs.Num(), 1);

	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Outer->Compile(Diagnostics);
	if (!TestTrue(TEXT("Outer graph compiles"), Compiled.IsValid()))
	{
		UE::MapForge::LogDiagnostics(Diagnostics, TEXT("Subgraph test: "));
		return false;
	}

	// Two uses of one subgraph: different inner GUIDs, so different random streams and element ids.
	const FMapForgeCompiledNode* SubA = Compiled->Nodes.FindByPredicate([](const FMapForgeCompiledNode& N) { return N.Title.StartsWith(TEXT("SubA")); });
	const FMapForgeCompiledNode* SubB = Compiled->Nodes.FindByPredicate([](const FMapForgeCompiledNode& N) { return N.Title.StartsWith(TEXT("SubB")); });
	if (TestTrue(TEXT("Both Subgraph nodes compiled their subgraph"), SubA && SubB && SubA->Subgraph && SubB->Subgraph))
	{
		const TArray<FMapForgeCompiledNode>& A = SubA->Subgraph->Nodes;
		const TArray<FMapForgeCompiledNode>& B = SubB->Subgraph->Nodes;
		bool bAllDiffer = A.Num() == B.Num();
		for (int32 Index = 0; bAllDiffer && Index < A.Num(); ++Index)
		{
			bAllDiffer &= A[Index].Guid != B[Index].Guid;
		}
		TestTrue(TEXT("Inner node GUIDs are salted per Subgraph node"), bAllDiffer);
	}

	const FMapForgeGenerateResult Parallel = Run(Compiled, 7, /*bParallel*/ true);
	const FMapForgeGenerateResult Sequential = Run(Compiled, 7, /*bParallel*/ false);
	if (!TestTrue(TEXT("Graph with subgraphs generates"), Parallel.IsSuccess() && Sequential.IsSuccess()))
	{
		UE::MapForge::LogDiagnostics(Parallel.Diagnostics, TEXT("Subgraph test: "));
		return false;
	}
	TestTrue(TEXT("Regions generated"), Parallel.Layout.Regions.Num() > 0);
	TestEqual(TEXT("Deterministic across parallel/sequential"), Parallel.Layout.Header.LayoutHash, Sequential.Layout.Header.LayoutHash);
	TestEqual(TEXT("Deterministic across runs"), Run(Compiled, 7, true).Layout.Header.LayoutHash, Parallel.Layout.Header.LayoutHash);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeSubgraphRecursionTest, "MapForge.Graph.Subgraph.RejectsRecursion", UE::MapForge::SubgraphTests::TestFlags)
bool FMapForgeSubgraphRecursionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::SubgraphTests;

	// A subgraph that runs itself.
	const TStrongObjectPtr<UMapForgeGraph> Self = MakeJitterSubgraph();
	CastChecked<UMapForgeNode_Subgraph>(Self->AddNode(UMapForgeNode_Subgraph::StaticClass(), TEXT("Self")))->Graph = Self.Get();
	Self->AddLink(TEXT("In"), UMapForgeNode_SubgraphInput::OutputPinName, TEXT("Self"), TEXT("Points"));
	Self->AddLink(TEXT("Self"), TEXT("Points"), TEXT("Jitter"), TEXT("Points"));
	Self->Links.RemoveAt(0); // Drop In -> Jitter: Jitter now reads from Self.

	TArray<FMapForgeDiagnostic> Diagnostics;
	TestFalse(TEXT("Self-recursive subgraph is rejected"), Self->Compile(Diagnostics).IsValid());
	TestTrue(TEXT("Recursion is reported"), HasError(Diagnostics, TEXT("recursion")));

	// A graph used as a subgraph must have Subgraph Outputs.
	const TStrongObjectPtr<UMapForgeGraph> NotASubgraph(NewObject<UMapForgeGraph>(GetTransientPackage()));
	NotASubgraph->AddNode(UMapForgeNode_LayoutOutput::StaticClass(), TEXT("Output"));
	const TStrongObjectPtr<UMapForgeGraph> Outer = MakeOuterGraph(NotASubgraph.Get());
	Diagnostics.Reset();
	TestFalse(TEXT("Subgraph without outputs is rejected"), Outer->Compile(Diagnostics).IsValid());
	TestTrue(TEXT("Missing Subgraph Outputs are reported"), HasError(Diagnostics, TEXT("no Subgraph Output")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeInspectCaptureTest, "MapForge.Graph.InspectCapture", UE::MapForge::SubgraphTests::TestFlags)
bool FMapForgeInspectCaptureTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::SubgraphTests;

	const TStrongObjectPtr<UMapForgeGraph> Inner = MakeJitterSubgraph();
	const TStrongObjectPtr<UMapForgeGraph> Outer = MakeOuterGraph(Inner.Get());
	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Outer->Compile(Diagnostics);
	if (!TestTrue(TEXT("Graph compiles"), Compiled.IsValid()))
	{
		return false;
	}

	const FMapForgeGenerateResult Plain = Run(Compiled, 3, true, /*bCapture*/ false);
	const FMapForgeGenerateResult Captured = Run(Compiled, 3, true, /*bCapture*/ true);
	if (!TestTrue(TEXT("Both runs succeed"), Plain.IsSuccess() && Captured.IsSuccess()))
	{
		return false;
	}
	TestEqual(TEXT("Capturing inspect shapes does not change the layout"), Captured.Layout.Header.LayoutHash, Plain.Layout.Header.LayoutHash);

	const FGuid PoissonGuid = Outer->FindNodeByName(TEXT("Poisson"))->GetNodeGuid();
	const bool bHasPoissonShapes = Captured.DebugShapes.ContainsByPredicate([&PoissonGuid](const FMapForgeDebugShape& S)
	{
		return S.SourceNode == PoissonGuid && S.Category == UE::MapForge::Inspect::ShapeCategory;
	});
	TestTrue(TEXT("Poisson output captured as inspect shapes"), bHasPoissonShapes);
	TestFalse(TEXT("No inspect shapes without capture"), Plain.DebugShapes.ContainsByPredicate([](const FMapForgeDebugShape& S) { return S.Category == UE::MapForge::Inspect::ShapeCategory; }));

	const FMapForgeNodeTiming* PoissonTiming = Captured.NodeTimings.FindByPredicate([&PoissonGuid](const FMapForgeNodeTiming& T) { return T.NodeGuid == PoissonGuid; });
	TestTrue(TEXT("Poisson timing reports its result size"), PoissonTiming && PoissonTiming->ResultSummary.EndsWith(TEXT("points")));
	return true;
}

#endif
