#include "Algo/AnyOf.h"
#include "Algo/Reverse.h"
#include "Anchors/MapForgeAnchorHandler.h"
#include "Anchors/MapForgeDebugAnchorHandler.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Examples/MapForgeExampleLibrary.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeMapType.h"
#include "MapForgeSettings.h"
#include "MapForgeSubsystem.h"
#include "MapForgeTestPrefab.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"
#include "UObject/UObjectGlobals.h"
#include "Misc/ScopeExit.h"
#include "Realization/MapForgeCutawayComponent.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_Anchors.h"
#include "Realization/MapForgeRealizer_Portals.h"
#include "Realization/MapForgeRealizer_RoomKit.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "Realization/MapForgeTheme.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Rooms/MapForgeRoomPlacement.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgeRaster.h"
#include "World/MapForgePortal.h"
#include "World/MapForgeTravelComponent.h"
#include "World/MapForgeWorldAsset.h"

AMapForgeTestRoomPrefab::AMapForgeTestRoomPrefab()
{
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Floor = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Floor"));
	Floor->SetupAttachment(RootComponent);
	Floor->SetRelativeTransform(FTransform(FRotator::ZeroRotator, FVector(0.0, 0.0, -10.0), FVector(4.0, 4.0, 0.2)));
	Wall = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Wall"));
	Wall->SetupAttachment(RootComponent);
	Wall->SetRelativeTransform(FTransform(FRotator::ZeroRotator, FVector(-100.0, 0.0, 200.0), FVector(0.5, 4.0, 4.0)));
}

