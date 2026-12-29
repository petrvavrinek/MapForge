#include "Examples/MapForgeExampleLibrary.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeMapType.h"
#include "Nodes/MapForgeNodes_Paths.h"
#include "Nodes/MapForgeNodes_Regions.h"
#include "Nodes/MapForgeNodes_Subgraph.h"
#include "Nodes/MapForgeNodes_Topology.h"
#include "Misc/AutomationTest.h"
#include "Tests/MapForgeTestValues.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgePathfinding.h"
#include "Util/MapForgeRaster.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::ForestTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	TSharedPtr<const FMapForgeCompiledGraph> CompileForest(FAutomationTestBase& Test, TStrongObjectPtr<UMapForgeGraph>& OutGraph)
	{
		OutGraph = TStrongObjectPtr<UMapForgeGraph>(NewObject<UMapForgeGraph>(GetTransientPackage()));
		if (!Test.TestTrue(TEXT("Forest graph builds"), UMapForgeExampleLibrary::BuildForestExampleGraph(OutGraph.Get())))
		{
			return nullptr;
		}
		TArray<FMapForgeDiagnostic> Diagnostics;
		TSharedPtr<const FMapForgeCompiledGraph> Compiled = OutGraph->Compile(Diagnostics);
		for (const FMapForgeDiagnostic& D : Diagnostics)
		{
			if (D.Severity != EMapForgeSeverity::Info)
			{
				Test.AddInfo(D.ToString());
			}
		}
		Test.TestTrue(TEXT("Forest graph compiles"), Compiled.IsValid());
		Test.TestFalse(TEXT("Forest graph compiles without warnings"), Diagnostics.ContainsByPredicate([](const FMapForgeDiagnostic& D) { return D.Severity != EMapForgeSeverity::Info; }));
		return Compiled;
	}

	FMapForgeGenerateResult RunForest(const TSharedPtr<const FMapForgeCompiledGraph>& Compiled, int32 Seed, bool bParallel, double MapSize)
	{
		FMapForgeGenerateRequest Request;
		Request.Graph = Tests::WithValues(Compiled, { { TEXT("MapSize"), MapSize } });
		Request.Seed = Seed;
		Request.MapTypeId = TEXT("ForestTest");
		Request.bParallel = bParallel;
		Request.MaxAttempts = 8;
		return FMapForgeExecutor::Generate(Request);
	}

	/** Content checks for a successful forest layout. Returns a description of the first problem, or empty. */
	FString CheckForestContent(const FMapLayout& L)
	{
		using namespace UE::MapForge;
		const FMapPortal* Entry = NodeUtil::FindPortal(L.Portals, TEXT("Entry"));
		if (!Entry || !NodeUtil::FindPortal(L.Portals, TEXT("MainExit")))
		{
			return TEXT("missing Entry or MainExit portal");
		}
		if (L.POIs.Num() < 3) { return TEXT("fewer than 3 POIs"); }
		const int32 Roads = L.Paths.FilterByPredicate([](const FMapPath& P) { return P.Type == MapForgeTags::Path_Road; }).Num();
		const int32 Rivers = L.Paths.FilterByPredicate([](const FMapPath& P) { return P.Type == MapForgeTags::Path_River; }).Num();
		if (Roads == 0) { return TEXT("no road"); }
		if (Rivers == 0) { return TEXT("no river"); }
		const FVector2D EntryPos = NodeUtil::Pos2D(Entry->Transform);
		int32 Camps = 0;
		for (const FMapAnchor& A : L.Anchors)
		{
			if (A.Tag == MapForgeTags::Anchor_EnemyCamp)
			{
				++Camps;
				if (FVector2D::Distance(NodeUtil::Pos2D(A.Transform), EntryPos) < 8000.0)
				{
					return TEXT("enemy camp anchor within 80 m of the entry");
				}
			}
		}
		if (Camps < 4) { return TEXT("fewer than 4 enemy camp anchors"); }
		if (!L.Anchors.ContainsByPredicate([](const FMapAnchor& A) { return A.Tag == MapForgeTags::Anchor_PlayerStart; })) { return TEXT("no player start"); }
		for (const TCHAR* Mask : { TEXT("Slope"), TEXT("RoadDistance"), TEXT("Exclusion"), TEXT("ForestDensity"), TEXT("Reachable") })
		{
			if (!L.FindMask(Mask)) { return FString::Printf(TEXT("missing mask %s"), Mask); }
		}
		return FString();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeForestDeterminismTest, "MapForge.Layout.Forest.Determinism", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeForestDeterminismTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::ForestTests;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = CompileForest(*this, Graph);
	if (!Compiled)
	{
		return false;
	}

	// 600 m keeps 200 generations affordable; the 1 km default is covered by the performance test.
	constexpr double MapSize = 60000.0;
	constexpr int32 NumSeeds = 100;
	int32 Histogram[9] = {};
	int32 NumFailed = 0;
	int32 Mismatches = 0;
	TMap<FString, int32> FailReasons;
	TSet<uint64> Hashes;
	double TotalMs = 0.0;

	for (int32 Seed = 1; Seed <= NumSeeds; ++Seed)
	{
		const FMapForgeGenerateResult A = RunForest(Compiled, Seed, /*bParallel*/ true, MapSize);
		const FMapForgeGenerateResult B = RunForest(Compiled, Seed, /*bParallel*/ false, MapSize);
		TotalMs += A.TotalMilliseconds;

		// Either success within 8 attempts, or a clean validation failure. Never an error.
		if (A.Status != EMapForgeGenerateStatus::Success && A.Status != EMapForgeGenerateStatus::Failed)
		{
			AddError(FString::Printf(TEXT("Seed %d: status %s."), Seed, UE::MapForge::GenerateStatusToString(A.Status)));
			for (const FMapForgeDiagnostic& D : A.Diagnostics) { if (D.Severity == EMapForgeSeverity::Error) { AddError(D.ToString()); } }
			continue;
		}
		TestEqual(FString::Printf(TEXT("Seed %d: same status parallel/serial"), Seed), int32(A.Status), int32(B.Status));
		TestEqual(FString::Printf(TEXT("Seed %d: same attempts parallel/serial"), Seed), A.Attempts, B.Attempts);
		TestTrue(FString::Printf(TEXT("Seed %d: at most 8 attempts"), Seed), A.Attempts >= 1 && A.Attempts <= 8);

		// Which validation node made each attempt fail (for the retry statistics).
		for (const FMapForgeDiagnostic& D : A.Diagnostics)
		{
			if (D.Severity == EMapForgeSeverity::Warning && D.Attempt != INDEX_NONE && D.Attempt < A.Attempts - (A.IsSuccess() ? 1 : 0))
			{
				FailReasons.FindOrAdd(D.NodeTitle)++;
			}
		}

		if (A.Status == EMapForgeGenerateStatus::Failed)
		{
			++NumFailed;
			TestEqual(TEXT("Failure uses all attempts"), A.Attempts, 8);
			TestTrue(TEXT("Failure is reported"), A.Diagnostics.ContainsByPredicate([](const FMapForgeDiagnostic& D)
			{
				return D.Severity == EMapForgeSeverity::Error && D.Message.Contains(TEXT("failed validation"));
			}));
			continue;
		}

		++Histogram[A.Attempts];
		Hashes.Add(A.Layout.Header.LayoutHash);
		if (A.Layout.Header.LayoutHash != B.Layout.Header.LayoutHash)
		{
			++Mismatches;
			AddError(FString::Printf(TEXT("Seed %d: hash %s != %s"), Seed,
				*UE::MapForge::LayoutHashToString(A.Layout.Header.LayoutHash), *UE::MapForge::LayoutHashToString(B.Layout.Header.LayoutHash)));
		}
		TestEqual(TEXT("Stored hash matches recomputation"), UE::MapForge::ComputeLayoutHash(A.Layout), A.Layout.Header.LayoutHash);
		const FString Problem = CheckForestContent(A.Layout);
		if (!Problem.IsEmpty())
		{
			AddError(FString::Printf(TEXT("Seed %d: %s"), Seed, *Problem));
		}
	}

	const int32 NumOk = NumSeeds - NumFailed;
	TestEqual(TEXT("Hash mismatches over 100 seeds"), Mismatches, 0);
	TestEqual(TEXT("Distinct hashes for distinct seeds"), Hashes.Num(), NumOk);
	TestTrue(TEXT("At least 95% of seeds pass validation"), NumOk >= 95);

	int32 TotalAttempts = 0;
	FString Hist;
	for (int32 I = 1; I <= 8; ++I)
	{
		TotalAttempts += I * Histogram[I];
		Hist += FString::Printf(TEXT(" %d:%d"), I, Histogram[I]);
	}
	AddInfo(FString::Printf(TEXT("Forest retry stats (%d seeds, %.0f m): %d passed, %d failed after 8 attempts. Attempts histogram%s. Mean attempts %.2f, mean time %.1f ms."),
		NumSeeds, MapSize / 100.0, NumOk, NumFailed, *Hist, NumOk > 0 ? double(TotalAttempts) / NumOk : 0.0, TotalMs / NumSeeds));
	FailReasons.ValueSort([](int32 A, int32 B) { return A > B; });
	for (const TPair<FString, int32>& R : FailReasons)
	{
		AddInfo(FString::Printf(TEXT("  Failed attempts caused by %s: %d"), *R.Key, R.Value));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeForestPerformanceTest, "MapForge.Layout.Forest.Performance", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeForestPerformanceTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::ForestTests;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = CompileForest(*this, Graph);
	if (!Compiled)
	{
		return false;
	}

	// 1 km map, first attempts only (the per-node timing of one graph run).
	constexpr int32 NumSeeds = 10;
	TArray<FString> Titles;
	TArray<double> Sum;
	TArray<double> Peak;
	double TotalFirst = 0.0;
	int32 NumFirst = 0;
	double TotalAll = 0.0;
	int32 NumSuccess = 0;
	RunForest(Compiled, 999, true, 100000.0); // Warm-up.
	for (int32 Seed = 1; Seed <= NumSeeds; ++Seed)
	{
		const FMapForgeGenerateResult R = RunForest(Compiled, Seed, true, 100000.0);
		NumSuccess += R.IsSuccess() ? 1 : 0;
		TotalAll += R.TotalMilliseconds;
		if (R.Attempts != 1)
		{
			continue;
		}
		++NumFirst;
		TotalFirst += R.TotalMilliseconds;
		for (const FMapForgeNodeTiming& T : R.NodeTimings)
		{
			int32 Index = Titles.Find(T.NodeTitle);
			if (Index == INDEX_NONE)
			{
				Index = Titles.Add(T.NodeTitle);
				Sum.Add(0.0);
				Peak.Add(0.0);
			}
			Sum[Index] += T.Milliseconds;
			Peak[Index] = FMath::Max(Peak[Index], T.Milliseconds);
		}
	}

	TestTrue(TEXT("Most 1 km seeds succeed"), NumSuccess >= NumSeeds - 1);
	if (NumFirst == 0)
	{
		AddWarning(TEXT("No seed succeeded on its first attempt; no per-node timings."));
		return true;
	}
	AddInfo(FString::Printf(TEXT("1 km forest: mean %.1f ms per single-attempt generation (%d seeds), mean %.1f ms including retries (%d seeds)."),
		TotalFirst / NumFirst, NumFirst, TotalAll / NumSeeds, NumSeeds));
	for (int32 I = 0; I < Titles.Num(); ++I)
	{
		const double Mean = Sum[I] / NumFirst;
		AddInfo(FString::Printf(TEXT("  %-45s mean %7.1f ms  peak %7.1f ms%s"), *Titles[I], Mean, Peak[I], Mean > 200.0 ? TEXT("  <-- over 200 ms") : TEXT("")));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeForestExampleAssetTest, "MapForge.Layout.Forest.ExampleAsset", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeForestExampleAssetTest::RunTest(const FString& Parameters)
{
	const UMapForgeMapType* MapType = LoadObject<UMapForgeMapType>(nullptr, TEXT("/MapForge/Examples/Forest/MFMT_Example_Forest.MFMT_Example_Forest"));
	if (!MapType)
	{
		AddWarning(TEXT("MFMT_Example_Forest not found; run Plugins/MapForge/Scripts/create_example_content.py."));
		return true;
	}
	if (!TestNotNull(TEXT("Forest Map Type has a graph"), MapType->Graph.Get()))
	{
		return false;
	}
	TArray<FMapForgeDiagnostic> Diagnostics;
	FMapForgeGenerateRequest Request;
	Request.Graph = MapType->Compile(Diagnostics);
	if (!TestTrue(TEXT("Forest asset compiles"), Request.Graph.IsValid()))
	{
		return false;
	}
	Request.Seed = 1;
	Request.MapTypeId = MapType->GetMapTypeId();
	Request.MaxAttempts = MapType->MaxAttempts;
	const FMapForgeGenerateResult Result = FMapForgeExecutor::Generate(Request);
	TestTrue(TEXT("Forest asset generates"), Result.IsSuccess());
	if (Result.IsSuccess())
	{
		const FString Problem = UE::MapForge::ForestTests::CheckForestContent(Result.Layout);
		TestTrue(FString::Printf(TEXT("Forest asset content ok (%s)"), *Problem), Problem.IsEmpty());
	}
	return true;
}

// Unit tests

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeAStarTest, "MapForge.Util.AStar", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeAStarTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::Pathfinding;

	constexpr int32 W = 20;
	constexpr int32 H = 12;
	TArray<float> Cost;
	Cost.Init(1.f, W * H);
	TArray<FIntPoint> Path;
	double PathCost = 0.0;

	// Straight line on uniform cost: optimal length, endpoints included.
	TestTrue(TEXT("Uniform: finds a path"), FindPath(W, H, Cost, FIntPoint(0, 5), FIntPoint(19, 5), Path, FAStarSettings(), &PathCost));
	TestEqual(TEXT("Uniform: 20 cells"), Path.Num(), 20);
	TestEqual(TEXT("Uniform: cost 19"), PathCost, 19.0, 1e-6);
	TestEqual(TEXT("Uniform: starts at start"), Path[0], FIntPoint(0, 5));
	TestEqual(TEXT("Uniform: ends at goal"), Path.Last(), FIntPoint(19, 5));

	// Diagonal: octile cost.
	TestTrue(TEXT("Diagonal: finds a path"), FindPath(W, H, Cost, FIntPoint(0, 0), FIntPoint(10, 10), Path, FAStarSettings(), &PathCost));
	TestEqual(TEXT("Diagonal: cost 10*sqrt2"), PathCost, 10.0 * UE_DOUBLE_SQRT_2, 1e-6);

	// Wall with a gap at the top: must detour through it, never through a blocked cell.
	for (int32 Y = 1; Y < H; ++Y) { Cost[Y * W + 10] = -1.f; }
	TestTrue(TEXT("Wall: finds the gap"), FindPath(W, H, Cost, FIntPoint(2, 10), FIntPoint(18, 10), Path));
	TestTrue(TEXT("Wall: passes the gap"), Path.Contains(FIntPoint(10, 0)));
	TestFalse(TEXT("Wall: no blocked cell"), Path.ContainsByPredicate([&](const FIntPoint& P) { return Cost[P.Y * W + P.X] < 0.f; }));
	for (int32 I = 1; I < Path.Num(); ++I)
	{
		const FIntPoint D = Path[I] - Path[I - 1];
		TestTrue(TEXT("Wall: steps are 8-neighbours"), FMath::Abs(D.X) <= 1 && FMath::Abs(D.Y) <= 1 && D != FIntPoint::ZeroValue);
	}

	// Closing the gap: unreachable.
	Cost[10] = -1.f;
	TestFalse(TEXT("Closed wall: no path"), FindPath(W, H, Cost, FIntPoint(2, 10), FIntPoint(18, 10), Path));
	TestEqual(TEXT("Closed wall: empty path"), Path.Num(), 0);

	// No corner cutting through two diagonal blocks.
	TArray<float> Corner;
	Corner.Init(1.f, 3 * 3);
	Corner[1 * 3 + 0] = -1.f; // (0,1)
	Corner[0 * 3 + 1] = -1.f; // (1,0)
	TestFalse(TEXT("Corner: no diagonal squeeze between two blocked cells"), FindPath(3, 3, Corner, FIntPoint(0, 0), FIntPoint(2, 2), Path));

	// Cheap corridor is preferred over the shorter expensive straight line.
	TArray<float> Field;
	Field.Init(10.f, W * H);
	for (int32 X = 0; X < W; ++X) { Field[0 * W + X] = 1.f; }
	for (int32 Y = 0; Y < H; ++Y) { Field[Y * W + 0] = 1.f; Field[Y * W + W - 1] = 1.f; }
	TestTrue(TEXT("Corridor: finds a path"), FindPath(W, H, Field, FIntPoint(0, 6), FIntPoint(19, 6), Path, FAStarSettings(), &PathCost));
	TestTrue(TEXT("Corridor: uses the cheap row"), Path.Contains(FIntPoint(10, 0)));

	// Deterministic on ties.
	TArray<FIntPoint> Path2;
	FindPath(W, H, Field, FIntPoint(0, 6), FIntPoint(19, 6), Path2);
	TestTrue(TEXT("Deterministic"), Path == Path2);

	// Invalid input.
	TestFalse(TEXT("Start out of the grid"), FindPath(W, H, Field, FIntPoint(-1, 0), FIntPoint(3, 3), Path));
	TestFalse(TEXT("Wrong cost size"), FindPath(W, H + 1, Field, FIntPoint(0, 0), FIntPoint(3, 3), Path));
	TestTrue(TEXT("Start == goal"), FindPath(W, H, Field, FIntPoint(4, 4), FIntPoint(4, 4), Path) && Path.Num() == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeVoronoiTest, "MapForge.Util.Voronoi", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeVoronoiTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::Geometry;

	const FBox2D Bounds(FVector2D(-1000.0, -500.0), FVector2D(1000.0, 500.0));
	const double BoundsArea = Bounds.GetArea();
	TArray<TArray<FVector2D>> Cells;

	auto CheckTiling = [&](const TCHAR* Name, const TArray<FVector2D>& Sites)
	{
		ComputeVoronoiCells(Sites, Bounds, Cells);
		double Area = 0.0;
		for (int32 I = 0; I < Sites.Num(); ++I)
		{
			TestTrue(FString::Printf(TEXT("%s: cell %d is a polygon"), Name, I), Cells[I].Num() >= 3);
			TestTrue(FString::Printf(TEXT("%s: cell %d is counter-clockwise"), Name, I), SignedArea(Cells[I]) > 0.0);
			TestTrue(FString::Printf(TEXT("%s: site %d inside its cell"), Name, I), IsPointInPolygon(Cells[I], Sites[I]) || DistanceToPolyline(Cells[I], Sites[I], true) < 1e-3);
			Area += SignedArea(Cells[I]);
		}
		TestEqual(FString::Printf(TEXT("%s: cells tile the bounds"), Name), Area, BoundsArea, BoundsArea * 1e-6);
	};

	// Two sites: two halves split at x = 0.
	CheckTiling(TEXT("Two sites"), { FVector2D(-500.0, 0.0), FVector2D(500.0, 0.0) });
	TestEqual(TEXT("Two sites: half area"), SignedArea(Cells[0]), BoundsArea * 0.5, 1e-3);

	// Collinear sites: vertical strips.
	CheckTiling(TEXT("Collinear"), { FVector2D(-800.0, 0.0), FVector2D(-300.0, 0.0), FVector2D(100.0, 0.0), FVector2D(900.0, 0.0) });

	// Sites on the bounds edge and in the corners.
	CheckTiling(TEXT("On edges"), { Bounds.Min, Bounds.Max, FVector2D(-1000.0, 500.0), FVector2D(1000.0, -500.0), FVector2D(0.0, -500.0) });

	// Cocircular sites (degenerate Voronoi vertex at the centre).
	CheckTiling(TEXT("Cocircular"), { FVector2D(300.0, 0.0), FVector2D(0.0, 300.0), FVector2D(-300.0, 0.0), FVector2D(0.0, -300.0) });

	// Single site: the whole bounds.
	ComputeVoronoiCells(TArray<FVector2D>({ FVector2D(10.0, 10.0) }), Bounds, Cells);
	TestEqual(TEXT("Single site: whole bounds"), SignedArea(Cells[0]), BoundsArea, 1e-3);

	// Coincident sites share one cell (documented; the Voronoi node removes duplicates).
	ComputeVoronoiCells(TArray<FVector2D>({ FVector2D(-500.0, 0.0), FVector2D(-500.0, 0.0), FVector2D(500.0, 0.0) }), Bounds, Cells);
	TestEqual(TEXT("Coincident: identical cells"), SignedArea(Cells[0]), SignedArea(Cells[1]), 1e-6);

	// Adjacency and merging on a 3x1 strip tiling.
	ComputeVoronoiCells(TArray<FVector2D>({ FVector2D(-700.0, 0.0), FVector2D(0.0, 0.0), FVector2D(700.0, 0.0) }), Bounds, Cells);
	const TArray<TArray<int32>> Adjacency = ComputeEdgeAdjacency(Cells);
	TestTrue(TEXT("Adjacency: 0-1"), Adjacency[0] == TArray<int32>({ 1 }));
	TestTrue(TEXT("Adjacency: 1-0,2"), Adjacency[1] == TArray<int32>({ 0, 2 }));
	TArray<FVector2D> Merged;
	TestTrue(TEXT("Merge adjacent"), MergeAdjacentPolygons(TArray<const TArray<FVector2D>*>({ &Cells[0], &Cells[1] }), 1.0, Merged));
	TestEqual(TEXT("Merged area"), SignedArea(Merged), SignedArea(Cells[0]) + SignedArea(Cells[1]), 1e-3);
	TestFalse(TEXT("Merging non-adjacent cells fails"), MergeAdjacentPolygons(TArray<const TArray<FVector2D>*>({ &Cells[0], &Cells[2] }), 1.0, Merged));

	// A ring of 8 cells around a centre cell has a hole: merge refuses.
	TArray<FVector2D> Grid9;
	for (int32 Y = -1; Y <= 1; ++Y) { for (int32 X = -1; X <= 1; ++X) { Grid9.Add(FVector2D(X * 600.0, Y * 300.0)); } }
	ComputeVoronoiCells(Grid9, Bounds, Cells);
	TArray<const TArray<FVector2D>*> Ring;
	for (int32 I = 0; I < 9; ++I) { if (I != 4) { Ring.Add(&Cells[I]); } }
	TestFalse(TEXT("Merging a ring fails (hole)"), MergeAdjacentPolygons(Ring, 1.0, Merged));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeDistanceTransformTest, "MapForge.Util.DistanceTransform", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeDistanceTransformTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;

	FMapForgeGrid Grid;
	Grid.CellSize = 100.0;
	Grid.SizeX = 31;
	Grid.SizeY = 17;
	TArray<uint8> Seeds;
	Seeds.SetNumZeroed(Grid.Num());
	Seeds[Grid.Index(5, 5)] = 1;
	Seeds[Grid.Index(25, 12)] = 1;
	const TArray<float> D = Raster::DistanceTransform(Grid, Seeds);
	bool bExact = true;
	for (int32 Y = 0; Y < Grid.SizeY; ++Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const double Expected = FMath::Min(FVector2D::Distance(FVector2D(X, Y), FVector2D(5, 5)), FVector2D::Distance(FVector2D(X, Y), FVector2D(25, 12))) * 100.0;
			bExact &= FMath::IsNearlyEqual(double(D[Grid.Index(X, Y)]), Expected, 0.01);
		}
	}
	TestTrue(TEXT("Exact Euclidean distances"), bExact);

	TArray<uint8> Empty;
	Empty.SetNumZeroed(Grid.Num());
	TestTrue(TEXT("No seeds: far"), Raster::DistanceTransform(Grid, Empty)[0] > 1e9f);

	// Scanline fill agrees with the point-in-polygon test.
	const TArray<FVector2D> Poly = { FVector2D(120.0, 80.0), FVector2D(2600.0, 300.0), FVector2D(1500.0, 1500.0), FVector2D(300.0, 1100.0) };
	TArray<uint8> Fill;
	Fill.SetNumZeroed(Grid.Num());
	Raster::FillPolygon(Grid, Poly, Fill);
	int32 Disagree = 0;
	for (int32 I = 0; I < Grid.Num(); ++I)
	{
		Disagree += (Fill[I] != 0) != Geometry::IsPointInPolygon(Poly, Grid.Position(I)) ? 1 : 0;
	}
	TestEqual(TEXT("Scanline fill matches IsPointInPolygon"), Disagree, 0);
	return true;
}

// Node positions and comment boxes exist only in the editor.
#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeForestGraphLayoutTest, "MapForge.Layout.Forest.EditorLayout", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeForestGraphLayoutTest::RunTest(const FString& Parameters)
{
	const TStrongObjectPtr<UMapForgeGraph> Laid(NewObject<UMapForgeGraph>(GetTransientPackage()));
	const TStrongObjectPtr<UMapForgeGraph> Plain(NewObject<UMapForgeGraph>(GetTransientPackage()));
	if (!TestTrue(TEXT("Laid-out graph builds"), UMapForgeExampleLibrary::BuildForestExampleGraph(Laid.Get(), true))
		|| !TestTrue(TEXT("Plain graph builds"), UMapForgeExampleLibrary::BuildForestExampleGraph(Plain.Get(), false)))
	{
		return false;
	}

	// Through the reroutes, every consumer reads the same source pins in the same order as the plain graph.
	auto Describe = [](const UMapForgeGraph& Graph)
	{
		TArray<FString> Out;
		for (const FMapForgeGraphLink& Link : Graph.Links)
		{
			const UMapForgeNode* To = Graph.FindNodeByGuid(Link.ToNode);
			if (!To || To->IsA<UMapForgeNode_Reroute>())
			{
				continue;
			}
			FGuid From = Link.FromNode;
			FName FromPin = Link.FromPin;
			for (int32 Hop = 0; Hop < 64; ++Hop)
			{
				const UMapForgeNode* Node = Graph.FindNodeByGuid(From);
				if (!Node || !Node->IsA<UMapForgeNode_Reroute>())
				{
					break;
				}
				const FMapForgeGraphLink* In = Graph.Links.FindByPredicate([&From](const FMapForgeGraphLink& L) { return L.ToNode == From; });
				From = In ? In->FromNode : FGuid();
				FromPin = In ? In->FromPin : NAME_None;
			}
			const UMapForgeNode* Source = Graph.FindNodeByGuid(From);
			Out.Add(FString::Printf(TEXT("%s.%s -> %s.%s"), Source ? *Source->GetNodeName().ToString() : TEXT("?"), *FromPin.ToString(), *To->GetNodeName().ToString(), *Link.ToPin.ToString()));
		}
		return Out;
	};
	const TArray<FString> LaidLinks = Describe(*Laid);
	const TArray<FString> PlainLinks = Describe(*Plain);
	TestTrue(TEXT("Same data flow as without reroutes (sources and link order)"), LaidLinks == PlainLinks);
	TestTrue(TEXT("Long links use reroutes"), Laid->Nodes.Num() > Plain->Nodes.Num());
	TArray<FMapForgeDiagnostic> Diagnostics;
	TestTrue(TEXT("Laid-out graph compiles"), Laid->Compile(Diagnostics).IsValid());
	TestFalse(TEXT("... without warnings"), Diagnostics.ContainsByPredicate([](const FMapForgeDiagnostic& D) { return D.Severity != EMapForgeSeverity::Info; }));

	// Every reroute has one input and feeds something; nodes are placed and do not overlap.
	TArray<FBox2D> Boxes;
	TArray<FString> Names;
	int32 BadReroutes = 0;
	for (const UMapForgeNode* Node : Laid->Nodes)
	{
		const FIntPoint P = Node->GetEditorPosition();
		FVector2D Size(24.0, 24.0);
		if (Node->IsA<UMapForgeNode_Reroute>())
		{
			const int32 Ins = Laid->Links.FilterByPredicate([Node](const FMapForgeGraphLink& L) { return L.ToNode == Node->GetNodeGuid(); }).Num();
			const int32 Outs = Laid->Links.FilterByPredicate([Node](const FMapForgeGraphLink& L) { return L.FromNode == Node->GetNodeGuid(); }).Num();
			BadReroutes += Ins == 1 && Outs >= 1 ? 0 : 1;
		}
		else
		{
			FMapForgePinDeclarations Pins;
			Node->DeclarePins(Pins);
			Size = FVector2D(300.0, 90.0 + 26.0 * FMath::Max(Pins.Inputs.Num(), Pins.Outputs.Num()));
		}
		TestTrue(FString::Printf(TEXT("%s is placed"), *Node->GetNodeName().ToString()), P != FIntPoint::ZeroValue);
		Boxes.Add(FBox2D(FVector2D(P), FVector2D(P) + Size));
		Names.Add(Node->GetNodeName().ToString());
	}
	TestEqual(TEXT("Reroutes have one input and at least one output"), BadReroutes, 0);
	int32 Overlaps = 0;
	for (int32 A = 0; A < Boxes.Num(); ++A)
	{
		for (int32 B = A + 1; B < Boxes.Num(); ++B)
		{
			if (Boxes[A].Intersect(Boxes[B]))
			{
				++Overlaps;
				AddInfo(FString::Printf(TEXT("%s overlaps %s"), *Names[A], *Names[B]));
			}
		}
	}
	TestEqual(TEXT("No overlapping nodes"), Overlaps, 0);
	TestEqual(TEXT("One comment box per band"), Laid->Comments.Num(), 5);
	AddInfo(FString::Printf(TEXT("%d nodes (%d reroutes), %d links"), Laid->Nodes.Num(), Laid->Nodes.Num() - Plain->Nodes.Num(), Laid->Links.Num()));

	return true;
}

#endif // WITH_EDITOR

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWarpRegionBordersTest, "MapForge.Layout.Forest.WarpRegionBorders", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeWarpRegionBordersTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::ForestTests;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	if (!CompileForest(*this, Graph))
	{
		return false;
	}
	UMapForgeNode_WarpRegionBorders* Warp = Cast<UMapForgeNode_WarpRegionBorders>(Graph->FindNodeByName(TEXT("Warp")));
	if (!TestNotNull(TEXT("Forest graph has the Warp node"), Warp))
	{
		return false;
	}
	auto Run = [&](float Amplitude, int32 Seed)
	{
		Warp->Amplitude = Amplitude;
		TArray<FMapForgeDiagnostic> Diagnostics;
		return RunForest(Graph->Compile(Diagnostics), Seed, true, 100000.0);
	};

	// Straight vs warped borders of the same seed (same attempt, so the same Voronoi cells).
	int32 Compared = 0;
	for (int32 Seed = 1; Seed <= 6 && Compared < 2; ++Seed)
	{
		const FMapForgeGenerateResult Straight = Run(0.f, Seed);
		const FMapForgeGenerateResult Warped = Run(1500.f, Seed);
		if (!Straight.IsSuccess() || !Warped.IsSuccess() || Straight.Attempts != Warped.Attempts)
		{
			continue;
		}
		++Compared;
		const TArray<FMapRegion>& A = Straight.Layout.Regions;
		const TArray<FMapRegion>& B = Warped.Layout.Regions;
		if (!TestEqual(TEXT("Same regions"), B.Num(), A.Num()))
		{
			continue;
		}
		double AreaA = 0.0, AreaB = 0.0;
		int32 VertsA = 0, VertsB = 0, SameIds = 0, SelfIntersecting = 0;
		TArray<TArray<FVector2D>> PolysA, PolysB;
		for (int32 I = 0; I < A.Num(); ++I)
		{
			AreaA += FMath::Abs(Geometry::SignedArea(A[I].Polygon));
			AreaB += FMath::Abs(Geometry::SignedArea(B[I].Polygon));
			VertsA += A[I].Polygon.Num();
			VertsB += B[I].Polygon.Num();
			SameIds += A[I].Id == B[I].Id && A[I].Tags == B[I].Tags ? 1 : 0;
			PolysA.Add(A[I].Polygon);
			PolysB.Add(B[I].Polygon);
			const TArray<FVector2D>& P = B[I].Polygon;
			const int32 N = P.Num();
			for (int32 E = 0; E < N && SelfIntersecting == 0; ++E)
			{
				for (int32 F = E + 2; F < N; ++F)
				{
					if (E == 0 && F == N - 1)
					{
						continue; // Adjacent through the closing edge.
					}
					FVector2D Hit;
					double T, U;
					if (Geometry::SegmentIntersection(P[E], P[(E + 1) % N], P[F], P[(F + 1) % N], Hit, T, U))
					{
						++SelfIntersecting;
						AddInfo(FString::Printf(TEXT("Seed %d: region %s crosses itself at (%.0f, %.0f)"), Seed, *B[I].Id.ToString(), Hit.X, Hit.Y));
						break;
					}
				}
			}
		}
		TestEqual(TEXT("Region ids and tags unchanged"), SameIds, A.Num());
		TestTrue(TEXT("Borders gained vertices"), VertsB > VertsA * 3);
		TestTrue(FString::Printf(TEXT("Seed %d: total area unchanged (seamless partition: %.0f vs %.0f m2)"), Seed, AreaB / 1e4, AreaA / 1e4), FMath::IsNearlyEqual(AreaA, AreaB, AreaA * 1e-4));
		TestTrue(TEXT("Same neighbours (shared borders still match exactly)"), Geometry::ComputeEdgeAdjacency(PolysB, 1.0) == Geometry::ComputeEdgeAdjacency(PolysA, 1.0));
		TestEqual(TEXT("No region crosses itself"), SelfIntersecting, 0);
		AddInfo(FString::Printf(TEXT("Seed %d: %d regions, %d -> %d vertices"), Seed, A.Num(), VertsA, VertsB));
	}
	TestTrue(TEXT("At least two seeds compared"), Compared >= 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgePathJunctionsTest, "MapForge.Layout.Forest.PathJunctions", UE::MapForge::ForestTests::TestFlags)
bool FMapForgePathJunctionsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::ForestTests;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = CompileForest(*this, Graph);
	const UMapForgeNode_PathJunctions* Node = Graph ? Cast<UMapForgeNode_PathJunctions>(Graph->FindNodeByName(TEXT("Junctions"))) : nullptr;
	if (!Compiled || !TestNotNull(TEXT("Forest graph has the Junctions node"), Node))
	{
		return false;
	}

	int32 TotalJunctions = 0;
	for (int32 Seed = 1; Seed <= 4; ++Seed)
	{
		const FMapForgeGenerateResult Result = RunForest(Compiled, Seed, true, 100000.0);
		if (!TestTrue(FString::Printf(TEXT("Seed %d generates"), Seed), Result.IsSuccess()))
		{
			continue;
		}
		const FMapLayout& L = Result.Layout;
		TArray<const FMapPath*> Roads;
		for (const FMapPath& P : L.Paths)
		{
			if (NodeUtil::PassesTagFilter(P.Type, Node->Types, FGameplayTagContainer()) && P.Points.Num() >= 2)
			{
				Roads.Add(&P);
			}
		}
		auto Positions = [](const FMapPath* P) { TArray<FVector2D> Out; for (const FMapPathPoint& Pt : P->Points) { Out.Add(Pt.Pos); } return Out; };
		auto IsVertexOf = [](const FMapPath* P, const FVector2D& Pos) { return P->Points.ContainsByPredicate([&Pos](const FMapPathPoint& Pt) { return FVector2D::DistSquared(Pt.Pos, Pos) <= 1.0; }); };

		// No near misses: an end either sits on a vertex of another road, or no other road is within SnapDistance.
		int32 Joined = 0, NearMisses = 0;
		for (const FMapPath* P : Roads)
		{
			for (const FVector2D& End : { P->Points[0].Pos, P->Points.Last().Pos })
			{
				bool bOnOther = false;
				double Nearest = TNumericLimits<double>::Max();
				for (const FMapPath* Q : Roads)
				{
					if (Q != P)
					{
						bOnOther |= IsVertexOf(Q, End);
						Nearest = FMath::Min(Nearest, Geometry::DistanceToPolyline(Positions(Q), End));
					}
				}
				const bool bAtPOI = L.POIs.ContainsByPredicate([&End](const FMapPOI& POI) { return NodeUtil::DistanceToFootprint(POI, End) <= 1.0; });
				if (bOnOther)
				{
					++Joined;
				}
				else if (bAtPOI)
				{
					continue; // Ends at a POI's edge (Clip Paths To POIs); other roads may end nearby.
				}
				else if (Nearest > 1.0 && Nearest <= Node->SnapDistance)
				{
					++NearMisses;
					AddInfo(FString::Printf(TEXT("Seed %d: road %s ends %.0f cm from another road at (%.0f, %.0f)"), Seed, *P->Id.ToString(), Nearest, End.X, End.Y));
				}
			}
		}
		TestEqual(FString::Printf(TEXT("Seed %d: no road ends just short of another road"), Seed), NearMisses, 0);

		// Every junction anchor is a shared vertex of at least two roads.
		int32 Junctions = 0, Floating = 0;
		for (const FMapAnchor& A : L.Anchors)
		{
			if (A.Tag != MapForgeTags::Anchor_Junction)
			{
				continue;
			}
			++Junctions;
			const FVector2D Pos = NodeUtil::Pos2D(A.Transform);
			if (L.POIs.ContainsByPredicate([&Pos](const FMapPOI& POI) { return NodeUtil::DistanceToFootprint(POI, Pos) <= 1.0; }))
			{
				continue; // Roads that met inside a POI now stop at its edge (Clip Paths To POIs).
			}
			int32 OnRoads = 0;
			for (const FMapPath* Q : Roads)
			{
				OnRoads += Geometry::DistanceToPolyline(Positions(Q), Pos) <= 1.0 ? 1 : 0;
			}
			Floating += OnRoads >= 2 ? 0 : 1;
		}
		TestEqual(FString::Printf(TEXT("Seed %d: every junction is on two or more roads"), Seed), Floating, 0);
		TotalJunctions += Junctions;
		AddInfo(FString::Printf(TEXT("Seed %d: %d roads, %d joined ends, %d junctions"), Seed, Roads.Num(), Joined, Junctions));
	}
	TestTrue(TEXT("Junctions found"), TotalJunctions > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeGroundAndClearanceTest, "MapForge.Layout.Forest.GroundAndClearance", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeGroundAndClearanceTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::ForestTests;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = CompileForest(*this, Graph);
	const UMapForgeNode_ClipPathsToPOIs* Clip = Graph ? Cast<UMapForgeNode_ClipPathsToPOIs>(Graph->FindNodeByName(TEXT("ClipPOIs"))) : nullptr;
	if (!Compiled || !TestNotNull(TEXT("Forest graph has the ClipPOIs node"), Clip))
	{
		return false;
	}
	for (int32 Seed = 1; Seed <= 3; ++Seed)
	{
		const FMapForgeGenerateResult Result = RunForest(Compiled, Seed, true, 100000.0);
		if (!TestTrue(FString::Printf(TEXT("Seed %d generates"), Seed), Result.IsSuccess()))
		{
			continue;
		}
		const FMapLayout& L = Result.Layout;
		int32 Floating = 0;
		auto CheckGround = [&](const FTransform& T, const FString& What)
		{
			const FVector P = T.GetLocation();
			const double Ground = L.HeightField.SampleHeight(FVector2D(P.X, P.Y));
			if (FMath::Abs(P.Z - Ground) > 1.0)
			{
				++Floating;
				AddInfo(FString::Printf(TEXT("Seed %d: %s at z %.0f, ground %.0f"), Seed, *What, P.Z, Ground));
			}
		};
		for (const FMapAnchor& A : L.Anchors) { CheckGround(A.Transform, TEXT("anchor ") + A.Tag.ToString()); }
		for (const FMapPOI& P : L.POIs) { CheckGround(P.Transform, TEXT("POI ") + P.Type.ToString()); }
		for (const FMapPortal& P : L.Portals) { CheckGround(P.Transform, TEXT("portal ") + P.Key.ToString()); }
		TestEqual(FString::Printf(TEXT("Seed %d: anchors, POIs and portals sit on the ground"), Seed), Floating, 0);

		int32 Intruding = 0;
		for (const FMapPath& Path : L.Paths)
		{
			if (!NodeUtil::PassesTagFilter(Path.Type, Clip->Types, FGameplayTagContainer()))
			{
				continue;
			}
			for (const FMapPathPoint& Pt : Path.Points)
			{
				for (const FMapPOI& POI : L.POIs)
				{
					const double D = NodeUtil::SignedDistanceToFootprint(POI, Pt.Pos);
					if (D < -Clip->EndInset - 1.0)
					{
						++Intruding;
						AddInfo(FString::Printf(TEXT("Seed %d: %s reaches %.0f cm into POI %s"), Seed, *Path.Type.ToString(), -D, *POI.Type.ToString()));
						break;
					}
				}
			}
		}
		TestEqual(FString::Printf(TEXT("Seed %d: roads and trails stop at POI edges"), Seed), Intruding, 0);
	}
	return true;
}

/** With Beside Road, roads pass every POI outside its footprint, a path still leads up to each POI, and the road network stays in one piece. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeInnerPortalsTest, "MapForge.Layout.Forest.InnerPortals", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeInnerPortalsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::ForestTests;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	CompileForest(*this, Graph);
	UMapForgeNode_PlacePortals* Place = Graph ? Cast<UMapForgeNode_PlacePortals>(Graph->FindNodeByName(TEXT("Portals"))) : nullptr;
	UMapForgeNode_Connect* Connect = Graph ? Cast<UMapForgeNode_Connect>(Graph->FindNodeByName(TEXT("Connect"))) : nullptr;
	UMapForgeNode_RoutePaths* Route = Graph ? Cast<UMapForgeNode_RoutePaths>(Graph->FindNodeByName(TEXT("Route"))) : nullptr;
	if (!TestTrue(TEXT("Forest graph has the Portals, Connect and Route nodes"), Place && Connect && Route)
		|| !TestTrue(TEXT("Portals read the regions"), Graph->AddLink(TEXT("Voronoi"), TEXT("Regions"), TEXT("Portals"), TEXT("Regions"))))
	{
		return false;
	}
	for (FMapForgePortalSlot& Slot : Place->Slots)
	{
		Slot.Placement = EMapForgePortalPlacement::Region;
		Slot.bFarFromOthers = false;
	}
	Place->Candidates = 128;
	Place->BoundaryInset = 3000.f;
	Connect->bPortalsEndRoutes = true;
	Route->PortalClearance = 1500.f;

	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(Diagnostics);
	int32 Portals = 0, NearEdge = 0, OnRoute = 0;
	for (int32 Seed = 1; Seed <= 8; ++Seed)
	{
		const FMapForgeGenerateResult Result = RunForest(Compiled, Seed, true, 100000.0);
		if (!TestTrue(FString::Printf(TEXT("Seed %d generates"), Seed), Result.IsSuccess()))
		{
			continue;
		}
		for (const FMapPortal& Portal : Result.Layout.Portals)
		{
			const FVector2D Position = NodeUtil::Pos2D(Portal.Transform);
			++Portals;
			NearEdge += Geometry::DistanceToPolyline(Result.Layout.Header.Boundary, Position, /*bClosed*/ true) < Place->BoundaryInset - 1.0 ? 1 : 0;
			int32 Ends = 0;
			for (const FMapPath& Path : Result.Layout.Paths)
			{
				if (Path.Type.MatchesTag(MapForgeTags::Path_River) || Path.Type.MatchesTag(MapForgeTags::Path_Lake))
				{
					continue;
				}
				TArray<FVector2D> Line;
				for (const FMapPathPoint& Point : Path.Points) { Line.Add(Point.Pos); }
				Ends += Geometry::DistanceToPolyline(Line, Position) < 400.0 ? 1 : 0;
			}
			OnRoute += Ends != 1 ? 1 : 0;
		}
	}
	AddInfo(FString::Printf(TEXT("%d portals, %d too close to the boundary, %d without exactly one road"), Portals, NearEdge, OnRoute));
	TestTrue(TEXT("Maps have portals"), Portals > 0);
	TestEqual(TEXT("Region placement keeps the boundary inset"), NearEdge, 0);
	TestEqual(TEXT("One road ends at each portal and none passes it"), OnRoute, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeBesideRoadTest, "MapForge.Layout.Forest.BesideRoad", UE::MapForge::ForestTests::TestFlags)
