#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Misc/AutomationTest.h"
#include "Nodes/MapForgeNode_Bounds.h"
#include "Nodes/MapForgeNode_LayoutOutput.h"
#include "Nodes/MapForgeNode_PoissonPoints.h"
#include "Nodes/MapForgeNode_VoronoiRegions.h"
#include "Nodes/MapForgeNodes_Cache.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::CacheTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** Bounds -> Save Cached 'Domain'; three Use Cached nodes feed Poisson, Voronoi and the Layout Output. */
	TStrongObjectPtr<UMapForgeGraph> MakeCachedGraph()
	{
		TStrongObjectPtr<UMapForgeGraph> Graph(NewObject<UMapForgeGraph>(GetTransientPackage()));
		UMapForgeNode_Bounds* Bounds = CastChecked<UMapForgeNode_Bounds>(Graph->AddNode(UMapForgeNode_Bounds::StaticClass(), TEXT("Bounds")));
		Bounds->SizeX = 20000.f;
		Bounds->SizeY = 20000.f;
		CastChecked<UMapForgeNode_PoissonPoints>(Graph->AddNode(UMapForgeNode_PoissonPoints::StaticClass(), TEXT("Poisson")))->MinDistance = 3000.f;
		Graph->AddNode(UMapForgeNode_VoronoiRegions::StaticClass(), TEXT("Voronoi"));
		Graph->AddNode(UMapForgeNode_LayoutOutput::StaticClass(), TEXT("Output"));

		UMapForgeNode_SaveCached* Save = CastChecked<UMapForgeNode_SaveCached>(Graph->AddNode(UMapForgeNode_SaveCached::StaticClass(), TEXT("SaveDomain")));
		Save->CacheName = TEXT("Domain");
		Save->Type = EMapForgeDataType::Domain;
		for (const TCHAR* Name : { TEXT("Use1"), TEXT("Use2"), TEXT("Use3") })
		{
			UMapForgeNode_UseCached* Use = CastChecked<UMapForgeNode_UseCached>(Graph->AddNode(UMapForgeNode_UseCached::StaticClass(), Name));
			Use->CacheName = TEXT("Domain");
			Use->Type = EMapForgeDataType::Domain;
		}

		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("SaveDomain"), UMapForgeNode_SaveCached::InputPinName);
		Graph->AddLink(TEXT("Use1"), UMapForgeNode_UseCached::OutputPinName, TEXT("Poisson"), TEXT("Domain"));
		Graph->AddLink(TEXT("Poisson"), TEXT("Points"), TEXT("Voronoi"), TEXT("Points"));
		Graph->AddLink(TEXT("Use2"), UMapForgeNode_UseCached::OutputPinName, TEXT("Voronoi"), TEXT("Domain"));
		Graph->AddLink(TEXT("Use3"), UMapForgeNode_UseCached::OutputPinName, TEXT("Output"), TEXT("Domain"));
		Graph->AddLink(TEXT("Voronoi"), TEXT("Regions"), TEXT("Output"), TEXT("Regions"));
		return Graph;
	}

	bool HasDiagnostic(const TArray<FMapForgeDiagnostic>& Diagnostics, EMapForgeSeverity Severity, const TCHAR* Text)
	{
		return Diagnostics.ContainsByPredicate([Severity, Text](const FMapForgeDiagnostic& D) { return D.Severity == Severity && D.Message.Contains(Text); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCacheMatchesDirectLinksTest, "MapForge.Graph.Cache.MatchesDirectLinks", UE::MapForge::CacheTests::TestFlags)
bool FMapForgeCacheMatchesDirectLinksTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::CacheTests;

	const TStrongObjectPtr<UMapForgeGraph> Cached = MakeCachedGraph();

	// The same graph (same node GUIDs) with the links drawn directly and no cache nodes.
	const TStrongObjectPtr<UMapForgeGraph> Direct(DuplicateObject<UMapForgeGraph>(Cached.Get(), GetTransientPackage()));
	Direct->Nodes.RemoveAll([](const UMapForgeNode* Node) { return Node->IsA<UMapForgeNode_SaveCached>() || Node->IsA<UMapForgeNode_UseCached>(); });
	Direct->Links.Reset();
	Direct->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Poisson"), TEXT("Domain"));
	Direct->AddLink(TEXT("Poisson"), TEXT("Points"), TEXT("Voronoi"), TEXT("Points"));
	Direct->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Voronoi"), TEXT("Domain"));
	Direct->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Output"), TEXT("Domain"));
	Direct->AddLink(TEXT("Voronoi"), TEXT("Regions"), TEXT("Output"), TEXT("Regions"));

	TArray<FMapForgeDiagnostic> CachedDiagnostics;
	TArray<FMapForgeDiagnostic> DirectDiagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> CachedCompiled = Cached->Compile(CachedDiagnostics);
	const TSharedPtr<const FMapForgeCompiledGraph> DirectCompiled = Direct->Compile(DirectDiagnostics);
	if (!TestTrue(TEXT("Both graphs compile"), CachedCompiled.IsValid() && DirectCompiled.IsValid()))
	{
		UE::MapForge::LogDiagnostics(CachedDiagnostics, TEXT("Cache test: "));
		return false;
	}
	TestFalse(TEXT("No warnings with every cache used"), CachedDiagnostics.ContainsByPredicate([](const FMapForgeDiagnostic& D) { return D.Severity != EMapForgeSeverity::Info; }));
	TestEqual(TEXT("Cache nodes leave the compile"), CachedCompiled->Nodes.Num(), DirectCompiled->Nodes.Num());
	TestEqual(TEXT("Same graph version as direct links"), CachedCompiled->GraphVersion, DirectCompiled->GraphVersion);

	FMapForgeGenerateRequest Request;
	Request.Graph = CachedCompiled;
	Request.Seed = 11;
	Request.MapTypeId = TEXT("Test");
	const FMapForgeGenerateResult Result = FMapForgeExecutor::Generate(Request);
	if (!TestTrue(TEXT("Cached graph generates"), Result.IsSuccess()))
	{
		UE::MapForge::LogDiagnostics(Result.Diagnostics, TEXT("Cache test: "));
		return false;
	}
	Request.Graph = DirectCompiled;
	TestEqual(TEXT("Same layout as direct links"), Result.Layout.Header.LayoutHash, FMapForgeExecutor::Generate(Request).Layout.Header.LayoutHash);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCacheErrorsTest, "MapForge.Graph.Cache.Errors", UE::MapForge::CacheTests::TestFlags)
bool FMapForgeCacheErrorsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::CacheTests;

	{
		const TStrongObjectPtr<UMapForgeGraph> Graph = MakeCachedGraph();
		CastChecked<UMapForgeNode_UseCached>(Graph->FindNodeByName(TEXT("Use2")))->CacheName = TEXT("Missing");
		TArray<FMapForgeDiagnostic> Diagnostics;
		TestFalse(TEXT("Unknown cache name fails"), Graph->Compile(Diagnostics).IsValid());
		TestTrue(TEXT("Unknown cache name is reported"), HasDiagnostic(Diagnostics, EMapForgeSeverity::Error, TEXT("No Save Cached node is named 'Missing'")));
	}
	{
		const TStrongObjectPtr<UMapForgeGraph> Graph = MakeCachedGraph();
		UMapForgeNode_SaveCached* Second = CastChecked<UMapForgeNode_SaveCached>(Graph->AddNode(UMapForgeNode_SaveCached::StaticClass(), TEXT("SaveAgain")));
		Second->CacheName = TEXT("Domain");
		Second->Type = EMapForgeDataType::Domain;
		TArray<FMapForgeDiagnostic> Diagnostics;
		TestFalse(TEXT("Duplicate cache name fails"), Graph->Compile(Diagnostics).IsValid());
		TestTrue(TEXT("Duplicate cache name is reported"), HasDiagnostic(Diagnostics, EMapForgeSeverity::Error, TEXT("Cache names must be unique")));
	}
	{
		const TStrongObjectPtr<UMapForgeGraph> Graph = MakeCachedGraph();
		Graph->Links.RemoveAll([](const FMapForgeGraphLink& Link) { return Link.ToPin == UMapForgeNode_SaveCached::InputPinName; });
		TArray<FMapForgeDiagnostic> Diagnostics;
		TestFalse(TEXT("Unconnected used cache fails"), Graph->Compile(Diagnostics).IsValid());
		TestTrue(TEXT("Unconnected used cache is reported"), HasDiagnostic(Diagnostics, EMapForgeSeverity::Error, TEXT("nothing is connected")));
	}
	{
		const TStrongObjectPtr<UMapForgeGraph> Graph = MakeCachedGraph();
		UMapForgeNode_SaveCached* Unused = CastChecked<UMapForgeNode_SaveCached>(Graph->AddNode(UMapForgeNode_SaveCached::StaticClass(), TEXT("SaveUnused")));
		Unused->CacheName = TEXT("Unused");
		TArray<FMapForgeDiagnostic> Diagnostics;
		TestTrue(TEXT("Unused cache still compiles"), Graph->Compile(Diagnostics).IsValid());
		TestTrue(TEXT("Unused cache warns"), HasDiagnostic(Diagnostics, EMapForgeSeverity::Warning, TEXT("No Use Cached node reads this cache")));
	}
	return true;
}

#endif