void AMapForgeTestRoomPrefab::PostActorCreated()
{
	Super::PostActorCreated();
	// Before the components register (and build their collision).
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, TEXT("/MapForge/Materials/M_MapForge_CaveWall.M_MapForge_CaveWall"));
	for (UStaticMeshComponent* Component : { Floor.Get(), Wall.Get() })
	{
		Component->SetStaticMesh(Cube);
		if (Material)
		{
			Component->SetMaterial(0, Material);
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::RoomTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** The example crypt kit (every module, cap and door is AMapForgeTestRoomPrefab), its graph and Map Type. */
	struct FCryptSetup
	{
		explicit FCryptSetup(FAutomationTestBase& Test)
		{
			Kit = TStrongObjectPtr<UMapForgeRoomKit>(NewObject<UMapForgeRoomKit>(GetTransientPackage()));
			TArray<UMapForgeRoomModule*> Modules;
			const UEnum* Enum = StaticEnum<EMapForgeExampleRoom>();
			for (int32 I = 0; I < Enum->NumEnums() - 1; ++I)
			{
				UMapForgeRoomModule* Module = NewObject<UMapForgeRoomModule>(GetTransientPackage(), *Enum->GetNameStringByIndex(I));
				Test.TestTrue(FString::Printf(TEXT("Module %s builds"), *Module->GetName()),
					UMapForgeExampleLibrary::BuildCryptExampleModule(Module, EMapForgeExampleRoom(Enum->GetValueByIndex(I)), AMapForgeTestRoomPrefab::StaticClass()));
				Modules.Add(Module);
				ModuleRefs.Add(TStrongObjectPtr<UMapForgeRoomModule>(Module));
			}
			Test.TestTrue(TEXT("Kit builds"), UMapForgeExampleLibrary::BuildCryptExampleKit(Kit.Get(), Modules, AMapForgeTestRoomPrefab::StaticClass(), AMapForgeTestRoomPrefab::StaticClass()));
			Graph = TStrongObjectPtr<UMapForgeGraph>(NewObject<UMapForgeGraph>(GetTransientPackage()));
			Test.TestTrue(TEXT("Crypt graph builds"), UMapForgeExampleLibrary::BuildCryptExampleGraph(Graph.Get(), Kit.Get(), /*bEditorLayout*/ false));
			TArray<FMapForgeDiagnostic> Diagnostics;
			Compiled = Graph->Compile(Diagnostics);
			for (const FMapForgeDiagnostic& D : Diagnostics)
			{
				if (D.Severity != EMapForgeSeverity::Info)
				{
					Test.AddInfo(D.ToString());
				}
			}
			Test.TestTrue(TEXT("Crypt graph compiles"), Compiled.IsValid());
			Test.TestFalse(TEXT("Crypt graph compiles without warnings"), Diagnostics.ContainsByPredicate([](const FMapForgeDiagnostic& D) { return D.Severity != EMapForgeSeverity::Info; }));
			TArray<FString> Errors, Warnings;
			Rooms::SnapshotKit(*Kit, KitData, Errors, Warnings);

			Theme = TStrongObjectPtr<UMapForgeTheme>(NewObject<UMapForgeTheme>(GetTransientPackage()));
			Handlers = TStrongObjectPtr<UMapForgeAnchorHandlerSet>(NewObject<UMapForgeAnchorHandlerSet>(GetTransientPackage()));
			UMapForgeExampleLibrary::BuildExampleDebugHandlerSet(Handlers.Get());
			MapType = TStrongObjectPtr<UMapForgeMapType>(NewObject<UMapForgeMapType>(GetTransientPackage()));
			Test.TestTrue(TEXT("Crypt Map Type configures"), UMapForgeExampleLibrary::ConfigureRoomKitMapType(MapType.Get(), Graph.Get(), Theme.Get()));
			MapType->AnchorHandlers = Handlers.Get();
		}

		FMapForgeGenerateResult Run(int32 Seed, bool bParallel) const
		{
			FMapForgeGenerateRequest Request;
			Request.Graph = Compiled;
			Request.Seed = Seed;
			Request.MapTypeId = TEXT("CryptTest");
			Request.bParallel = bParallel;
			Request.MaxAttempts = 8;
			return FMapForgeExecutor::Generate(Request);
		}

		/** Room Kit, Portals and Anchors only (the realization tests that do not need the nav mesh). */
		void UseLightStack()
		{
			MapType->Realizers.RemoveAll([](const UMapForgeRealizer* R)
			{
				return !R->IsA<UMapForgeRealizer_RoomKit>() && !R->IsA<UMapForgeRealizer_Portals>() && !R->IsA<UMapForgeRealizer_Anchors>();
			});
		}

		TStrongObjectPtr<UMapForgeRoomKit> Kit;
		TArray<TStrongObjectPtr<UMapForgeRoomModule>> ModuleRefs;
		TStrongObjectPtr<UMapForgeGraph> Graph;
		TSharedPtr<const FMapForgeCompiledGraph> Compiled;
		Rooms::FKitData KitData;
		TStrongObjectPtr<UMapForgeTheme> Theme;
		TStrongObjectPtr<UMapForgeAnchorHandlerSet> Handlers;
		TStrongObjectPtr<UMapForgeMapType> MapType;
	};

	/** Footprint of a placed room in layout space. */
	TArray<FVector2D> PlacedFootprint(const Rooms::FKitData& Kit, const FMapRoomPlacement& Room)
	{
		const Rooms::FModuleData* Module = Rooms::FindModule(Kit, Room.Module);
		return Module ? Rooms::TransformPolygon(Module->Footprint, Rooms::FPose::FromTransform(Room.Transform)) : TArray<FVector2D>();
	}

	/**
	 * Independent overlap check for the example kit (rectangles at multiples of 90 degrees): the placed footprints' bounding boxes may touch but not share
	 * area.
	 * Empty if fine.
	 */
	FString CheckNoOverlaps(const Rooms::FKitData& Kit, const FMapRoomGraph& G)
	{
		TArray<FBox2D> Boxes;
		for (const FMapRoomPlacement& Room : G.Rooms)
		{
			const TArray<FVector2D> P = PlacedFootprint(Kit, Room);
			if (P.IsEmpty()) { return TEXT("a room's module is not in the kit"); }
			Boxes.Add(FBox2D(P));
		}
		for (int32 A = 0; A < Boxes.Num(); ++A)
		{
			for (int32 B = A + 1; B < Boxes.Num(); ++B)
			{
				const double DX = FMath::Min(Boxes[A].Max.X, Boxes[B].Max.X) - FMath::Max(Boxes[A].Min.X, Boxes[B].Min.X);
				const double DY = FMath::Min(Boxes[A].Max.Y, Boxes[B].Max.Y) - FMath::Max(Boxes[A].Min.Y, Boxes[B].Min.Y);
				if (DX > 1.0 && DY > 1.0)
				{
					return FString::Printf(TEXT("rooms %d and %d overlap (%.0f x %.0f cm)"), A, B, DX, DY);
				}
			}
		}
		return FString();
	}

	/**
	 * Every socket is either used by exactly one connection (both doorways at the same point, facing each other, same size) or has a wall cap in the kit.
	 * Rooms form a tree from room 0.
	 * Empty if fine.
	 */
	FString CheckSockets(const Rooms::FKitData& Kit, const FMapRoomGraph& G, int32& OutConnected, int32& OutCapped)
	{
		OutConnected = 0;
		OutCapped = 0;
		if (G.Connections.Num() != G.Rooms.Num() - 1) { return TEXT("the rooms are not a tree"); }
		TArray<TArray<int32>> UsedBy;
		UsedBy.SetNum(G.Rooms.Num());
		for (const FMapRoomConnection& C : G.Connections)
		{
			if (!G.Rooms.IsValidIndex(C.RoomA) || !G.Rooms.IsValidIndex(C.RoomB)) { return TEXT("a connection names a missing room"); }
			const Rooms::FModuleData* MA = Rooms::FindModule(Kit, G.Rooms[C.RoomA].Module);
			const Rooms::FModuleData* MB = Rooms::FindModule(Kit, G.Rooms[C.RoomB].Module);
			if (!MA || !MB || !MA->Sockets.IsValidIndex(C.SocketA) || !MB->Sockets.IsValidIndex(C.SocketB)) { return TEXT("a connection names a missing socket"); }
			FVector2D PA, DA, PB, DB;
			Rooms::GetSocketPose(*MA, G.Rooms[C.RoomA].Transform, C.SocketA, PA, DA);
			Rooms::GetSocketPose(*MB, G.Rooms[C.RoomB].Transform, C.SocketB, PB, DB);
			if (FVector2D::Distance(PA, PB) > 1.0) { return FString::Printf(TEXT("connection %d-%d: doorways %.1f cm apart"), C.RoomA, C.RoomB, FVector2D::Distance(PA, PB)); }
			if (FVector2D::DotProduct(DA, DB) > -0.999) { return FString::Printf(TEXT("connection %d-%d: doorways do not face each other"), C.RoomA, C.RoomB); }
			if (MA->Sockets[C.SocketA].SizeTag != MB->Sockets[C.SocketB].SizeTag) { return TEXT("connected sockets of different sizes"); }
			UsedBy[C.RoomA].Add(C.SocketA);
			UsedBy[C.RoomB].Add(C.SocketB);
			++OutConnected;
		}
		for (int32 R = 0; R < G.Rooms.Num(); ++R)
		{
			const Rooms::FModuleData* M = Rooms::FindModule(Kit, G.Rooms[R].Module);
			TArray<int32> Sorted = UsedBy[R];
			Sorted.Sort();
			for (int32 I = 1; I < Sorted.Num(); ++I)
			{
				if (Sorted[I] == Sorted[I - 1]) { return FString::Printf(TEXT("room %d: socket %d is used twice"), R, Sorted[I]); }
			}
			if (Sorted != G.Rooms[R].UsedSockets) { return FString::Printf(TEXT("room %d: UsedSockets does not match the connections"), R); }
			for (int32 S = 0; S < M->Sockets.Num(); ++S)
			{
				if (!Sorted.Contains(S))
				{
					if (!Kit.CappedSizes.Contains(M->Sockets[S].SizeTag)) { return FString::Printf(TEXT("room %d: socket %d has no cap"), R, S); }
					++OutCapped;
				}
			}
			if (!G.Rooms[R].PortalKey.IsNone() && (G.Rooms[R].PortalSocket == INDEX_NONE || Sorted.Contains(G.Rooms[R].PortalSocket)))
			{
				return FString::Printf(TEXT("room %d: portal %s has no free socket"), R, *G.Rooms[R].PortalKey.ToString());
			}
		}
		return FString();
	}

	/** Flood fill on the WallSDF for an agent of AgentRadius from the Entry; portals and gameplay anchors must be reached. */
	FString CheckReachability(const FMapLayout& L, double AgentRadius)
	{
		const FMapMask* Sdf = L.FindMask(WallSDFMaskName);
		const FMapPortal* Entry = NodeUtil::FindPortal(L.Portals, TEXT("Entry"));
		if (!Sdf || !Entry) { return TEXT("no WallSDF or Entry"); }
		const FMapForgeGrid Grid = FMapForgeGrid::FromMask(*Sdf);
		TArray<uint8> Walkable;
		Walkable.SetNumUninitialized(Grid.Num());
		for (int32 I = 0; I < Grid.Num(); ++I) { Walkable[I] = Sdf->Values[I] < -AgentRadius ? 1 : 0; }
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
			const int32 X = Queue[Head] % Grid.SizeX;
			const int32 Y = Queue[Head] / Grid.SizeX;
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
		for (const FMapAnchor& A : L.Anchors)
		{
			if (A.Tag == MapForgeTags::Anchor_EnemyCamp || A.Tag == MapForgeTags::Anchor_Chest || A.Tag == MapForgeTags::Anchor_BossArena)
			{
				const FString Problem = Check(NodeUtil::Pos2D(A.Transform), A.Tag.ToString());
				if (!Problem.IsEmpty()) { return Problem; }
			}
		}
		return FString();
	}

	/** A temporary game world with its MapForge subsystem. */
	struct FTestWorld
	{
		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MapForgeRoomTest"));
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());
		}

		~FTestWorld()
		{
			if (UMapForgeSubsystem* Subsystem = World->GetSubsystem<UMapForgeSubsystem>())
			{
				Subsystem->EndSession();
			}
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(/*bInformEngineOfWorld*/ false);
		}

		UWorld* World = nullptr;
	};

	AMapForgePortal* FindPortal(const AMapForgeInstance* Instance, FName Key)
	{
		const UMapForgeRealizer_Portals* Portals = Instance ? Instance->FindRealizer<UMapForgeRealizer_Portals>() : nullptr;
		for (AMapForgePortal* Portal : Portals ? Portals->GetPortals() : TConstArrayView<TObjectPtr<AMapForgePortal>>())
		{
			if (Portal->GetPortalKey() == Key)
			{
				return Portal;
			}
		}
		return nullptr;
	}

	/** Pumps game-thread tasks (async generation results) until Done or the timeout. */
	bool PumpUntil(TFunctionRef<bool()> Done, double TimeoutSeconds = 60.0)
	{
		const double End = FPlatformTime::Seconds() + TimeoutSeconds;
		while (!Done())
		{
			if (FPlatformTime::Seconds() > End)
			{
				return false;
			}
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			FPlatformProcess::Sleep(0.002f);
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeRoomModuleValidationTest, "MapForge.Rooms.ModuleValidation", UE::MapForge::RoomTests::TestFlags)
bool FMapForgeRoomModuleValidationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::RoomTests;
	FCryptSetup Setup(*this);
	TArray<FText> Errors, Warnings;
	Setup.Kit->ValidateKit(Errors, Warnings);
	TestEqual(TEXT("The example kit validates without errors"), Errors.Num(), 0);
	TestEqual(TEXT("... and without warnings"), Warnings.Num(), 0);
	for (const FText& E : Errors) { AddInfo(E.ToString()); }
	for (const FText& W : Warnings) { AddInfo(W.ToString()); }
	TestTrue(TEXT("The example kit has 6-10 modules"), Setup.Kit->Modules.Num() >= 6 && Setup.Kit->Modules.Num() <= 10);

	UMapForgeRoomModule* Module = NewObject<UMapForgeRoomModule>(GetTransientPackage());
	UMapForgeExampleLibrary::BuildCryptExampleModule(Module, EMapForgeExampleRoom::Chamber, AMapForgeTestRoomPrefab::StaticClass());
	auto Count = [Module](TArray<FText>& E, TArray<FText>& W) { E.Reset(); W.Reset(); Module->ValidateModule(E, W); return E.Num(); };
	TestEqual(TEXT("Chamber is valid"), Count(Errors, Warnings), 0);

	const FMapForgeRoomSocket Good = Module->Sockets[0];
	Module->Sockets[0].Location += FVector2D(-60.0, 0.0);
	TestTrue(TEXT("A socket 60 cm inside the footprint is an error"), Count(Errors, Warnings) > 0);
	Module->Sockets[0] = Good;
	Module->Sockets[0].Yaw += 90.f;
	TestTrue(TEXT("A socket not facing out of its edge is an error"), Count(Errors, Warnings) > 0);
	Module->Sockets[0] = Good;
	Module->Sockets[0].Width = 1500.f;
	TestTrue(TEXT("A socket wider than its edge is an error"), Count(Errors, Warnings) > 0);
	Module->Sockets[0] = Good;
	Module->Sockets[0].SizeTag = FGameplayTag();
	TestTrue(TEXT("A socket without size is an error"), Count(Errors, Warnings) > 0);
	Module->Sockets[0] = Good;

	// Issues name the item they are about (the Room Module editor highlights and selects it).
	using ESubject = FMapForgeRoomIssue::ESubject;
	auto HasIssue = [Module](ESubject Subject, int32 Index, bool bError)
	{
		TArray<FMapForgeRoomIssue> Issues;
		Module->CollectIssues(Issues);
		return Issues.ContainsByPredicate([&](const FMapForgeRoomIssue& I) { return I.Subject == Subject && I.Index == Index && I.bError == bError; });
	};
	const int32 LastSocket = Module->Sockets.Num() - 1;
	const FMapForgeRoomSocket GoodLast = Module->Sockets[LastSocket];
	Module->Sockets[LastSocket].Yaw += 90.f;
	TestTrue(TEXT("A turned socket's issue names that socket"), HasIssue(ESubject::Socket, LastSocket, true));
	Module->Sockets[LastSocket] = GoodLast;
	Module->Markers[0].Location = FVector2D(5000.0, 0.0);
	TestTrue(TEXT("An outside marker's warning names that marker"), HasIssue(ESubject::Marker, 0, false));

	// Edge helpers: a socket lies on its edge, whose outward normal is the socket's direction.
	int32 Edge = INDEX_NONE;
	double Alpha = 0.0;
	double Distance = 0.0;
	TestTrue(TEXT("FindNearestEdge finds an edge"), Module->FindNearestEdge(Good.Location, Edge, Alpha, Distance));
	TestTrue(TEXT("... the socket lies on it"), Distance <= UMapForgeRoomModule::SocketEdgeTolerance);
	TestTrue(TEXT("... its outward normal is the socket's direction"), Module->GetEdgeOutwardNormal(Edge).Equals(Good.GetDirection(), 1e-3));

	TestEqual(TEXT("A marker outside the footprint is a warning"), Count(Errors, Warnings), 0);
	TestTrue(TEXT("... reported"), Warnings.Num() > 0);
	Module->Footprint = { FVector2D(0, 0), FVector2D(100, 100), FVector2D(100, 0), FVector2D(0, 100) };
	TestTrue(TEXT("A self-intersecting footprint is an error"), Count(Errors, Warnings) > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeRoomOverlapTest, "MapForge.Rooms.PolygonOverlap", UE::MapForge::RoomTests::TestFlags)
bool FMapForgeRoomOverlapTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	auto Box = [](double X0, double Y0, double X1, double Y1) { return TArray<FVector2D>{ { X0, Y0 }, { X1, Y0 }, { X1, Y1 }, { X0, Y1 } }; };
	TestFalse(TEXT("Squares sharing an edge"), Rooms::PolygonsOverlap(Box(0, 0, 100, 100), Box(100, 0, 200, 100)));
	TestFalse(TEXT("Squares sharing a corner"), Rooms::PolygonsOverlap(Box(0, 0, 100, 100), Box(100, 100, 200, 200)));
	TestFalse(TEXT("Shifted squares sharing part of an edge"), Rooms::PolygonsOverlap(Box(0, 0, 100, 100), Box(100, 50, 200, 150)));
	TestFalse(TEXT("Apart"), Rooms::PolygonsOverlap(Box(0, 0, 100, 100), Box(300, 0, 400, 100)));
	TestTrue(TEXT("Overlapping"), Rooms::PolygonsOverlap(Box(0, 0, 100, 100), Box(50, 50, 150, 150)));
	TestTrue(TEXT("Contained"), Rooms::PolygonsOverlap(Box(0, 0, 100, 100), Box(25, 25, 75, 75)));
	TestTrue(TEXT("Identical"), Rooms::PolygonsOverlap(Box(0, 0, 100, 100), Box(0, 0, 100, 100)));
	TestTrue(TEXT("Cross without vertices inside each other"), Rooms::PolygonsOverlap(Box(-100, -10, 100, 10), Box(-10, -100, 10, 100)));
	TestTrue(TEXT("Collinear edges, 50 cm overlap"), Rooms::PolygonsOverlap(Box(0, 0, 100, 100), Box(50, 0, 150, 100)));
	TArray<FVector2D> Clockwise = Box(50, 50, 150, 150);
	Algo::Reverse(Clockwise);
	TestTrue(TEXT("Winding does not matter"), Rooms::PolygonsOverlap(Box(0, 0, 100, 100), Clockwise));
	// L shape around a square in its notch: touching only.
	const TArray<FVector2D> L = { { 0, 0 }, { 200, 0 }, { 200, 100 }, { 100, 100 }, { 100, 200 }, { 0, 200 } };
	TestFalse(TEXT("Square in the notch of an L"), Rooms::PolygonsOverlap(L, Box(100, 100, 200, 200)));
	TestTrue(TEXT("Square reaching into an L"), Rooms::PolygonsOverlap(L, Box(90, 90, 200, 200)));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCryptDeterminismTest, "MapForge.Layout.Crypt.Determinism", UE::MapForge::RoomTests::TestFlags)
bool FMapForgeCryptDeterminismTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::RoomTests;
	FCryptSetup Setup(*this);
	if (!Setup.Compiled)
	{
		return false;
	}

	constexpr int32 NumSeeds = 100;
	int32 NumFailed = 0;
	int32 TotalAttempts = 0;
	int32 MaxAttempts = 0;
	int64 TotalSteps = 0;
	int64 TotalBacktracks = 0;
	int32 MaxSteps = 0;
	int32 TotalRooms = 0;
	int32 TotalConnected = 0;
	int32 TotalCapped = 0;
	double TotalMs = 0.0;
	TSet<uint64> Hashes;
	TMap<FString, int32> FailReasons;
	for (int32 Seed = 1; Seed <= NumSeeds; ++Seed)
	{
		const FMapForgeGenerateResult A = Setup.Run(Seed, /*bParallel*/ true);
		const FMapForgeGenerateResult B = Setup.Run(Seed, /*bParallel*/ false);
		TotalMs += A.TotalMilliseconds;
		if (A.Status != EMapForgeGenerateStatus::Success && A.Status != EMapForgeGenerateStatus::Failed)
		{
			AddError(FString::Printf(TEXT("Seed %d: status %s."), Seed, GenerateStatusToString(A.Status)));
			for (const FMapForgeDiagnostic& D : A.Diagnostics)
			{
				if (D.Severity == EMapForgeSeverity::Error) { AddError(D.ToString()); }
			}
			continue;
		}
		TestEqual(FString::Printf(TEXT("Seed %d: same status parallel/serial"), Seed), int32(A.Status), int32(B.Status));
		TestEqual(FString::Printf(TEXT("Seed %d: same attempts parallel/serial"), Seed), A.Attempts, B.Attempts);
		for (const FMapForgeDiagnostic& D : A.Diagnostics)
		{
			if (D.Severity == EMapForgeSeverity::Warning && D.Attempt != INDEX_NONE && D.Attempt < A.Attempts - (A.IsSuccess() ? 1 : 0))
			{
				// Numbers vary per attempt: group by the start of the message.
				FailReasons.FindOrAdd(D.NodeTitle + TEXT(": ") + D.Message.Left(40))++;
			}
		}
		if (!A.IsSuccess())
		{
			++NumFailed;
			continue;
		}
		const FMapLayout& L = A.Layout;
		TotalAttempts += A.Attempts;
		MaxAttempts = FMath::Max(MaxAttempts, A.Attempts);
		TotalSteps += L.Rooms.PlacementSteps;
		TotalBacktracks += L.Rooms.PlacementBacktracks;
		MaxSteps = FMath::Max(MaxSteps, L.Rooms.PlacementSteps);
		TotalRooms += L.Rooms.Rooms.Num();
		Hashes.Add(L.Header.LayoutHash);
		if (L.Header.LayoutHash != B.Layout.Header.LayoutHash)
		{
			AddError(FString::Printf(TEXT("Seed %d: hash %s != %s"), Seed, *LayoutHashToString(L.Header.LayoutHash), *LayoutHashToString(B.Layout.Header.LayoutHash)));
		}
		if (!L.Rooms.IsPlaced())
		{
			AddError(FString::Printf(TEXT("Seed %d: the layout has no placed room graph"), Seed));
			continue;
		}
		int32 Connected = 0, Capped = 0;
		for (const FString& Problem : { CheckNoOverlaps(Setup.KitData, L.Rooms), CheckSockets(Setup.KitData, L.Rooms, Connected, Capped), CheckReachability(L, 40.0) })
		{
			if (!Problem.IsEmpty())
			{
				AddError(FString::Printf(TEXT("Seed %d: %s"), Seed, *Problem));
			}
		}
		TotalConnected += Connected;
		TotalCapped += Capped;
		TestNotNull(FString::Printf(TEXT("Seed %d: Entry portal"), Seed), NodeUtil::FindPortal(L.Portals, TEXT("Entry")));
		TestNotNull(FString::Printf(TEXT("Seed %d: MainExit portal"), Seed), NodeUtil::FindPortal(L.Portals, TEXT("MainExit")));
		TestTrue(FString::Printf(TEXT("Seed %d: a boss room"), Seed), L.Rooms.Rooms.ContainsByPredicate([](const FMapRoomPlacement& R) { return R.Role == MapForgeTags::Room_Boss; }));
		TestTrue(FString::Printf(TEXT("Seed %d: a player start"), Seed), L.Anchors.ContainsByPredicate([](const FMapAnchor& X) { return X.Tag == MapForgeTags::Anchor_PlayerStart; }));
		TestTrue(FString::Printf(TEXT("Seed %d: the WallSDF is in the layout"), Seed), L.FindMask(WallSDFMaskName) != nullptr);
	}

	const int32 NumOk = NumSeeds - NumFailed;
	TestEqual(TEXT("Distinct hashes for distinct seeds"), Hashes.Num(), NumOk);
	TestTrue(TEXT("At least 95% of seeds pass validation"), NumOk >= 95);
	AddInfo(FString::Printf(TEXT("Crypt: %d/%d seeds passed, attempts mean %.2f max %d, %.1f rooms per crypt, mean time %.1f ms."),
		NumOk, NumSeeds, NumOk > 0 ? double(TotalAttempts) / NumOk : 0.0, MaxAttempts, NumOk > 0 ? double(TotalRooms) / NumOk : 0.0, TotalMs / NumSeeds));
	AddInfo(FString::Printf(TEXT("Placement (successful attempt): steps mean %.1f max %d, backtracks mean %.2f; sockets: %d connected, %d capped."),
		NumOk > 0 ? double(TotalSteps) / NumOk : 0.0, MaxSteps, NumOk > 0 ? double(TotalBacktracks) / NumOk : 0.0, TotalConnected, TotalCapped));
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeRoomKitRealizeTest, "MapForge.Realization.RoomKit.Realize", UE::MapForge::RoomTests::TestFlags)
bool FMapForgeRoomKitRealizeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::RoomTests;
	FCryptSetup Setup(*this);
	if (!Setup.Compiled)
	{
		return false;
	}
	TestTrue(TEXT("Room Kit comes first in the crypt stack"), !Setup.MapType->Realizers.IsEmpty() && Setup.MapType->Realizers[0]->IsA<UMapForgeRealizer_RoomKit>());
	TestFalse(TEXT("The crypt stack has no terrain"), Setup.MapType->Realizers.ContainsByPredicate([](const UMapForgeRealizer* R) { return R->IsA<UMapForgeRealizer_Terrain>(); }));
	Setup.UseLightStack();

	const TSharedPtr<FMapForgeGenerateResult> Result = MakeShared<FMapForgeGenerateResult>(Setup.Run(7, /*bParallel*/ true));
	if (!TestTrue(TEXT("Seed 7 generates"), Result->IsSuccess()))
	{
		return false;
	}
	const FMapLayout& Layout = Result->Layout;

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	const FTransform Origin(FVector(4000.0, -2000.0, 300.0));
	AMapForgeInstance* Instance = World->SpawnActor<AMapForgeInstance>(AMapForgeInstance::StaticClass(), Origin, Params);
	ON_SCOPE_EXIT
	{
		Instance->Teardown();
		Instance->Destroy();
	};
	FMapForgeRealizeOptions Options;
	Options.BudgetMilliseconds = 0.f;
	Options.MaxStage = EMapForgeRealizerStage::Full;
	TestTrue(TEXT("Realization starts"), Instance->StartRealization(TSharedPtr<const FMapLayout>(Result, &Result->Layout), *Setup.MapType, Options));
	if (!TestTrue(TEXT("Realization finishes"), Instance->FinishRealizationBlocking(60.0)))
	{
		return false;
	}
	const UMapForgeRealizer_RoomKit* Kit = Instance->FindRealizer<UMapForgeRealizer_RoomKit>();
	if (!TestNotNull(TEXT("Room Kit realizer"), Kit))
	{
		return false;
	}
	using EPiece = UMapForgeRealizer_RoomKit::EPieceKind;
	int32 Unused = 0;
	for (const FMapRoomPlacement& Room : Layout.Rooms.Rooms)
	{
		Unused += Rooms::FindModule(Setup.KitData, Room.Module)->Sockets.Num() - Room.UsedSockets.Num();
	}
	TestEqual(TEXT("One prefab per room"), Kit->GetSpawnedCount(EPiece::Room), Layout.Rooms.Rooms.Num());
	TestEqual(TEXT("One wall cap per unused socket"), Kit->GetSpawnedCount(EPiece::Cap), Unused);
	TestEqual(TEXT("One door frame per connection"), Kit->GetSpawnedCount(EPiece::Door), Layout.Rooms.Connections.Num());
	const TArray<FIntPoint> Chunks = Kit->GetChunkKeys();
	int32 InChunks = 0;
	for (const FIntPoint& Chunk : Chunks) { InChunks += Kit->GetChunkActors(Chunk).Num(); }
	TestTrue(TEXT("Pieces are keyed by chunk"), !Chunks.IsEmpty());
	TestEqual(TEXT("Every spawned piece is in one chunk"), InChunks, Kit->GetSpawnedActors().Num());
	AddInfo(FString::Printf(TEXT("%d rooms, %d caps, %d doors in %d chunk(s)."), Kit->GetSpawnedCount(EPiece::Room), Kit->GetSpawnedCount(EPiece::Cap),
		Kit->GetSpawnedCount(EPiece::Door), Chunks.Num()));

	// Room actors stand at their placements (instance transform applied).
	bool bAllPlaced = true;
	for (int32 R = 0; R < Layout.Rooms.Rooms.Num(); ++R)
	{
		const FVector Expected = Origin.TransformPosition(Layout.Rooms.Rooms[R].Transform.GetLocation());
		bAllPlaced &= Algo::AnyOf(Kit->GetSpawnedActors(), [&Expected](const AActor* A) { return A && FVector::Dist(A->GetActorLocation(), Expected) < 1.0; });
	}
	TestTrue(TEXT("Every room actor stands at its placement"), bAllPlaced);

	// The cut-away drives the wall material of the pieces.
	UMapForgeCutawayComponent* Cutaway = Kit->GetCutaway();
	if (TestNotNull(TEXT("Cut-away component in a game world"), Cutaway))
	{
		TestEqual(TEXT("One shared dynamic wall material"), Cutaway->Materials.Num(), 1);
		TestEqual(TEXT("Two occluders per piece (slab and wall)"), Cutaway->Occluders.Num(), 2 * Kit->GetSpawnedActors().Num());
	}

	// Something solid stands behind the Entry portal (the capped socket).
	const FMapPortal* Entry = NodeUtil::FindPortal(Layout.Portals, TEXT("Entry"));
	if (TestNotNull(TEXT("Entry portal"), Entry))
	{
		const FVector2D P = NodeUtil::Pos2D(Entry->Transform);
		const FVector2D Back = -NodeUtil::Forward2D(Entry->Transform);
		const FVector Start = Origin.TransformPosition(FVector(P.X, P.Y, 100.0));
		const FVector End = Origin.TransformPosition(FVector(P.X + Back.X * 600.0, P.Y + Back.Y * 600.0, 100.0));
		FHitResult Hit;
		const bool bHit = World->LineTraceSingleByChannel(Hit, Start, End, ECC_Pawn);
		TestTrue(TEXT("A wall cap stands behind the Entry"), bHit && Hit.GetActor() && Kit->GetSpawnedActors().Contains(Hit.GetActor()));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCryptWorldTest, "MapForge.World.CryptChain", UE::MapForge::RoomTests::TestFlags)
bool FMapForgeCryptWorldTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::RoomTests;
	TStrongObjectPtr<UMapForgeMapType> Forest(NewObject<UMapForgeMapType>(GetTransientPackage()));
	TStrongObjectPtr<UMapForgeMapType> Cave(NewObject<UMapForgeMapType>(GetTransientPackage()));
	TStrongObjectPtr<UMapForgeMapType> Crypt(NewObject<UMapForgeMapType>(GetTransientPackage()));
	TStrongObjectPtr<UMapForgeWorldAsset> World(NewObject<UMapForgeWorldAsset>(GetTransientPackage()));
	if (!TestTrue(TEXT("Example world with cave and crypt builds and validates"), UMapForgeExampleLibrary::BuildExampleWorld(World.Get(), Forest.Get(), Cave.Get(), Crypt.Get())))
	{
		return false;
	}
	for (const int32 Seed : { 1, 99, 2024 })
	{
		const FMapForgeRolledWorld Rolled = World->Roll(Seed);
		const FMapForgeRolledLink* In = Rolled.FindLink(TEXT("Forest"), TEXT("MainExit"));
		const FMapForgeRolledLink* Out = Rolled.FindLink(TEXT("Crypt"), TEXT("MainExit"));
		const FMapForgeRolledLink* Back = Rolled.FindLink(TEXT("Crypt"), TEXT("Entry"));
		TestTrue(TEXT("Forest.MainExit leads to Crypt.Entry"), In && In->ToNode == TEXT("Crypt") && In->ToPortal == TEXT("Entry"));
		TestTrue(TEXT("Crypt.MainExit leads to DeepForest.Entry"), Out && Out->ToNode == TEXT("DeepForest") && Out->ToPortal == TEXT("Entry"));
		TestTrue(TEXT("Crypt.Entry leads back to Forest.MainExit"), Back && Back->ToNode == TEXT("Forest") && Back->ToPortal == TEXT("MainExit"));
		const FMapForgeRolledNode* CryptNode = Rolled.FindNode(TEXT("Crypt"));
		TestTrue(TEXT("The crypt uses the crypt Map Type"), CryptNode && CryptNode->MapType == Crypt.Get());
		int32 Caves = 0;
		for (const FMapForgeRolledNode& Node : Rolled.Nodes)
		{
			Caves += Node.Parent == TEXT("Forest") && Node.MapType == Cave.Get() ? 1 : 0;
		}
		TestEqual(TEXT("The Forest still has its cave side area"), Caves, 1);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCryptTravelTest, "MapForge.World.CryptTravel", UE::MapForge::RoomTests::TestFlags)
bool FMapForgeCryptTravelTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::RoomTests;

	// Two players: a crypt start node (N0) whose MainExit leads to a second crypt (N1).
	FCryptSetup Setup(*this);
	if (!Setup.Compiled)
	{
		return false;
	}
	Setup.UseLightStack();
	TStrongObjectPtr<UMapForgeWorldAsset> Asset(NewObject<UMapForgeWorldAsset>(GetTransientPackage()));
	for (const TCHAR* Id : { TEXT("N0"), TEXT("N1") })
	{
		FMapForgeWorldNode& Node = Asset->Nodes.AddDefaulted_GetRef();
		Node.Id = Id;
		Node.MapType = Setup.MapType.Get();
	}
	FMapForgeWorldLink& Link = Asset->Links.AddDefaulted_GetRef();
	Link.FromNode = TEXT("N0");
	Link.FromPortal = TEXT("MainExit");
	Link.ToNode = TEXT("N1");
	Link.ToPortal = TEXT("Entry");
	Asset->StartNode = TEXT("N0");

	UMapForgeSettings* Settings = GetMutableDefault<UMapForgeSettings>();
	const float OldFade = Settings->FadeSeconds;
	Settings->FadeSeconds = 0.f;
	ON_SCOPE_EXIT { Settings->FadeSeconds = OldFade; };

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UMapForgeSubsystem* Subsystem = World->GetSubsystem<UMapForgeSubsystem>();
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Asset.Get(), 11)))
	{
		return false;
	}
	AMapForgeInstance* N0 = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	AMapForgeInstance* N1 = Subsystem->RequestInstanceBlocking(TEXT("N1"));
	if (!TestNotNull(TEXT("N0 realizes"), N0) || !TestNotNull(TEXT("N1 realizes"), N1))
	{
		return false;
	}
	const uint64 N1Hash = Subsystem->GetInstanceInfo(TEXT("N1")).LayoutHash;

	APlayerController* PCs[2];
	ADefaultPawn* Pawns[2];
	for (int32 I = 0; I < 2; ++I)
	{
		PCs[I] = World->SpawnActor<APlayerController>();
		Pawns[I] = World->SpawnActor<ADefaultPawn>(FVector(0.0, 300.0 * I, 500.0), FRotator::ZeroRotator);
		PCs[I]->Possess(Pawns[I]);
		Subsystem->EnsureTravelComponent(PCs[I]);
	}
	Subsystem->SendAllPlayersToStart();
	for (int32 I = 0; I < 2; ++I)
	{
		TestEqual(FString::Printf(TEXT("Player %d starts in N0"), I), Subsystem->GetPlayerInstance(PCs[I]), FName(TEXT("N0")));
	}

	// Both players walk to N0's MainExit (a doorway in a room) and use it.
	AMapForgePortal* Exit = FindPortal(N0, TEXT("MainExit"));
	if (!TestNotNull(TEXT("N0 has a MainExit portal"), Exit))
	{
		return false;
	}
	TestEqual(TEXT("MainExit is open"), Exit->GetPortalState(), EMapForgePortalState::Open);
	for (int32 I = 0; I < 2; ++I)
	{
		FString Reason;
		Pawns[I]->TeleportTo(Exit->GetActorLocation() + FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, false, true);
		TestTrue(FString::Printf(TEXT("Player %d uses MainExit"), I), Subsystem->UsePortal(PCs[I], Exit, Reason));
		TestEqual(FString::Printf(TEXT("Player %d is in N1"), I), Subsystem->GetPlayerInstance(PCs[I]), FName(TEXT("N1")));
	}

	// Arrivals stand on the crypt's floor: a trace down hits a room piece.
	FTransform Arrival;
	if (TestTrue(TEXT("Arrival at N1's Entry resolves"), Subsystem->GetArrivalTransform(TEXT("N1"), TEXT("Entry"), 0, Arrival)))
	{
		FHitResult Hit;
		const FVector At = Arrival.GetLocation();
		// World geometry only: the first player stands on this very spot.
		FCollisionObjectQueryParams Objects(ECC_WorldStatic);
		Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
		const bool bHit = World->LineTraceSingleByObjectType(Hit, At + FVector(0.0, 0.0, 200.0), At - FVector(0.0, 0.0, 300.0), Objects);
		const UMapForgeRealizer_RoomKit* Kit = N1->FindRealizer<UMapForgeRealizer_RoomKit>();
		TestTrue(TEXT("The Entry arrival stands on a crypt piece"), bHit && Kit && Kit->GetSpawnedActors().Contains(Hit.GetActor()));
	}

	// Enemies: debug markers for N1's enemy camps; visit one.
	TArray<AMapForgeDebugMarker*> Camps;
	for (TActorIterator<AMapForgeDebugMarker> It(World); It; ++It)
	{
		if (It->GetFlagOnVisit() == TEXT("CampVisited") && FVector::Dist2D(It->GetActorLocation(), N1->GetActorLocation()) < 50000.0)
		{
			Camps.Add(*It);
		}
	}
	if (!TestTrue(TEXT("N1 has at least two enemy camp markers"), Camps.Num() >= 2))
	{
		return false;
	}
	Camps.Sort([](const AMapForgeDebugMarker& A, const AMapForgeDebugMarker& B) { return A.GetActorLocation().X < B.GetActorLocation().X; });
	Camps[0]->Visit();
	const FVector Visited = Camps[0]->GetActorLocation();
	TestTrue(TEXT("Visiting a crypt camp sets the flag"), Subsystem->HasFlag(TEXT("N1"), TEXT("CampVisited")));

	// The client copy of N1 is the same crypt (same collision).
	const FMapForgeInstanceNetInfo Info = Subsystem->MakeNetInfo(TEXT("N1"));
	Subsystem->ClientRequestInstance(Info, [](AMapForgeInstance*) {});
	TestTrue(TEXT("Client copy generates"), PumpUntil([&] { const FMapForgeClientInstance* C = Subsystem->FindClientInstance(TEXT("N1")); return !C || C->Instance != nullptr; }));
	if (const FMapForgeClientInstance* Copy = Subsystem->FindClientInstance(TEXT("N1")); TestTrue(TEXT("Client copy spawned"), Copy && Copy->Instance))
	{
		TestTrue(TEXT("Client copy realizes"), Copy->Instance->FinishRealizationBlocking());
		Copy = Subsystem->FindClientInstance(TEXT("N1"));
		TestEqual(TEXT("Client layout hash = server's"), Copy->LayoutHash, N1Hash);
		TestEqual(TEXT("Client collision hash = server's"), Copy->CollisionHash, Subsystem->GetCollisionHash(TEXT("N1")));
	}
	{
		// Drop the copy (client teardown policy) before the server's N1 unloads below.
		const float OldTimeout = Settings->ClientCopyTimeoutSeconds;
		Settings->ClientCopyTimeoutSeconds = 0.f;
		Subsystem->SetLocalPlayerNodes(NAME_None, NAME_None);
		Subsystem->Tick(0.f);
		FPlatformProcess::Sleep(0.01f);
		Subsystem->Tick(0.f);
		Settings->ClientCopyTimeoutSeconds = OldTimeout;
		TestNull(TEXT("Client copy dropped"), Subsystem->FindClientInstance(TEXT("N1")));
	}

	// Both go back; N1 unloads and regenerates with its remembered state.
	AMapForgePortal* Back = FindPortal(N1, TEXT("Entry"));
	if (!TestNotNull(TEXT("N1 has an Entry portal"), Back))
	{
		return false;
	}
	for (int32 I = 0; I < 2; ++I)
	{
		FString Reason;
		Pawns[I]->TeleportTo(Back->GetActorLocation() + FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, false, true);
		TestTrue(FString::Printf(TEXT("Player %d goes back"), I), Subsystem->UsePortal(PCs[I], Back, Reason));
		TestEqual(FString::Printf(TEXT("Player %d is back in N0"), I), Subsystem->GetPlayerInstance(PCs[I]), FName(TEXT("N0")));
	}
	Subsystem->UnloadInstance(TEXT("N1"));
	TestEqual(TEXT("N1 unloaded"), Subsystem->GetInstanceInfo(TEXT("N1")).Lifecycle, EMapForgeInstanceLifecycle::Unloaded);
	AMapForgeInstance* Again = Subsystem->RequestInstanceBlocking(TEXT("N1"));
	if (!TestNotNull(TEXT("N1 regenerates"), Again))
	{
		return false;
	}
	TestEqual(TEXT("Same crypt after regeneration"), Subsystem->GetInstanceInfo(TEXT("N1")).LayoutHash, N1Hash);
	TestTrue(TEXT("The flag is remembered"), Subsystem->HasFlag(TEXT("N1"), TEXT("CampVisited")));
	int32 StillVisited = 0;
	for (TActorIterator<AMapForgeDebugMarker> It(World); It; ++It)
	{
		if (!It->IsActorBeingDestroyed() && It->IsVisited())
		{
			StillVisited += FVector::Dist(It->GetActorLocation(), Visited) < 1.0 ? 1 : 0;
		}
	}
	TestEqual(TEXT("The visited camp is still visited"), StillVisited, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeCryptExampleTest, "MapForge.Realization.RoomKit.CryptExample", UE::MapForge::RoomTests::TestFlags)
