#include "Examples/MapForgeExampleLibrary.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeDataTypes.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeGameplayTags.h"
#include "Misc/AutomationTest.h"
#include "Tests/MapForgeTestValues.h"
#include "Components/DynamicMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "MapForgeMapType.h"
#include "Misc/ScopeExit.h"
#include "PhysicsEngine/BodySetup.h"
#include "Realization/MapForgeCutawayComponent.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_AnchorLights.h"
#include "Realization/MapForgeRealizer_CaveWalls.h"
#include "Realization/MapForgeRealizer_Cliffs.h"
#include "Realization/MapForgeRealizer_PathSurface.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "Realization/MapForgeRealizer_Water.h"
#include "Realization/MapForgeTheme.h"
#include "World/MapForgeWorldAsset.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgeRaster.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::CaveTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	TSharedPtr<const FMapForgeCompiledGraph> CompileCave(FAutomationTestBase& Test, TStrongObjectPtr<UMapForgeGraph>& OutGraph)
	{
		OutGraph = TStrongObjectPtr<UMapForgeGraph>(NewObject<UMapForgeGraph>(GetTransientPackage()));
		if (!Test.TestTrue(TEXT("Cave graph builds"), UMapForgeExampleLibrary::BuildCaveExampleGraph(OutGraph.Get())))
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
		Test.TestTrue(TEXT("Cave graph compiles"), Compiled.IsValid());
		Test.TestFalse(TEXT("Cave graph compiles without warnings"), Diagnostics.ContainsByPredicate([](const FMapForgeDiagnostic& D) { return D.Severity != EMapForgeSeverity::Info; }));
		return Compiled;
	}

	FMapForgeGenerateResult RunCave(const TSharedPtr<const FMapForgeCompiledGraph>& Compiled, int32 Seed, bool bParallel, int32 SideExits = 0)
	{
		FMapForgeGenerateRequest Request;
		Request.Graph = Tests::WithValues(Compiled, { { TEXT("SideExitCount"), double(SideExits) } });
		Request.Seed = Seed;
		Request.MapTypeId = TEXT("CaveTest");
		Request.bParallel = bParallel;
		Request.MaxAttempts = 8;
		return FMapForgeExecutor::Generate(Request);
	}

	void AddErrors(FAutomationTestBase& Test, const FMapForgeGenerateResult& Result)
	{
		for (const FMapForgeDiagnostic& D : Result.Diagnostics)
		{
			if (D.Severity == EMapForgeSeverity::Error)
			{
				Test.AddError(D.ToString());
			}
		}
	}

	/** Content checks for a successful cave layout. Returns a description of the first problem, or empty. */
	FString CheckCaveContent(const FMapLayout& L)
	{
		const FMapMask* Sdf = L.FindMask(WallSDFMaskName);
		if (!Sdf) { return TEXT("no WallSDF mask"); }
		const FMapPortal* Entry = NodeUtil::FindPortal(L.Portals, TEXT("Entry"));
		if (!Entry) { return TEXT("no Entry portal"); }
		if (Entry->Kind != MapForgeTags::Portal_CaveMouth) { return TEXT("the Entry is not a cave mouth"); }
		for (const FMapPortal& Portal : L.Portals)
		{
			if (Sdf->Sample(NodeUtil::Pos2D(Portal.Transform)) > -100.f) { return FString::Printf(TEXT("portal %s is within 1 m of rock"), *Portal.Key.ToString()); }
		}
		if (!L.Paths.ContainsByPredicate([](const FMapPath& P) { return P.Type == MapForgeTags::Path_Tunnel; })) { return TEXT("no tunnel"); }
		int32 Camps = 0;
		int32 Lights = 0;
		for (const FMapAnchor& A : L.Anchors)
		{
			const float D = Sdf->Sample(NodeUtil::Pos2D(A.Transform));
			if (A.Tag == MapForgeTags::Anchor_EnemyCamp)
			{
				++Camps;
				if (D > -100.f) { return TEXT("enemy camp anchor in or next to rock"); }
			}
			else if (A.Tag == MapForgeTags::Anchor_Light)
			{
				++Lights;
				if (D > 0.f) { return TEXT("light anchor inside rock"); }
			}
			else if (A.Tag == MapForgeTags::Anchor_PlayerStart && D > -30.f)
			{
				return TEXT("player start in or touching rock");
			}
		}
		if (Camps < 2) { return TEXT("fewer than 2 enemy camp anchors"); }
		if (Lights < 4) { return TEXT("fewer than 4 light anchors"); }
		if (!L.Anchors.ContainsByPredicate([](const FMapAnchor& A) { return A.Tag == MapForgeTags::Anchor_PlayerStart; })) { return TEXT("no player start"); }
		return FString();
	}

	/**
	 * Independent reachability check on the WallSDF: floor where a pawn of AgentRadius fits (SDF < -AgentRadius), flood filled from the Entry.
	 * Every portal, POI and enemy camp must be in the Entry's component.
	 * Empty if fine.
	 */
	FString CheckReachability(const FMapLayout& L, double AgentRadius)
	{
		const FMapMask* Sdf = L.FindMask(WallSDFMaskName);
		const FMapPortal* Entry = NodeUtil::FindPortal(L.Portals, TEXT("Entry"));
		if (!Sdf || !Entry) { return TEXT("no WallSDF or Entry"); }
		const FMapForgeGrid Grid = FMapForgeGrid::FromMask(*Sdf);
		TArray<uint8> Walkable;
		Walkable.SetNumUninitialized(Grid.Num());
		for (int32 I = 0; I < Grid.Num(); ++I) { Walkable[I] = Sdf->Values[I] < -AgentRadius ? 1 : 0; }

		// Nearest walkable sample within 3 cells of P (targets stand on the floor, maybe a little closer to a wall).
		auto Seed = [&](const FVector2D& P)
		{
			const FIntPoint C = Grid.NearestCell(P);
			int32 Best = INDEX_NONE;
			double BestD = UE_BIG_NUMBER;
			for (int32 DY = -3; DY <= 3; ++DY)
			{
				for (int32 DX = -3; DX <= 3; ++DX)
				{
					if (Grid.Contains(C.X + DX, C.Y + DY) && Walkable[Grid.Index(C.X + DX, C.Y + DY)])
					{
						const double D = FVector2D::DistSquared(Grid.Position(C.X + DX, C.Y + DY), P);
						if (D < BestD) { BestD = D; Best = Grid.Index(C.X + DX, C.Y + DY); }
					}
				}
			}
			return Best;
		};

		const int32 Start = Seed(NodeUtil::Pos2D(Entry->Transform));
		if (Start == INDEX_NONE) { return TEXT("no walkable floor at the Entry"); }
		TArray<uint8> Reached;
		Reached.SetNumZeroed(Grid.Num());
		TArray<int32> Queue = { Start };
		Reached[Start] = 1;
		for (int32 Head = 0; Head < Queue.Num(); ++Head)
		{
			const int32 I = Queue[Head];
			const int32 X = I % Grid.SizeX;
			const int32 Y = I / Grid.SizeX;
			const FIntPoint Next[4] = { { X - 1, Y }, { X + 1, Y }, { X, Y - 1 }, { X, Y + 1 } };
			for (const FIntPoint& N : Next)
			{
				if (Grid.Contains(N.X, N.Y))
				{
					const int32 J = Grid.Index(N.X, N.Y);
					if (Walkable[J] && !Reached[J]) { Reached[J] = 1; Queue.Add(J); }
				}
			}
		}

		auto Check = [&](const FVector2D& P, const FString& What) -> FString
		{
			const int32 S = Seed(P);
			if (S == INDEX_NONE) { return FString::Printf(TEXT("%s has no walkable floor"), *What); }
			return Reached[S] ? FString() : FString::Printf(TEXT("%s is not reachable from the Entry"), *What);
		};
		for (const FMapPortal& Portal : L.Portals)
		{
			const FString Problem = Check(NodeUtil::Pos2D(Portal.Transform), FString::Printf(TEXT("portal %s"), *Portal.Key.ToString()));
			if (!Problem.IsEmpty()) { return Problem; }
		}
		for (int32 I = 0; I < L.POIs.Num(); ++I)
		{
			const FString Problem = Check(NodeUtil::Pos2D(L.POIs[I].Transform), FString::Printf(TEXT("POI %d"), I));
			if (!Problem.IsEmpty()) { return Problem; }
		}
		for (const FMapAnchor& A : L.Anchors)
		{
			if (A.Tag == MapForgeTags::Anchor_EnemyCamp)
			{
				const FString Problem = Check(NodeUtil::Pos2D(A.Transform), TEXT("an enemy camp"));
				if (!Problem.IsEmpty()) { return Problem; }
			}
		}
		return FString();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCaveDeterminismTest, "MapForge.Layout.Cave.Determinism", UE::MapForge::CaveTests::TestFlags)
bool FMapForgeCaveDeterminismTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::CaveTests;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = CompileCave(*this, Graph);
	if (!Compiled)
	{
		return false;
	}

	constexpr int32 NumSeeds = 100;
	int32 NumFailed = 0;
	int32 Mismatches = 0;
	int32 TotalAttempts = 0;
	TSet<uint64> Hashes;
	TMap<FString, int32> FailReasons;
	double TotalMs = 0.0;
	for (int32 Seed = 1; Seed <= NumSeeds; ++Seed)
	{
		const FMapForgeGenerateResult A = RunCave(Compiled, Seed, /*bParallel*/ true);
		const FMapForgeGenerateResult B = RunCave(Compiled, Seed, /*bParallel*/ false);
		TotalMs += A.TotalMilliseconds;
		if (A.Status != EMapForgeGenerateStatus::Success && A.Status != EMapForgeGenerateStatus::Failed)
		{
			AddError(FString::Printf(TEXT("Seed %d: status %s."), Seed, UE::MapForge::GenerateStatusToString(A.Status)));
			AddErrors(*this, A);
			continue;
		}
		TestEqual(FString::Printf(TEXT("Seed %d: same status parallel/serial"), Seed), int32(A.Status), int32(B.Status));
		TestEqual(FString::Printf(TEXT("Seed %d: same attempts parallel/serial"), Seed), A.Attempts, B.Attempts);
		for (const FMapForgeDiagnostic& D : A.Diagnostics)
		{
			if (D.Severity == EMapForgeSeverity::Warning && D.Attempt != INDEX_NONE && D.Attempt < A.Attempts - (A.IsSuccess() ? 1 : 0))
			{
				FailReasons.FindOrAdd(D.NodeTitle + TEXT(": ") + D.Message)++;
			}
		}
		if (!A.IsSuccess())
		{
			++NumFailed;
			continue;
		}
		TotalAttempts += A.Attempts;
		Hashes.Add(A.Layout.Header.LayoutHash);
		if (A.Layout.Header.LayoutHash != B.Layout.Header.LayoutHash)
		{
			++Mismatches;
			AddError(FString::Printf(TEXT("Seed %d: hash %s != %s"), Seed,
				*UE::MapForge::LayoutHashToString(A.Layout.Header.LayoutHash), *UE::MapForge::LayoutHashToString(B.Layout.Header.LayoutHash)));
		}
		const FString Problem = CheckCaveContent(A.Layout);
		if (!Problem.IsEmpty())
		{
			AddError(FString::Printf(TEXT("Seed %d: %s"), Seed, *Problem));
		}
	}

	const int32 NumOk = NumSeeds - NumFailed;
	TestEqual(TEXT("Hash mismatches over 100 seeds"), Mismatches, 0);
	TestEqual(TEXT("Distinct hashes for distinct seeds"), Hashes.Num(), NumOk);
	TestTrue(TEXT("At least 95% of seeds pass validation"), NumOk >= 95);
	AddInfo(FString::Printf(TEXT("Cave: %d/%d seeds passed, mean attempts %.2f, mean time %.1f ms."),
		NumOk, NumSeeds, NumOk > 0 ? double(TotalAttempts) / NumOk : 0.0, TotalMs / NumSeeds));
	FailReasons.ValueSort([](int32 A, int32 B) { return A > B; });
	int32 Shown = 0;
	for (const TPair<FString, int32>& R : FailReasons)
	{
		if (Shown++ < 8)
		{
			AddInfo(FString::Printf(TEXT("  Failed attempts: %d x %s"), R.Value, *R.Key));
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCaveReachabilityTest, "MapForge.Layout.Cave.Reachability", UE::MapForge::CaveTests::TestFlags)
bool FMapForgeCaveReachabilityTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::CaveTests;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = CompileCave(*this, Graph);
	if (!Compiled)
	{
		return false;
	}
	// With extra exits too (a cave with a MainExit and side areas of its own), so more portals must connect.
	int32 NumChecked = 0;
	for (int32 Seed = 1; Seed <= 60; ++Seed)
	{
		const FMapForgeGenerateResult Result = RunCave(Compiled, Seed * 7919, /*bParallel*/ true, /*SideExits*/ Seed % 3);
		if (!Result.IsSuccess())
		{
			if (Result.Status != EMapForgeGenerateStatus::Failed)
			{
				AddError(FString::Printf(TEXT("Seed %d: status %s."), Seed, UE::MapForge::GenerateStatusToString(Result.Status)));
				AddErrors(*this, Result);
			}
			continue;
		}
		++NumChecked;
		// 40 cm: a pawn's radius. The Require Reachable node checked the same layout on its own raster already.
		const FString Problem = CheckReachability(Result.Layout, 40.0);
		if (!Problem.IsEmpty())
		{
			AddError(FString::Printf(TEXT("Seed %d: %s"), Seed, *Problem));
		}
	}
	TestTrue(TEXT("At least 55 of 60 caves generate"), NumChecked >= 55);
	AddInfo(FString::Printf(TEXT("Checked reachability of %d caves."), NumChecked));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCaveWallMeshTest, "MapForge.Realization.CaveWalls.Mesh", UE::MapForge::CaveTests::TestFlags)
bool FMapForgeCaveWallMeshTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::CaveTests;
	using namespace UE::Geometry;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = CompileCave(*this, Graph);
	if (!Compiled)
	{
		return false;
	}
	TStrongObjectPtr<UMapForgeRealizer_CaveWalls> Walls(NewObject<UMapForgeRealizer_CaveWalls>(GetTransientPackage()));

	int32 NumMeshes = 0;
	for (int32 Seed = 1; Seed <= 12; ++Seed)
	{
		const FMapForgeGenerateResult Result = RunCave(Compiled, Seed, /*bParallel*/ true);
		if (!Result.IsSuccess())
		{
			continue;
		}
		const FMapLayout& L = Result.Layout;
		const FMapForgeCaveWallMesh Mesh = Walls->BuildWallMesh(L);
		if (!TestFalse(FString::Printf(TEXT("Seed %d: wall mesh is not empty"), Seed), Mesh.IsEmpty()))
		{
			continue;
		}
		++NumMeshes;
		const FMapForgeCaveWallMesh Again = Walls->BuildWallMesh(L);
		TestTrue(FString::Printf(TEXT("Seed %d: deterministic"), Seed), Again.Positions == Mesh.Positions && Again.Triangles == Mesh.Triangles);
		TestTrue(FString::Printf(TEXT("Seed %d: both walls and cap"), Seed), Mesh.CountTriangles(false) > 0 && Mesh.CountTriangles(true) > 0);

		// No degenerate triangles: three distinct vertices and a real area.
		int32 NumDegenerate = 0;
		for (const FIndex3i& T : Mesh.Triangles)
		{
			const double Area = 0.5 * (Mesh.Positions[T.B] - Mesh.Positions[T.A]).Cross(Mesh.Positions[T.C] - Mesh.Positions[T.A]).Length();
			NumDegenerate += (T.A == T.B || T.B == T.C || T.A == T.C || Area < 1.0) ? 1 : 0;
		}
		TestEqual(FString::Printf(TEXT("Seed %d: degenerate triangles"), Seed), NumDegenerate, 0);

		/**
		 * Watertight: every edge has exactly two triangles, using it in opposite directions (consistent winding), except the buried foot of the walls (row 0)
		 * and the cap's outer edge on the mask border.
		 */
		const FBox2D& B = Mesh.MaskBounds;
		auto OnBorder = [&B](const FVector3d& P)
		{
			return FMath::Abs(P.X - B.Min.X) < 1.0 || FMath::Abs(P.X - B.Max.X) < 1.0 || FMath::Abs(P.Y - B.Min.Y) < 1.0 || FMath::Abs(P.Y - B.Max.Y) < 1.0;
		};
		TMap<TPair<int32, int32>, int32> Directed;
		for (const FIndex3i& T : Mesh.Triangles)
		{
			for (int32 K = 0; K < 3; ++K)
			{
				Directed.FindOrAdd({ T[K], T[(K + 1) % 3] })++;
			}
		}
		int32 NumDuplicate = 0;
		int32 NumOpen = 0;
		int32 NumFoot = 0;
		for (const TPair<TPair<int32, int32>, int32>& Edge : Directed)
		{
			const int32 A = Edge.Key.Key;
			const int32 C = Edge.Key.Value;
			if (Edge.Value != 1)
			{
				++NumDuplicate; // The same directed edge twice: non-manifold or flipped triangles.
				continue;
			}
			if (Directed.Contains({ C, A }))
			{
				continue;
			}
			const bool bFoot = Mesh.VertexRows[A] == 0 && Mesh.VertexRows[C] == 0;
			const bool bBorder = Mesh.VertexRows[A] == FMapForgeCaveWallMesh::CapRow && Mesh.VertexRows[C] == FMapForgeCaveWallMesh::CapRow
				&& OnBorder(Mesh.Positions[A]) && OnBorder(Mesh.Positions[C]);
			if (bFoot)
			{
				++NumFoot;
			}
			else if (!bBorder)
			{
				if (NumOpen++ < 3)
				{
					AddInfo(FString::Printf(TEXT("Seed %d: open edge %s - %s (rows %d, %d)"), Seed, *Mesh.Positions[A].ToString(), *Mesh.Positions[C].ToString(),
						Mesh.VertexRows[A], Mesh.VertexRows[C]));
				}
			}
		}
		TestEqual(FString::Printf(TEXT("Seed %d: directed edges used twice"), Seed), NumDuplicate, 0);
		TestEqual(FString::Printf(TEXT("Seed %d: open edges besides the wall foot and the map border"), Seed), NumOpen, 0);
		TestTrue(FString::Printf(TEXT("Seed %d: the walls have a foot"), Seed), NumFoot > 0);

		// Walls face the open cave: a step along the face normal from the triangle centre leads away from the rock.
		const FMapMask* Sdf = L.FindMask(WallSDFMaskName);
		int32 NumWall = 0;
		int32 NumInward = 0;
		for (int32 T = 0; T < Mesh.Triangles.Num(); ++T)
		{
			if (Mesh.bCap[T])
			{
				continue;
			}
			const FIndex3i& Tri = Mesh.Triangles[T];
			const FVector3d& P0 = Mesh.Positions[Tri.A];
			const FVector3d& P1 = Mesh.Positions[Tri.B];
			const FVector3d& P2 = Mesh.Positions[Tri.C];
			const FVector3d N = (P2 - P0).Cross(P1 - P0); // Front-face normal for Unreal's winding.
			const FVector2D Flat(N.X, N.Y);
			if (Flat.Size() < 1.0)
			{
				continue;
			}
			const FVector3d Centre = (P0 + P1 + P2) / 3.0;
			const FVector2D C2(Centre.X, Centre.Y);
			++NumWall;
			NumInward += Sdf->Sample(C2 + Flat.GetSafeNormal() * 60.0) > Sdf->Sample(C2 - Flat.GetSafeNormal() * 60.0) ? 1 : 0;
		}
		TestTrue(FString::Printf(TEXT("Seed %d: walls face the open floor (%d of %d face the rock)"), Seed, NumInward, NumWall), NumInward * 50 < NumWall);
		// Cap faces up.
		int32 NumDown = 0;
		for (int32 T = 0; T < Mesh.Triangles.Num(); ++T)
		{
			if (Mesh.bCap[T])
			{
				const FIndex3i& Tri = Mesh.Triangles[T];
				NumDown += (Mesh.Positions[Tri.C] - Mesh.Positions[Tri.A]).Cross(Mesh.Positions[Tri.B] - Mesh.Positions[Tri.A]).Z <= 0.0 ? 1 : 0;
			}
		}
		TestEqual(FString::Printf(TEXT("Seed %d: cap triangles facing down"), Seed), NumDown, 0);
	}
	TestTrue(TEXT("At least 10 wall meshes checked"), NumMeshes >= 10);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCaveRealizeTest, "MapForge.Realization.CaveWalls.Realize", UE::MapForge::CaveTests::TestFlags)
bool FMapForgeCaveRealizeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::CaveTests;

	TStrongObjectPtr<UMapForgeGraph> Graph;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = CompileCave(*this, Graph);
	if (!Compiled)
	{
		return false;
	}
	const TSharedPtr<FMapForgeGenerateResult> Result = MakeShared<FMapForgeGenerateResult>(RunCave(Compiled, 5, /*bParallel*/ true));
	if (!TestTrue(TEXT("Seed 5 generates"), Result->IsSuccess()))
	{
		return false;
	}
	const FMapLayout& Layout = Result->Layout;

	// The cave stack (ConfigureCaveMapType) minus content realizers that need assets: Terrain, Cave Walls, Anchor Lights.
	TStrongObjectPtr<UMapForgeMapType> MapType(NewObject<UMapForgeMapType>(GetTransientPackage()));
	TStrongObjectPtr<UMapForgeTheme> Theme(NewObject<UMapForgeTheme>(GetTransientPackage()));
	UMapForgeExampleLibrary::ConfigureCaveMapType(MapType.Get(), Graph.Get(), Theme.Get());
	TestTrue(TEXT("The cave stack has Cave Walls after the Terrain"), MapType->Realizers.Num() >= 2 && MapType->Realizers[0]->IsA<UMapForgeRealizer_Terrain>()
		&& MapType->Realizers[1]->IsA<UMapForgeRealizer_CaveWalls>());
	TestFalse(TEXT("The cave stack has no water, path surface or cliffs"), MapType->Realizers.ContainsByPredicate([](const UMapForgeRealizer* R)
	{
		return R->IsA<UMapForgeRealizer_Water>() || R->IsA<UMapForgeRealizer_PathSurface>() || R->IsA<UMapForgeRealizer_Cliffs>();
	}));
	MapType->Realizers.RemoveAll([](const UMapForgeRealizer* R)
	{
		return !R->IsA<UMapForgeRealizer_Terrain>() && !R->IsA<UMapForgeRealizer_CaveWalls>() && !R->IsA<UMapForgeRealizer_AnchorLights>();
	});

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MapForgeCaveTest"));
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(/*bInformEngineOfWorld*/ false);
	};

	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	const FTransform Origin(FVector(5000.0, -3000.0, 200.0));
	AMapForgeInstance* Instance = World->SpawnActor<AMapForgeInstance>(AMapForgeInstance::StaticClass(), Origin, Params);
	FMapForgeRealizeOptions Options;
	Options.BudgetMilliseconds = 0.f;
	Options.MaxStage = EMapForgeRealizerStage::Full;
	TestTrue(TEXT("Realization starts"), Instance->StartRealization(TSharedPtr<const FMapLayout>(Result, &Result->Layout), *MapType, Options));
	if (!TestTrue(TEXT("Realization finishes"), Instance->FinishRealizationBlocking(120.0)))
	{
		Instance->Teardown();
		Instance->Destroy();
		return false;
	}
	for (const FString& Line : Instance->GetStats().ToLines())
	{
		AddInfo(Line);
	}

	const UMapForgeRealizer_CaveWalls* Walls = nullptr;
	const UMapForgeRealizer_AnchorLights* Lights = nullptr;
	for (const UMapForgeRealizer* R : Instance->GetRealizers())
	{
		Walls = Walls ? Walls : Cast<UMapForgeRealizer_CaveWalls>(R);
		Lights = Lights ? Lights : Cast<UMapForgeRealizer_AnchorLights>(R);
	}
	if (!TestNotNull(TEXT("Cave Walls realizer"), Walls) || !TestNotNull(TEXT("Anchor Lights realizer"), Lights))
	{
		Instance->Teardown();
		Instance->Destroy();
		return false;
	}
	TestTrue(TEXT("Wall chunks were created"), Walls->GetWallComponentCount() > 1);
	TestTrue(TEXT("Cap chunks and the shadow ceiling were created"), Walls->GetCapComponentCount() > 1);

	// Wall chunks collide (cooked); caps and the ceiling do not.
	TArray<UDynamicMeshComponent*> Meshes;
	Instance->GetComponents<UDynamicMeshComponent>(Meshes);
	int32 NumColliding = 0;
	for (UDynamicMeshComponent* C : Meshes)
	{
		if (C->IsCollisionEnabled())
		{
			++NumColliding;
			const UBodySetup* Body = C->GetBodySetup();
			TestTrue(TEXT("Colliding chunk has cooked collision"), Body && !Body->TriMeshGeometries.IsEmpty());
		}
	}
	const int32 NumTerrain = Layout.HeightField.NumChunksX * Layout.HeightField.NumChunksY;
	TestEqual(TEXT("Colliding chunks = terrain + walls"), NumColliding, NumTerrain + Walls->GetWallComponentCount());

	// A pawn at the entry cannot walk backwards through the wall behind the cave mouth.
	const FMapPortal* Entry = NodeUtil::FindPortal(Layout.Portals, TEXT("Entry"));
	if (TestNotNull(TEXT("Entry portal"), Entry))
	{
		const FVector2D P = NodeUtil::Pos2D(Entry->Transform);
		const FVector2D Back = -NodeUtil::Forward2D(Entry->Transform);
		const double Z = Layout.HeightField.SampleHeight(P) + 100.0;
		const FVector Start = Origin.TransformPosition(FVector(P.X, P.Y, Z));
		const FVector End = Origin.TransformPosition(FVector(P.X + Back.X * 1500.0, P.Y + Back.Y * 1500.0, Z));
		FHitResult Hit;
		const bool bHit = World->LineTraceSingleByChannel(Hit, Start, End, ECC_Pawn);
		TestTrue(TEXT("A wall stands behind the entry"), bHit && Hit.GetComponent() && Hit.GetComponent()->GetOwner() == Instance && Hit.Distance < 1000.0);
		AddInfo(FString::Printf(TEXT("Wall behind the entry at %.0f cm"), bHit ? Hit.Distance : -1.0));
	}

	// The cut-away component drives the wall material.
	TArray<UMapForgeCutawayComponent*> Cutaways;
	Instance->GetComponents<UMapForgeCutawayComponent>(Cutaways);
	if (TestEqual(TEXT("One cut-away component in a game world"), Cutaways.Num(), 1))
	{
		UMapForgeCutawayComponent* Cutaway = Cutaways[0];
		TestEqual(TEXT("Cut-away drives one wall material"), Cutaway->Materials.Num(), 1);
		TestEqual(TEXT("Every wall chunk is an occluder"), Cutaway->Occluders.Num(), Walls->GetWallComponentCount());
		if (Entry)
		{
			// A camera behind the wall at the cave mouth is blocked; one straight above the mouth is not.
			const FVector2D P = NodeUtil::Pos2D(Entry->Transform);
			const FVector2D Back = -NodeUtil::Forward2D(Entry->Transform);
			const double Z = Layout.HeightField.SampleHeight(P) + 100.0;
			const FVector Pawn = Origin.TransformPosition(FVector(P.X, P.Y, Z));
			const FVector Behind = Origin.TransformPosition(FVector(P.X + Back.X * 1500.0, P.Y + Back.Y * 1500.0, Z + 300.0));
			TestTrue(TEXT("A wall between camera and pawn blocks the view"), Cutaway->IsViewBlocked(Behind, Pawn));
			TestFalse(TEXT("A camera straight above the pawn sees it"), Cutaway->IsViewBlocked(Pawn + FVector(0.0, 0.0, 1500.0), Pawn));
		}
		TestFalse(TEXT("No cut without a player"), Cutaway->IsCutActive());
		Cutaway->ApplyViewer(FVector(0.0, 0.0, 100.0), FVector(-500.0, 0.0, 1500.0));
		TestTrue(TEXT("Cut is active for a viewer"), Cutaway->IsCutActive());
		Cutaway->ClearCut();
		TestFalse(TEXT("Cut clears"), Cutaway->IsCutActive());
	}

	const int32 NumLightAnchors = Layout.Anchors.FilterByPredicate([](const FMapAnchor& A) { return A.Tag == MapForgeTags::Anchor_Light; }).Num();
	TestTrue(TEXT("The layout has light anchors"), NumLightAnchors >= 4);
	TestEqual(TEXT("One light per light anchor"), Lights->GetLightCount(), NumLightAnchors);

	Instance->Teardown();
	Instance->Destroy();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCaveSideAreaTest, "MapForge.World.CaveSideArea", UE::MapForge::CaveTests::TestFlags)
bool FMapForgeCaveSideAreaTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::CaveTests;

	// The example world with a cave Map Type: the Forest always leads into one cave and the cave's Entry leads back.
	TStrongObjectPtr<UMapForgeGraph> ForestGraph(NewObject<UMapForgeGraph>(GetTransientPackage()));
	TStrongObjectPtr<UMapForgeGraph> CaveGraph;
	const TSharedPtr<const FMapForgeCompiledGraph> CaveCompiled = CompileCave(*this, CaveGraph);
	TestTrue(TEXT("Forest graph builds"), UMapForgeExampleLibrary::BuildForestExampleGraph(ForestGraph.Get(), /*bEditorLayout*/ false));
	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> ForestCompiled = ForestGraph->Compile(Diagnostics);
	TStrongObjectPtr<UMapForgeMapType> ForestType(NewObject<UMapForgeMapType>(GetTransientPackage()));
	TStrongObjectPtr<UMapForgeMapType> CaveType(NewObject<UMapForgeMapType>(GetTransientPackage()));
	TStrongObjectPtr<UMapForgeWorldAsset> World(NewObject<UMapForgeWorldAsset>(GetTransientPackage()));
	if (!CaveCompiled || !ForestCompiled
		|| !TestTrue(TEXT("Example world with a cave builds and validates"), UMapForgeExampleLibrary::BuildExampleWorld(World.Get(), ForestType.Get(), CaveType.Get())))
	{
		return false;
	}

	for (const int32 WorldSeed : { 1, 77, 4242 })
	{
		const FMapForgeRolledWorld Rolled = World->Roll(WorldSeed);
		TArray<const FMapForgeRolledNode*> ForestSides;
		for (const FMapForgeRolledNode& Node : Rolled.Nodes)
		{
			if (Node.Parent == TEXT("Forest"))
			{
				ForestSides.Add(&Node);
			}
		}
		if (!TestEqual(FString::Printf(TEXT("World seed %d: the Forest has one side area"), WorldSeed), ForestSides.Num(), 1))
		{
			continue;
		}
		const FMapForgeRolledNode& Cave = *ForestSides[0];
		TestTrue(TEXT("It is the cave"), Cave.MapType == CaveType.Get());
		const FMapForgeRolledLink* In = Rolled.FindLink(TEXT("Forest"), TEXT("Side"));
		const FMapForgeRolledLink* Out = Rolled.FindLink(Cave.Id, TEXT("Entry"));
		TestTrue(TEXT("Forest.Side leads to the cave's Entry"), In && In->ToNode == Cave.Id && In->ToPortal == TEXT("Entry"));
		TestTrue(TEXT("The cave's Entry leads back to Forest.Side"), Out && Out->ToNode == TEXT("Forest") && Out->ToPortal == TEXT("Side"));

		// Both ends exist in the generated layouts.
		const FMapForgeRolledNode* Forest = Rolled.FindNode(TEXT("Forest"));
		FMapForgeGenerateRequest ForestRequest;
		TArray<FMapForgeDiagnostic> ApplyDiagnostics;
		ForestRequest.Graph = UE::MapForge::Tests::WithValues(FMapForgeCompiler::ApplyOverrides(ForestCompiled.ToSharedRef(), Forest->VariableOverrides, ApplyDiagnostics),
			{ { TEXT("SideExitCount"), 1.0 }, { TEXT("MapSize"), 60000.0 } }); // Smaller than the default 1 km: faster.
		ForestRequest.Seed = Forest->Seed;
		ForestRequest.MapTypeId = TEXT("ForestTest");
		ForestRequest.MaxAttempts = 8;
		const FMapForgeGenerateResult ForestResult = FMapForgeExecutor::Generate(ForestRequest);
		if (TestTrue(TEXT("The Forest generates"), ForestResult.IsSuccess()))
		{
			TestNotNull(TEXT("The Forest has its Side portal"), NodeUtil::FindPortal(ForestResult.Layout.Portals, TEXT("Side")));
		}
		FMapForgeGenerateRequest CaveRequest;
		CaveRequest.Graph = FMapForgeCompiler::ApplyOverrides(CaveCompiled.ToSharedRef(), Cave.VariableOverrides, ApplyDiagnostics);
		CaveRequest.Seed = Cave.Seed;
		CaveRequest.MapTypeId = TEXT("CaveTest");
		CaveRequest.MaxAttempts = 8;
		const FMapForgeGenerateResult CaveResult = FMapForgeExecutor::Generate(CaveRequest);
		if (TestTrue(TEXT("The cave generates"), CaveResult.IsSuccess()))
		{
			const FMapPortal* Entry = NodeUtil::FindPortal(CaveResult.Layout.Portals, TEXT("Entry"));
			TestTrue(TEXT("The cave's Entry is a cave mouth"), Entry && Entry->Kind == MapForgeTags::Portal_CaveMouth);
			TestEqual(TEXT("The cave has no other exit"), CaveResult.Layout.Portals.Num(), 1);
		}
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