bool FMapForgeBesideRoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::ForestTests;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	CompileForest(*this, Graph);
	UMapForgeNode_PlacePOIs* Place = Graph ? Cast<UMapForgeNode_PlacePOIs>(Graph->FindNodeByName(TEXT("POIs"))) : nullptr;
	const UMapForgeNode_ClipPathsToPOIs* Clip = Graph ? Cast<UMapForgeNode_ClipPathsToPOIs>(Graph->FindNodeByName(TEXT("ClipPOIs"))) : nullptr;
	if (!TestNotNull(TEXT("Forest graph has the POIs node"), Place) || !TestNotNull(TEXT("Forest graph has the ClipPOIs node"), Clip))
	{
		return false;
	}
	for (const bool bBeside : { false, true })
	{
		for (FMapForgePOIRule& Rule : Place->Rules) { Rule.bBesideRoad = bBeside; }
		TArray<FMapForgeDiagnostic> Diagnostics;
		const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(Diagnostics);
		int32 Interrupted = 0, Intruding = 0, Unconnected = 0, Pieces = 0, POIs = 0;
		for (int32 Seed = 1; Seed <= 6; ++Seed)
		{
			const FMapForgeGenerateResult Result = RunForest(Compiled, Seed, true, 100000.0);
			if (!TestTrue(FString::Printf(TEXT("Seed %d generates"), Seed), Result.IsSuccess()))
			{
				continue;
			}
			TArray<const FMapPath*> Roads;
			for (const FMapPath& Path : Result.Layout.Paths)
			{
				if (NodeUtil::PassesTagFilter(Path.Type, Clip->Types, FGameplayTagContainer())) { Roads.Add(&Path); }
			}
			for (const FMapPOI& POI : Result.Layout.POIs)
			{
				++POIs;
				int32 Ends = 0;
				double Deepest = 0.0;
				for (const FMapPath* Road : Roads)
				{
					TArray<FVector2D> Line;
					for (const FMapPathPoint& Pt : Road->Points) { Line.Add(Pt.Pos); }
					Deepest = FMath::Min(Deepest, Geometry::DistanceToPolyline(Line, NodeUtil::Pos2D(POI.Transform)) - POI.Footprint.Radius);
					for (const FVector2D& End : { Line[0], Line.Last() }) { Ends += NodeUtil::SignedDistanceToFootprint(POI, End) <= 1.0 ? 1 : 0; }
				}
				// Two or more roads ending at the footprint = the POI sits in the middle of a route.
				Interrupted += Ends > 1 ? 1 : 0;
				Unconnected += Ends == 0 ? 1 : 0;
				Intruding += Deepest < -Clip->EndInset - 1.0 ? 1 : 0;
			}

			// Flood the network over touching roads.
			TArray<int32> Piece;
			Piece.Init(INDEX_NONE, Roads.Num());
			for (int32 Start = 0; Start < Roads.Num(); ++Start)
			{
				if (Piece[Start] != INDEX_NONE) { continue; }
				++Pieces;
				TArray<int32> Queue = { Start };
				Piece[Start] = Start;
				while (Queue.Num() > 0)
				{
					const int32 A = Queue.Pop();
					for (int32 B = 0; B < Roads.Num(); ++B)
					{
						if (Piece[B] != INDEX_NONE) { continue; }
						auto Touches = [](const FMapPath& X, const FMapPath& Y)
						{
							TArray<FVector2D> Line;
							for (const FMapPathPoint& Pt : Y.Points) { Line.Add(Pt.Pos); }
							return Geometry::DistanceToPolyline(Line, X.Points[0].Pos) <= 1.0 || Geometry::DistanceToPolyline(Line, X.Points.Last().Pos) <= 1.0;
						};
						if (Touches(*Roads[A], *Roads[B]) || Touches(*Roads[B], *Roads[A]))
						{
							Piece[B] = Start;
							Queue.Add(B);
						}
					}
				}
			}
		}
		AddInfo(FString::Printf(TEXT("Beside road %d: %d POIs, %d interrupt a route, %d entered by a road, %d without a path, %d road networks on 6 maps"),
			bBeside, POIs, Interrupted, Intruding, Unconnected, Pieces));
		if (bBeside)
		{
			TestEqual(TEXT("No POI interrupts a route"), Interrupted, 0);
			TestEqual(TEXT("No road enters a POI"), Intruding, 0);
			TestEqual(TEXT("A path leads up to every POI"), Unconnected, 0);
			TestEqual(TEXT("One road network per map"), Pieces, 6);
		}
		else
		{
			TestTrue(TEXT("Without the option some POI interrupts a route (the test sees the problem)"), Interrupted > 0);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