bool FMapForgeCryptExampleTest::RunTest(const FString& Parameters)
{
	/**
	 * The shipped crypt (/MapForge/Examples/Crypt/MFMT_Example_Crypt, Blueprint modules) with its whole realizer stack, the nav mesh included: every portal and enemy
	 * camp can be walked to from the player start.
	 */
	using namespace UE::MapForge;
	using namespace UE::MapForge::RoomTests;
	UMapForgeMapType* MapType = LoadObject<UMapForgeMapType>(nullptr, TEXT("/MapForge/Examples/Crypt/MFMT_Example_Crypt.MFMT_Example_Crypt"));
	if (!TestNotNull(TEXT("MFMT_Example_Crypt loads (run Scripts/create_example_content.py)"), MapType) || !TestNotNull(TEXT("... with its graph"), MapType->Graph.Get()))
	{
		return false;
	}
	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = MapType->Graph->Compile(Diagnostics);
	if (!TestTrue(TEXT("MFG_Example_Crypt compiles"), Compiled.IsValid()))
	{
		return false;
	}

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	FNavigationSystem::AddNavigationSystemToWorld(*World, FNavigationSystemRunMode::GameMode);
	UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
	if (!TestNotNull(TEXT("Navigation system"), NavSys))
	{
		return false;
	}
	for (const int32 Seed : { 1, 2, 3 })
	{
		FMapForgeGenerateRequest Request;
		Request.Graph = Compiled;
		Request.Seed = Seed;
		Request.MapTypeId = TEXT("CryptExample");
		Request.MaxAttempts = MapType->MaxAttempts;
		const TSharedPtr<FMapForgeGenerateResult> Result = MakeShared<FMapForgeGenerateResult>(FMapForgeExecutor::Generate(Request));
		if (!TestTrue(FString::Printf(TEXT("Seed %d generates"), Seed), Result->IsSuccess()))
		{
			continue;
		}
		const FMapLayout& Layout = Result->Layout;
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		const FTransform Origin(FVector(100000.0 * Seed, 0.0, 0.0));
		AMapForgeInstance* Instance = World->SpawnActor<AMapForgeInstance>(AMapForgeInstance::StaticClass(), Origin, Params);
		FMapForgeRealizeOptions Options;
		Options.BudgetMilliseconds = 4.f;
		Options.MaxStage = EMapForgeRealizerStage::Full;
		TestTrue(TEXT("Realization starts"), Instance->StartRealization(TSharedPtr<const FMapLayout>(Result, &Result->Layout), *MapType, Options));
		// Like the game loop: realization steps, async loading, game-thread tasks and the navigation tick.
		const double Deadline = FPlatformTime::Seconds() + 60.0;
		while (Instance->IsRealizing() && FPlatformTime::Seconds() < Deadline)
		{
			Instance->StepRealization();
			ProcessAsyncLoading(/*bUseTimeLimit*/ true, /*bUseFullTimeLimit*/ false, 0.005);
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			NavSys->Tick(1.f / 60.f);
			FPlatformProcess::Sleep(0.004f);
		}
		ON_SCOPE_EXIT
		{
			Instance->Teardown();
			Instance->Destroy();
		};
		if (!TestTrue(FString::Printf(TEXT("Seed %d realizes"), Seed), Instance->IsRealized()))
		{
			continue;
		}
		for (const FString& Message : Instance->GetStats().Messages)
		{
			AddError(FString::Printf(TEXT("Seed %d: realization warning: %s"), Seed, *Message));
		}
		const UMapForgeRealizer_RoomKit* Kit = Instance->FindRealizer<UMapForgeRealizer_RoomKit>();
		if (!TestNotNull(TEXT("Room Kit realizer"), Kit))
		{
			continue;
		}
		using EPiece = UMapForgeRealizer_RoomKit::EPieceKind;
		TestEqual(TEXT("Every room's Blueprint spawned"), Kit->GetSpawnedCount(EPiece::Room), Layout.Rooms.Rooms.Num());
		TestEqual(TEXT("Every unused socket is capped"), Kit->GetSpawnedCount(EPiece::Cap), Kit->GetPieceCount(EPiece::Cap));
		TestEqual(TEXT("Every connection has a door frame"), Kit->GetSpawnedCount(EPiece::Door), Layout.Rooms.Connections.Num());
		if (TestNotNull(TEXT("Cut-away"), Kit->GetCutaway()))
		{
			TestEqual(TEXT("The crypt wall material is cut"), Kit->GetCutaway()->Materials.Num(), 1);
			TestTrue(TEXT("Walls are occluders"), Kit->GetCutaway()->Occluders.Num() > Layout.Rooms.Rooms.Num());
		}

		const ANavigationData* NavData = NavSys->GetDefaultNavDataInstance();
		const FMapAnchor* Start = Layout.Anchors.FindByPredicate([](const FMapAnchor& A) { return A.Tag == MapForgeTags::Anchor_PlayerStart; });
		if (!TestNotNull(TEXT("Nav data"), NavData) || !TestNotNull(TEXT("Player start"), Start))
		{
			continue;
		}
		FNavLocation StartNav;
		const FVector StartWorld = Origin.TransformPosition(Start->Transform.GetLocation());
		if (!TestTrue(FString::Printf(TEXT("Seed %d: the player start is on the nav mesh"), Seed), NavSys->ProjectPointToNavigation(StartWorld, StartNav, FVector(100.0, 100.0, 200.0))))
		{
			continue;
		}
		TArray<TPair<FString, FVector>> Goals;
		for (const FMapPortal& Portal : Layout.Portals)
		{
			Goals.Add({ Portal.Key.ToString(), Origin.TransformPosition(Portal.Transform.GetLocation()) });
		}
		for (const FMapAnchor& A : Layout.Anchors)
		{
			if (A.Tag == MapForgeTags::Anchor_EnemyCamp || A.Tag == MapForgeTags::Anchor_BossArena || A.Tag == MapForgeTags::Anchor_Chest)
			{
				Goals.Add({ A.Tag.ToString(), Origin.TransformPosition(A.Transform.GetLocation()) });
			}
		}
		int32 Reached = 0;
		for (const TPair<FString, FVector>& Goal : Goals)
		{
			FPathFindingQuery Query(nullptr, *NavData, StartNav.Location, Goal.Value);
			const FPathFindingResult Path = NavSys->FindPathSync(Query);
			if (Path.IsSuccessful() && Path.Path.IsValid() && !Path.IsPartial())
			{
				++Reached;
			}
			else
			{
				AddError(FString::Printf(TEXT("Seed %d: no path from the player start to %s"), Seed, *Goal.Key));
			}
		}
		AddInfo(FString::Printf(TEXT("Seed %d: %d rooms, %d caps, %d doors; paths %d / %d; realized in %d frames."), Seed, Layout.Rooms.Rooms.Num(),
			Kit->GetSpawnedCount(EPiece::Cap), Kit->GetSpawnedCount(EPiece::Door), Reached, Goals.Num(), Instance->GetStats().Frames));
	}
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
