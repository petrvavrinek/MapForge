#include "Anchors/MapForgeAnchorHandler.h"
#include "Anchors/MapForgeDebugAnchorHandler.h"
#include "Async/TaskGraphInterfaces.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Layout/MapForgeLayoutHash.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Examples/MapForgeExampleLibrary.h"
#include "Graph/MapForgeGraph.h"
#include "MapForgeMapType.h"
#include "MapForgeSettings.h"
#include "MapForgeSubsystem.h"
#include "MapForgeTestPortal.h"
#include "Minimap/MapForgeMinimapSubsystem.h"
#include "Nodes/MapForgeNodes_Topology.h"
#include "Misc/AutomationTest.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_Anchors.h"
#include "Realization/MapForgeRealizer_Portals.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "TimerManager.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "World/MapForgeTravelComponent.h"
#include "World/MapForgeLinkConditions.h"
#include "World/MapForgeNetworkRules.h"
#include "World/MapForgePortal.h"
#include "World/MapForgeWorldAsset.h"
#include "World/MapForgeSessionSave.h"
#include "Kismet/GameplayStatics.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::WorldTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** A temporary game world with its MapForge subsystem. */
	struct FTestWorld
	{
		FTestWorld()
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MapForgeWorldTest"));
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

		UMapForgeSubsystem* Subsystem() const { return World->GetSubsystem<UMapForgeSubsystem>(); }

		UWorld* World = nullptr;
	};

	/** Overrides a settings value for the scope of a test. */
	template <typename T>
	struct TSettingScope
	{
		TSettingScope(T& InValue, T NewValue) : Value(InValue), Old(InValue) { Value = NewValue; }
		~TSettingScope() { Value = Old; }
		T& Value;
		T Old;
	};

	/** Forest example Map Type with a light stack (Terrain, Portals, Anchors) and the debug marker handlers. */
	struct FForestSetup
	{
		explicit FForestSetup(FAutomationTestBase& Test)
		{
			Graph = TStrongObjectPtr<UMapForgeGraph>(NewObject<UMapForgeGraph>(GetTransientPackage()));
			Test.TestTrue(TEXT("Forest graph builds"), UMapForgeExampleLibrary::BuildForestExampleGraph(Graph.Get(), /*bEditorLayout*/ false));
			Handlers = TStrongObjectPtr<UMapForgeAnchorHandlerSet>(NewObject<UMapForgeAnchorHandlerSet>(GetTransientPackage()));
			Test.TestTrue(TEXT("Debug handlers build"), UMapForgeExampleLibrary::BuildExampleDebugHandlerSet(Handlers.Get()));
			MapType = TStrongObjectPtr<UMapForgeMapType>(NewObject<UMapForgeMapType>(GetTransientPackage()));
			MapType->Graph = Graph.Get();
			MapType->AnchorHandlers = Handlers.Get();
			for (UClass* Class : { UMapForgeRealizer_Terrain::StaticClass(), UMapForgeRealizer_Portals::StaticClass(), UMapForgeRealizer_Anchors::StaticClass() })
			{
				MapType->Realizers.Add(NewObject<UMapForgeRealizer>(MapType.Get(), Class));
			}
			// Small maps keep the tests fast.
			MapType->VariableOverrides = FMapForgeVariableOverrides::FromNumbers(MapType->Graph, { { TEXT("MapSize"), 70000.0 }, { TEXT("RiverCount"), 0.0 } });
		}

		TStrongObjectPtr<UMapForgeGraph> Graph;
		TStrongObjectPtr<UMapForgeAnchorHandlerSet> Handlers;
		TStrongObjectPtr<UMapForgeMapType> MapType;
	};

	/** A chain of nodes A -> B -> C -> D (MainExit -> Entry), no side areas. */
	TStrongObjectPtr<UMapForgeWorldAsset> MakeChainWorld(UMapForgeMapType* MapType, int32 NumNodes)
	{
		TStrongObjectPtr<UMapForgeWorldAsset> World(NewObject<UMapForgeWorldAsset>(GetTransientPackage()));
		for (int32 I = 0; I < NumNodes; ++I)
		{
			FMapForgeWorldNode& Node = World->Nodes.AddDefaulted_GetRef();
			Node.Id = FName(*FString::Printf(TEXT("N%d"), I));
			Node.MapType = MapType;
			Node.VariableOverrides = FMapForgeVariableOverrides::FromNumbers(MapType->Graph, { { TEXT("SideExitCount"), 0.0 } });
			if (I > 0)
			{
				FMapForgeWorldLink& Link = World->Links.AddDefaulted_GetRef();
				Link.FromNode = FName(*FString::Printf(TEXT("N%d"), I - 1));
				Link.FromPortal = TEXT("MainExit");
				Link.ToNode = Node.Id;
				Link.ToPortal = TEXT("Entry");
			}
		}
		return World;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWorldRollTest, "MapForge.World.RollDeterminism", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeWorldRollTest::RunTest(const FString& Parameters)
{
	// The world's overrides are values for the variables of the Map Type's graph.
	TStrongObjectPtr<UMapForgeGraph> Graph(NewObject<UMapForgeGraph>(GetTransientPackage()));
	TestTrue(TEXT("Forest graph builds"), UMapForgeExampleLibrary::BuildForestExampleGraph(Graph.Get(), /*bEditorLayout*/ false));
	TStrongObjectPtr<UMapForgeMapType> MapType(NewObject<UMapForgeMapType>(GetTransientPackage()));
	MapType->Graph = Graph.Get();
	TStrongObjectPtr<UMapForgeWorldAsset> World(NewObject<UMapForgeWorldAsset>(GetTransientPackage()));
	if (!TestTrue(TEXT("Example world builds and validates"), UMapForgeExampleLibrary::BuildExampleWorld(World.Get(), MapType.Get())))
	{
		return false;
	}

	const FMapForgeRolledWorld A = World->Roll(1234);
	const FMapForgeRolledWorld B = World->Roll(1234);
	TestEqual(TEXT("Same seed rolls the same world"), A.ToString(), B.ToString());
	AddInfo(A.ToString());

	// Seeds per 06: Hash(WorldSeed, NodeId) for authored nodes, independent of the node's position in the asset.
	const FMapForgeRolledNode* Forest = A.FindNode(TEXT("Forest"));
	if (!TestNotNull(TEXT("Forest is rolled"), Forest))
	{
		return false;
	}
	TestEqual(TEXT("Authored seed = MakeInstanceSeed"), Forest->Seed, UE::MapForge::MakeInstanceSeed(1234, TEXT("Forest")));
	{
		TStrongObjectPtr<UMapForgeWorldAsset> Reordered(DuplicateObject(World.Get(), GetTransientPackage()));
		Algo::Reverse(Reordered->Nodes);
		const FMapForgeRolledWorld C = Reordered->Roll(1234);
		const FMapForgeRolledNode* Moved = C.FindNode(TEXT("Forest"));
		TestTrue(TEXT("Reordering nodes keeps seeds"), Moved && Moved->Seed == Forest->Seed);
		TestEqual(TEXT("Reordering nodes keeps the side areas"), C.Nodes.Num(), A.Nodes.Num());
	}
	TestNotEqual(TEXT("Another world seed gives other instance seeds"), World->Roll(1235).FindNode(TEXT("Forest"))->Seed, Forest->Seed);

	// Side areas: within the rule's range, each linked both ways, and the parent's count parameter matches.
	int32 ForestSides = 0;
	for (const FMapForgeRolledNode& Node : A.Nodes)
	{
		if (!Node.IsSideArea())
		{
			continue;
		}
		TestEqual(*FString::Printf(TEXT("%s seed = MakeSideAreaSeed"), *Node.Id.ToString()), Node.Seed, UE::MapForge::MakeSideAreaSeed(1234, Node.Parent, Node.SideIndex));
		const FMapForgeRolledLink* Back = A.FindLink(Node.Id, TEXT("Entry"));
		TestTrue(*FString::Printf(TEXT("%s links back to its parent"), *Node.Id.ToString()), Back && Back->ToNode == Node.Parent);
		if (Back)
		{
			const FMapForgeRolledLink* Down = A.FindLink(Node.Parent, Back->ToPortal);
			TestTrue(*FString::Printf(TEXT("%s is linked from %s.%s"), *Node.Id.ToString(), *Node.Parent.ToString(), *Back->ToPortal.ToString()),
				Down && Down->ToNode == Node.Id && Down->ToPortal == TEXT("Entry"));
		}
		ForestSides += Node.Parent == TEXT("Forest") ? 1 : 0;
	}
	TestTrue(TEXT("Forest rolls 1-2 side areas"), ForestSides >= 1 && ForestSides <= 2);
	const FPropertyBagPropertyDesc* CountVariable = Forest->MapType->Graph->FindVariable(TEXT("SideExitCount"));
	const FMapForgeValueRef Count = CountVariable ? Forest->VariableOverrides.Find(CountVariable->ID) : FMapForgeValueRef();
	TestTrue(TEXT("Forest's SideExitCount is the rolled count"), Count.Property && FMath::RoundToInt32(Count.ToNumber()) == ForestSides);

	// Many seeds: side counts stay in range and both sizes of the pool appear.
	TSet<int32> Counts;
	for (int32 Seed = 0; Seed < 64; ++Seed)
	{
		const FMapForgeRolledWorld W = World->Roll(Seed);
		int32 N = 0;
		for (const FMapForgeRolledNode& Node : W.Nodes)
		{
			N += Node.Parent == TEXT("Forest") ? 1 : 0;
		}
		Counts.Add(N);
	}
	TestTrue(TEXT("Over 64 seeds Forest rolls both 1 and 2 side areas, never other counts"), Counts.Num() == 2 && Counts.Contains(1) && Counts.Contains(2));

	// Locked link: conditions are carried to the forward direction only.
	const FMapForgeRolledLink* ToBoss = A.FindLink(TEXT("DeepForest"), TEXT("MainExit"));
	const FMapForgeRolledLink* FromBoss = A.FindLink(TEXT("Boss"), TEXT("Entry"));
	TestTrue(TEXT("DeepForest -> Boss is a ReadyCheck link with a condition"), ToBoss && ToBoss->Policy == EMapForgeTravelPolicy::ReadyCheck && ToBoss->Conditions.Num() == 1);
	TestTrue(TEXT("Boss -> DeepForest is open"), FromBoss && FromBoss->Conditions.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWorldSlotsTest, "MapForge.World.Slots", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeWorldSlotsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::WorldTests;
	FForestSetup Setup(*this);
	TStrongObjectPtr<UMapForgeWorldAsset> Asset = MakeChainWorld(Setup.MapType.Get(), 3);
	UMapForgeSettings* Settings = GetMutableDefault<UMapForgeSettings>();
	TSettingScope<int32> Cap(Settings->MaxLiveInstances, 2);

	FTestWorld TestWorld;
	UMapForgeSubsystem* Subsystem = TestWorld.Subsystem();
	if (!TestNotNull(TEXT("Subsystem exists in a game world"), Subsystem) || !TestTrue(TEXT("Session starts"), Subsystem->StartSession(Asset.Get(), 7)))
	{
		return false;
	}

	AMapForgeInstance* N0 = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	AMapForgeInstance* N1 = Subsystem->RequestInstanceBlocking(TEXT("N1"));
	if (!TestNotNull(TEXT("N0 realizes"), N0) || !TestNotNull(TEXT("N1 realizes"), N1))
	{
		return false;
	}
	TestEqual(TEXT("N0 gets slot 0"), N0->GetSlot(), 0);
	TestEqual(TEXT("N1 gets slot 1"), N1->GetSlot(), 1);
	TestTrue(TEXT("Slots are SlotSpacing apart"), FMath::IsNearlyEqual(FVector::Dist(N0->GetActorLocation(), N1->GetActorLocation()), Settings->SlotSpacing, 1.0));
	TestEqual(TEXT("Nobody inside: N0 is dormant"), Subsystem->GetInstanceInfo(TEXT("N0")).Lifecycle, EMapForgeInstanceLifecycle::Dormant);

	// Cap 2: a third instance unloads the least recently used dormant one (N0) and takes its slot.
	AMapForgeInstance* N2 = Subsystem->RequestInstanceBlocking(TEXT("N2"));
	if (!TestNotNull(TEXT("N2 realizes over the cap by unloading a dormant instance"), N2))
	{
		return false;
	}
	TestEqual(TEXT("N0 was unloaded"), Subsystem->GetInstanceInfo(TEXT("N0")).Lifecycle, EMapForgeInstanceLifecycle::Unloaded);
	TestEqual(TEXT("N2 reuses slot 0"), N2->GetSlot(), 0);
	TestEqual(TEXT("Two slots in use"), Subsystem->GetUsedSlots(), TArray<int32>({ 0, 1 }));

	// Travellers keep instances alive: with both live instances occupied, no slot is free.
	APlayerController* FakeA = TestWorld.World->SpawnActor<APlayerController>();
	APlayerController* FakeB = TestWorld.World->SpawnActor<APlayerController>();
	Subsystem->AddTraveller(FakeA, TEXT("N1"));
	Subsystem->SetPlayerInstance(FakeB, TEXT("N2"));
	TestEqual(TEXT("A traveller makes N1 active"), Subsystem->GetInstanceInfo(TEXT("N1")).Lifecycle, EMapForgeInstanceLifecycle::Active);
	TestEqual(TEXT("A player makes N2 active"), Subsystem->GetInstanceInfo(TEXT("N2")).Lifecycle, EMapForgeInstanceLifecycle::Active);
	AddExpectedMessage(TEXT("No slot for N0"), EAutomationExpectedMessageFlags::Contains, 1);
	TestNull(TEXT("No slot while every live instance is occupied"), Subsystem->RequestInstanceBlocking(TEXT("N0")));

	// Freeing: the traveller leaves N1, it goes dormant and can be unloaded; its slot is reused.
	Subsystem->RemoveTraveller(FakeA, TEXT("N1"));
	TestEqual(TEXT("N1 dormant again"), Subsystem->GetInstanceInfo(TEXT("N1")).Lifecycle, EMapForgeInstanceLifecycle::Dormant);
	Subsystem->UnloadInstance(TEXT("N1"));
	TestEqual(TEXT("Unloading frees slot 1"), Subsystem->GetUsedSlots(), TArray<int32>({ 0 }));
	AMapForgeInstance* N0Again = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	TestTrue(TEXT("N0 comes back in slot 1"), N0Again && N0Again->GetSlot() == 1);
	Subsystem->SetPlayerInstance(FakeB, NAME_None);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWorldRevisitTest, "MapForge.World.RevisitState", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeWorldRevisitTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::WorldTests;
	FForestSetup Setup(*this);
	TStrongObjectPtr<UMapForgeWorldAsset> Asset = MakeChainWorld(Setup.MapType.Get(), 2);
	// N0 -> N1 locked until N0 has the flag CampVisited (what visiting an enemy camp marker sets).
	FMapForgeCondition_InstanceFlag Flag;
	Flag.Flag = TEXT("CampVisited");
	Asset->Links[0].Conditions.Add(FInstancedStruct::Make(Flag));

	FTestWorld TestWorld;
	UMapForgeSubsystem* Subsystem = TestWorld.Subsystem();
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Asset.Get(), 42)))
	{
		return false;
	}
	AMapForgeInstance* Instance = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	if (!TestNotNull(TEXT("N0 realizes"), Instance))
	{
		return false;
	}
	const uint64 FirstHash = Subsystem->GetInstanceInfo(TEXT("N0")).LayoutHash;

	// Portals: MainExit leads to N1 (locked), Entry leads nowhere.
	const UMapForgeRealizer_Portals* Portals = Instance->FindRealizer<UMapForgeRealizer_Portals>();
	AMapForgePortal* Exit = nullptr;
	AMapForgePortal* Entry = nullptr;
	for (AMapForgePortal* Portal : Portals ? Portals->GetPortals() : TConstArrayView<TObjectPtr<AMapForgePortal>>())
	{
		Exit = Portal->GetPortalKey() == TEXT("MainExit") ? Portal : Exit;
		Entry = Portal->GetPortalKey() == TEXT("Entry") ? Portal : Entry;
	}
	if (!TestNotNull(TEXT("MainExit portal spawned"), Exit) || !TestNotNull(TEXT("Entry portal spawned"), Entry))
	{
		return false;
	}
	TestEqual(TEXT("MainExit leads to N1"), Exit->GetDestinationNode(), FName(TEXT("N1")));
	TestEqual(TEXT("MainExit is locked"), Exit->GetPortalState(), EMapForgePortalState::Locked);
	TestEqual(TEXT("Entry is sealed"), Entry->GetPortalState(), EMapForgePortalState::Sealed);
	const FBox SlotBox(Instance->GetActorLocation() - FVector(50000.0, 50000.0, 100000.0), Instance->GetActorLocation() + FVector(50000.0, 50000.0, 100000.0));
	TestTrue(TEXT("Portals stand in the instance's slot"), SlotBox.IsInside(Exit->GetActorLocation()));

	// Debug markers: one per enemy camp anchor. Visit one (as a player walking in would).
	TArray<AMapForgeDebugMarker*> Markers;
	for (TActorIterator<AMapForgeDebugMarker> It(TestWorld.World); It; ++It)
	{
		Markers.Add(*It);
	}
	if (!TestTrue(TEXT("Debug markers spawned for the anchors"), Markers.Num() >= 4))
	{
		return false;
	}
	const int32 MarkerCount = Markers.Num();
	// An enemy camp's marker (the handler set's EnemyCamp entry flags CampVisited); camps come first.
	Markers.StableSort([](const AMapForgeDebugMarker& A, const AMapForgeDebugMarker& B) { return A.GetFlagOnVisit() == TEXT("CampVisited") && B.GetFlagOnVisit() != TEXT("CampVisited"); });
	TestEqual(TEXT("Camp markers set CampVisited"), Markers[0]->GetFlagOnVisit(), FName(TEXT("CampVisited")));
	Markers[0]->Visit();
	const FVector VisitedLocation = Markers[0]->GetActorLocation();
	TestTrue(TEXT("Visiting a camp marker sets the flag"), Subsystem->HasFlag(TEXT("N0"), TEXT("CampVisited")));
	TestEqual(TEXT("... which opens MainExit"), Exit->GetPortalState(), EMapForgePortalState::Open);
	TestEqual(TEXT("State overlay has one element"), Subsystem->GetInstanceState(TEXT("N0"))->ElementState.Num(), 1);

	// Arrival points are on the ground inside the slot.
	FTransform Arrival;
	TestTrue(TEXT("Arrival at MainExit resolves"), Subsystem->GetArrivalTransform(TEXT("N0"), TEXT("MainExit"), 0, Arrival) && SlotBox.IsInside(Arrival.GetLocation()));

	// A loose gameplay actor (a drop) in the slot, and one far outside every slot.
	ADefaultPawn* Drop = TestWorld.World->SpawnActor<ADefaultPawn>(Arrival.GetLocation() + FVector(0.0, 0.0, 200.0), FRotator::ZeroRotator);
	ADefaultPawn* Elsewhere = TestWorld.World->SpawnActor<ADefaultPawn>(FVector(0.0, 0.0, 200.0), FRotator::ZeroRotator);

	// Unload and come back: same layout, the marker is still visited, the others are not.
	Subsystem->UnloadInstance(TEXT("N0"));
	TestEqual(TEXT("Unloaded"), Subsystem->GetInstanceInfo(TEXT("N0")).Lifecycle, EMapForgeInstanceLifecycle::Unloaded);
	TestTrue(TEXT("Loose actor in the slot is destroyed"), !IsValid(Drop) || Drop->IsActorBeingDestroyed());
	TestTrue(TEXT("Actors outside the slot stay"), IsValid(Elsewhere) && !Elsewhere->IsActorBeingDestroyed());
	int32 Left = 0;
	for (TActorIterator<AMapForgeDebugMarker> It(TestWorld.World); It; ++It)
	{
		Left += It->IsActorBeingDestroyed() ? 0 : 1;
	}
	TestEqual(TEXT("Markers are gone after unload"), Left, 0);
	AMapForgeInstance* Again = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	if (!TestNotNull(TEXT("N0 regenerates"), Again))
	{
		return false;
	}
	TestEqual(TEXT("Same layout hash after regeneration"), Subsystem->GetInstanceInfo(TEXT("N0")).LayoutHash, FirstHash);
	int32 Visited = 0;
	int32 Total = 0;
	bool bVisitedIsTheSame = false;
	for (TActorIterator<AMapForgeDebugMarker> It(TestWorld.World); It; ++It)
	{
		if (It->IsActorBeingDestroyed())
		{
			continue;
		}
		++Total;
		if (It->IsVisited())
		{
			++Visited;
			bVisitedIsTheSame = FVector::Dist(It->GetActorLocation(), VisitedLocation) < 1.0;
		}
	}
	TestEqual(TEXT("Same number of markers after regeneration"), Total, MarkerCount);
	TestEqual(TEXT("Exactly one marker is still visited"), Visited, 1);
	TestTrue(TEXT("... the one that was visited"), bVisitedIsTheSame);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWorldTravelTest, "MapForge.World.Travel", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeWorldTravelTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::WorldTests;
	FForestSetup Setup(*this);
	TStrongObjectPtr<UMapForgeWorldAsset> Asset = MakeChainWorld(Setup.MapType.Get(), 2);
	UMapForgeSettings* Settings = GetMutableDefault<UMapForgeSettings>();
	// No fade: with both instances realized up front the whole travel runs synchronously (tests cannot tick).
	TSettingScope<float> Fade(Settings->FadeSeconds, 0.f);

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UMapForgeSubsystem* Subsystem = TestWorld.Subsystem();
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Asset.Get(), 3)))
	{
		return false;
	}
	AMapForgeInstance* N0 = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	AMapForgeInstance* N1 = Subsystem->RequestInstanceBlocking(TEXT("N1"));
	if (!TestNotNull(TEXT("N0 realizes"), N0) || !TestNotNull(TEXT("N1 realizes"), N1))
	{
		return false;
	}

	APlayerController* PC = World->SpawnActor<APlayerController>();
	ADefaultPawn* Pawn = World->SpawnActor<ADefaultPawn>(FVector(0.0, 0.0, 500.0), FRotator::ZeroRotator);
	PC->Possess(Pawn);
	UMapForgeTravelComponent* Travel = Subsystem->EnsureTravelComponent(PC);

	// Session start: to the start node's PlayerStart.
	Subsystem->SendAllPlayersToStart();
	TestFalse(TEXT("Start travel completed"), Travel->IsTravelling());
	TestEqual(TEXT("Player is in N0"), Subsystem->GetPlayerInstance(PC), FName(TEXT("N0")));
	TestEqual(TEXT("N0 is active"), Subsystem->GetInstanceInfo(TEXT("N0")).Lifecycle, EMapForgeInstanceLifecycle::Active);
	TestTrue(TEXT("Pawn is in N0's slot"), FVector::Dist2D(Pawn->GetActorLocation(), N0->GetActorLocation()) < 50000.0);
	TestFalse(TEXT("Pawn is visible again"), Pawn->IsHidden());
	TestTrue(TEXT("Pawn has collision again"), Pawn->GetActorEnableCollision());

	// Walk to MainExit and use it.
	AMapForgePortal* Exit = nullptr;
	for (AMapForgePortal* Portal : N0->FindRealizer<UMapForgeRealizer_Portals>()->GetPortals())
	{
		Exit = Portal->GetPortalKey() == TEXT("MainExit") ? Portal : Exit;
	}
	if (!TestNotNull(TEXT("N0 has a MainExit portal"), Exit))
	{
		return false;
	}
	FString Reason;
	TestFalse(TEXT("Using a portal out of range is refused"), Subsystem->UsePortal(PC, Exit, Reason));
	AddInfo(FString::Printf(TEXT("Refused: %s"), *Reason));
	Pawn->TeleportTo(Exit->GetActorLocation() + FVector(100.0, 0.0, 100.0), FRotator::ZeroRotator, false, true);
	TestTrue(TEXT("Portal in range is used"), Subsystem->UsePortal(PC, Exit, Reason));
	TestFalse(TEXT("Travel completed"), Travel->IsTravelling());
	TestEqual(TEXT("Player is in N1"), Subsystem->GetPlayerInstance(PC), FName(TEXT("N1")));
	TestEqual(TEXT("N0 went dormant"), Subsystem->GetInstanceInfo(TEXT("N0")).Lifecycle, EMapForgeInstanceLifecycle::Dormant);
	TestEqual(TEXT("N1 is active"), Subsystem->GetInstanceInfo(TEXT("N1")).Lifecycle, EMapForgeInstanceLifecycle::Active);
	FTransform Arrival;
	Subsystem->GetArrivalTransform(TEXT("N1"), TEXT("Entry"), 0, Arrival);
	TestTrue(TEXT("Pawn arrived at N1's Entry arrival point"), FVector::Dist2D(Pawn->GetActorLocation(), Arrival.GetLocation()) < 10.0);
	TestTrue(TEXT("Pawn stands above the arrival ground"), Pawn->GetActorLocation().Z > Arrival.GetLocation().Z);

	// And back through N1's Entry.
	AMapForgePortal* Back = nullptr;
	for (AMapForgePortal* Portal : N1->FindRealizer<UMapForgeRealizer_Portals>()->GetPortals())
	{
		Back = Portal->GetPortalKey() == TEXT("Entry") ? Portal : Back;
	}
	if (TestNotNull(TEXT("N1 has an Entry portal"), Back))
	{
		Pawn->TeleportTo(Back->GetActorLocation() + FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, false, true);
		TestTrue(TEXT("Way back is open"), Subsystem->UsePortal(PC, Back, Reason));
		TestEqual(TEXT("Player is back in N0"), Subsystem->GetPlayerInstance(PC), FName(TEXT("N0")));
		Subsystem->GetArrivalTransform(TEXT("N0"), TEXT("MainExit"), 0, Arrival);
		TestTrue(TEXT("... next to N0's MainExit"), FVector::Dist2D(Pawn->GetActorLocation(), Arrival.GetLocation()) < 10.0);
	}

	// The class follows the destination's map type; anything else gets the plain portal.
	{
		UMapForgeRealizer_Portals* Realizer = NewObject<UMapForgeRealizer_Portals>();
		UMapForgeMapType* Cave = NewObject<UMapForgeMapType>();
		UMapForgeMapType* Other = NewObject<UMapForgeMapType>();
		UClass* Hole = AMapForgeTestPortal::StaticClass();
		Realizer->PortalClassByDestination.Add(TSoftObjectPtr<UMapForgeMapType>(Cave), TSoftClassPtr<AMapForgePortal>(Hole));
		TestTrue(TEXT("Cave link uses the hole"), Realizer->FindPortalClass(Cave) == Hole);
		TestTrue(TEXT("Another link uses the plain portal"), Realizer->FindPortalClass(Other) == AMapForgePortal::StaticClass());
		TestTrue(TEXT("A sealed portal is the plain portal"), Realizer->FindPortalClass(nullptr) == AMapForgePortal::StaticClass());
	}

	USpringArmComponent* Arm = NewObject<USpringArmComponent>(Pawn);
	Arm->bEnableCameraLag = true;
	Arm->bDoCollisionTest = false;
	Arm->SetupAttachment(Pawn->GetRootComponent());
	Arm->RegisterComponent();

	// A portal with a departure delay: the pawn waits there, frozen but visible, and leaves afterwards.
	Exit->DepartureDelay = 0.5f;
	Pawn->TeleportTo(Exit->GetActorLocation() + FVector(100.0, 0.0, 100.0), FRotator::ZeroRotator, false, true);
	TestTrue(TEXT("Portal with a delay is used"), Subsystem->UsePortal(PC, Exit, Reason));
	TestTrue(TEXT("Still leaving"), Travel->IsTravelling());
	TestFalse(TEXT("Pawn is visible during the delay"), Pawn->IsHidden());
	TestEqual(TEXT("The map stays active during the delay"), Subsystem->GetInstanceInfo(TEXT("N0")).Lifecycle, EMapForgeInstanceLifecycle::Active);
	TestFalse(TEXT("Pawn cannot be hurt during the delay"), Pawn->CanBeDamaged());
	TestTrue(TEXT("Pawn still stands at the portal"), FVector::Dist2D(Pawn->GetActorLocation(), Exit->GetActorLocation()) < 200.0);
	TestFalse(TEXT("A second use is refused"), Subsystem->UsePortal(PC, Exit, Reason));
	for (int32 I = 0; I < 3 && Travel->IsTravelling(); ++I)
	{
		++GFrameCounter; // Timers tick once per frame; the first tick only starts them.
		World->GetTimerManager().Tick(0.6f);
	}
	TestFalse(TEXT("Travel completed after the delay"), Travel->IsTravelling());
	TestEqual(TEXT("Player is in N1 again"), Subsystem->GetPlayerInstance(PC), FName(TEXT("N1")));
	TestFalse(TEXT("Pawn is visible after the arrival"), Pawn->IsHidden());
	Arm->TickComponent(0.01f, LEVELTICK_All, nullptr);
	TestTrue(TEXT("A lagging camera arrives with the pawn"),
		FVector::Dist(Arm->GetSocketLocation(USpringArmComponent::SocketName), Pawn->GetActorLocation()) < Arm->TargetArmLength + 100.0);
	return true;
}


namespace UE::MapForge::WorldTests
{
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

	AMapForgePortal* FindPortal(const AMapForgeInstance* Instance, FName Key)
	{
		for (AMapForgePortal* Portal : Instance->FindRealizer<UMapForgeRealizer_Portals>()->GetPortals())
		{
			if (Portal->GetPortalKey() == Key)
			{
				return Portal;
			}
		}
		return nullptr;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeNetSnapshotTest, "MapForge.Net.SnapshotAndCollisionHash", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeNetSnapshotTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::WorldTests;
	FForestSetup Setup(*this);
	TStrongObjectPtr<UMapForgeWorldAsset> Asset = MakeChainWorld(Setup.MapType.Get(), 2);
	FTestWorld TestWorld;
	UMapForgeSubsystem* Subsystem = TestWorld.Subsystem();
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Asset.Get(), 11)) || !TestNotNull(TEXT("N0 realizes"), Subsystem->RequestInstanceBlocking(TEXT("N0"))))
	{
		return false;
	}
	const FMapForgeInstanceNetInfo Info = Subsystem->MakeNetInfo(TEXT("N0"));
	TestTrue(TEXT("Net info is complete"), Info.IsValid() && Info.LayoutHash != 0 && Info.GraphVersion != 0);
	TestEqual(TEXT("Net info origin = slot origin"), Info.Origin, Subsystem->GetSlotOrigin(Info.Slot));
	const uint64 Collision = Subsystem->GetCollisionHash(TEXT("N0"));
	TestNotEqual(TEXT("Collision hash is computed"), Collision, uint64(0));

	// Snapshot round trip: the decoded layout is the same layout.
	int32 RawSize = 0;
	const TSharedPtr<const TArray<uint8>> Snapshot = Subsystem->GetLayoutSnapshot(TEXT("N0"), RawSize);
	if (!TestTrue(TEXT("Snapshot is built"), Snapshot.IsValid() && RawSize > 0))
	{
		return false;
	}
	AddInfo(FString::Printf(TEXT("Snapshot %d KiB compressed, %d KiB raw"), Snapshot->Num() / 1024, RawSize / 1024));
	int32 RawSize2 = 0;
	TestTrue(TEXT("Snapshot is cached"), Subsystem->GetLayoutSnapshot(TEXT("N0"), RawSize2) == Snapshot);
	FMapLayout Decoded;
	TestTrue(TEXT("Snapshot decodes"), UMapForgeSubsystem::DecompressLayout(*Snapshot, RawSize, Decoded));
	TestEqual(TEXT("Decoded header hash"), Decoded.Header.LayoutHash, Info.LayoutHash);
	TestEqual(TEXT("Decoded layout hashes the same"), UE::MapForge::ComputeLayoutHash(Decoded), Info.LayoutHash);
	bool bQuantized = Decoded.HeightField.Chunks.Num() > 0;
	for (const FMapHeightFieldChunk& Chunk : Decoded.HeightField.Chunks)
	{
		for (const float H : Chunk.Heights)
		{
			bQuantized &= H == FMath::RoundToFloat(H);
		}
	}
	TestTrue(TEXT("Generated heights are quantized to 1 cm"), bQuantized);
	{
		// Size breakdown (diagnostic).
		FMapLayout NoMasks = Decoded;
		NoMasks.Masks.Reset();
		int32 R = 0;
		const int32 WithoutMasks = UMapForgeSubsystem::CompressLayout(NoMasks, R).Num();
		AddInfo(FString::Printf(TEXT("Snapshot without masks %d KiB; masks:"), WithoutMasks / 1024));
		for (const FMapMask& Mask : Decoded.Masks)
		{
			FMapLayout One;
			One.Masks.Add(Mask);
			AddInfo(FString::Printf(TEXT("  %s %dx%d: %d KiB"), *Mask.Name.ToString(), Mask.SizeX, Mask.SizeY, UMapForgeSubsystem::CompressLayout(One, R).Num() / 1024));
		}
	}

	// Values that are not quantized still round-trip exactly (raw fallback).
	if (Decoded.HeightField.Chunks.Num() > 0 && Decoded.HeightField.Chunks[0].Heights.Num() > 0)
	{
		FMapLayout Odd = Decoded;
		Odd.HeightField.Chunks[0].Heights[0] += 0.3f;
		int32 OddRaw = 0;
		const TArray<uint8> OddSnapshot = UMapForgeSubsystem::CompressLayout(Odd, OddRaw);
		FMapLayout OddDecoded;
		TestTrue(TEXT("Unquantized layout decodes"), UMapForgeSubsystem::DecompressLayout(OddSnapshot, OddRaw, OddDecoded));
		TestEqual(TEXT("... exactly"), UE::MapForge::ComputeLayoutHash(OddDecoded), UE::MapForge::ComputeLayoutHash(Odd));
	}
	AddExpectedMessage(TEXT("ecompress"), EAutomationExpectedMessageFlags::Contains, 0); // Oodle may log the bad stream.
	TestFalse(TEXT("Truncated snapshot is refused"), UMapForgeSubsystem::DecompressLayout(TConstArrayView<uint8>(Snapshot->GetData(), Snapshot->Num() / 2), RawSize, Decoded));

	// The collision hash is relative to the instance: the same node in another slot hashes the same.
	Subsystem->UnloadInstance(TEXT("N0"));
	TestNotNull(TEXT("N1 takes slot 0"), Subsystem->RequestInstanceBlocking(TEXT("N1")));
	TestNotNull(TEXT("N0 realizes again"), Subsystem->RequestInstanceBlocking(TEXT("N0")));
	TestNotEqual(TEXT("N0 is in another slot"), Subsystem->GetInstanceInfo(TEXT("N0")).Slot, Info.Slot);
	TestEqual(TEXT("Collision hash does not depend on the slot"), Subsystem->GetCollisionHash(TEXT("N0")), Collision);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeNetClientCopyTest, "MapForge.Net.ClientCopy", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeNetClientCopyTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::WorldTests;
	FForestSetup Setup(*this);
	TStrongObjectPtr<UMapForgeWorldAsset> Asset = MakeChainWorld(Setup.MapType.Get(), 2);
	FTestWorld TestWorld;
	UMapForgeSubsystem* Subsystem = TestWorld.Subsystem();
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Asset.Get(), 5)) || !TestNotNull(TEXT("N1 realizes"), Subsystem->RequestInstanceBlocking(TEXT("N1"))))
	{
		return false;
	}
	// What a client does with ClientBeginTravel: generate + realize its own copy from the inputs only.
	FMapForgeInstanceNetInfo Info = Subsystem->MakeNetInfo(TEXT("N1"));
	Info.LayoutHash = 0; // As sent before the server finished: the client does not know the hash yet.
	AMapForgeInstance* Ready = nullptr;
	bool bCalled = false;
	Subsystem->ClientRequestInstance(Info, [&](AMapForgeInstance* Instance) { Ready = Instance; bCalled = true; });
	TestTrue(TEXT("Local generation finishes"), PumpUntil([&] { const FMapForgeClientInstance* C = Subsystem->FindClientInstance(TEXT("N1")); return !C || C->Instance != nullptr; }));
	const FMapForgeClientInstance* Copy = Subsystem->FindClientInstance(TEXT("N1"));
	if (!TestNotNull(TEXT("Client copy exists"), Copy) || !TestNotNull(TEXT("Client copy spawned"), Copy->Instance.Get()))
	{
		return false;
	}
	AMapForgeInstance* CopyActor = Copy->Instance;
	TestTrue(TEXT("Copy realizes"), CopyActor->FinishRealizationBlocking());
	Copy = Subsystem->FindClientInstance(TEXT("N1"));
	TestTrue(TEXT("Waiter called with the copy"), bCalled && Ready == CopyActor);
	TestFalse(TEXT("Copy is not replicated"), CopyActor->GetIsReplicated());
	TestNotEqual(TEXT("Copy is not the server's actor"), CopyActor, Subsystem->GetInstance(TEXT("N1")));
	TestEqual(TEXT("Copy sits at the slot origin"), CopyActor->GetActorLocation(), Subsystem->GetSlotOrigin(Info.Slot));
	TestEqual(TEXT("Client layout hash = server's"), Copy->LayoutHash, Subsystem->GetInstanceInfo(TEXT("N1")).LayoutHash);
	TestEqual(TEXT("Client collision hash = server's"), Copy->CollisionHash, Subsystem->GetCollisionHash(TEXT("N1")));
	TestTrue(TEXT("Copy is hidden while the local player is elsewhere"), CopyActor->IsContentHidden());
	Subsystem->SetLocalPlayerNodes(TEXT("N1"), NAME_None);
	TestFalse(TEXT("Copy shows once the local player is there"), CopyActor->IsContentHidden());

	// Requesting the same inputs again reuses it.
	bCalled = false;
	Subsystem->ClientRequestInstance(Info, [&](AMapForgeInstance* Instance) { Ready = Instance; bCalled = true; });
	TestTrue(TEXT("Same inputs: reused at once"), bCalled && Ready == CopyActor);

	// Hash mismatch fallback: realize from the server's snapshot.
	int32 RawSize = 0;
	const TSharedPtr<const TArray<uint8>> Snapshot = Subsystem->GetLayoutSnapshot(TEXT("N1"), RawSize);
	TSharedRef<FMapLayout> Layout = MakeShared<FMapLayout>();
	TestTrue(TEXT("Snapshot decodes"), Snapshot.IsValid() && UMapForgeSubsystem::DecompressLayout(*Snapshot, RawSize, *Layout));
	bCalled = false;
	Subsystem->ClientRealizeFromLayout(Info, Layout, [&](AMapForgeInstance* Instance) { Ready = Instance; bCalled = true; });
	Copy = Subsystem->FindClientInstance(TEXT("N1"));
	if (TestTrue(TEXT("Snapshot copy spawned"), Copy && Copy->Instance))
	{
		TestTrue(TEXT("Snapshot copy realizes"), Copy->Instance->FinishRealizationBlocking());
		Copy = Subsystem->FindClientInstance(TEXT("N1"));
		TestTrue(TEXT("Snapshot copy reported"), bCalled && Copy->bFromSnapshot);
		TestEqual(TEXT("Snapshot copy collision hash = server's"), Copy->CollisionHash, Subsystem->GetCollisionHash(TEXT("N1")));
	}

	// Client teardown policy: unused copies go after the timeout.
	UMapForgeSettings* Settings = GetMutableDefault<UMapForgeSettings>();
	TSettingScope<float> Timeout(Settings->ClientCopyTimeoutSeconds, 0.f);
	Subsystem->SetLocalPlayerNodes(NAME_None, NAME_None);
	Subsystem->Tick(0.f);
	FPlatformProcess::Sleep(0.01f);
	Subsystem->Tick(0.f);
	TestNull(TEXT("Unused copy destroyed"), Subsystem->FindClientInstance(TEXT("N1")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeNetReadyCheckTest, "MapForge.Net.ReadyCheck", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeNetReadyCheckTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::WorldTests;
	FForestSetup Setup(*this);
	TStrongObjectPtr<UMapForgeWorldAsset> Asset = MakeChainWorld(Setup.MapType.Get(), 2);
	Asset->Links[0].Policy = EMapForgeTravelPolicy::ReadyCheck;
	UMapForgeSettings* Settings = GetMutableDefault<UMapForgeSettings>();
	TSettingScope<float> Fade(Settings->FadeSeconds, 0.f);

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UMapForgeSubsystem* Subsystem = TestWorld.Subsystem();
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Asset.Get(), 9)))
	{
		return false;
	}
	AMapForgeInstance* N0 = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	if (!TestNotNull(TEXT("N0 realizes"), N0) || !TestNotNull(TEXT("N1 realizes"), Subsystem->RequestInstanceBlocking(TEXT("N1"))))
	{
		return false;
	}
	APlayerController* PCs[2];
	for (int32 I = 0; I < 2; ++I)
	{
		PCs[I] = World->SpawnActor<APlayerController>();
		PCs[I]->Possess(World->SpawnActor<ADefaultPawn>(FVector(0.0, 300.0 * I, 500.0), FRotator::ZeroRotator));
		Subsystem->EnsureTravelComponent(PCs[I]);
	}
	Subsystem->SendAllPlayersToStart();
	TestTrue(TEXT("Both start in N0"), Subsystem->GetPlayerInstance(PCs[0]) == TEXT("N0") && Subsystem->GetPlayerInstance(PCs[1]) == TEXT("N0"));

	AMapForgePortal* Exit = FindPortal(N0, TEXT("MainExit"));
	if (!TestNotNull(TEXT("MainExit portal"), Exit))
	{
		return false;
	}
	PCs[0]->GetPawn()->TeleportTo(Exit->GetActorLocation() + FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator, false, true);
	FString Reason;

	// Declined: nobody travels.
	TestTrue(TEXT("Portal use starts a ready check"), Subsystem->UsePortal(PCs[0], Exit, Reason));
	TestTrue(TEXT("Ready check running"), Subsystem->IsReadyCheckRunning());
	TestTrue(TEXT("The other player was asked"), PCs[1]->FindComponentByClass<UMapForgeTravelComponent>()->IsReadyCheckPending());
	TestFalse(TEXT("Second use refused while it runs"), Subsystem->UsePortal(PCs[0], Exit, Reason));
	TestFalse(TEXT("Nobody travels yet"), PCs[0]->FindComponentByClass<UMapForgeTravelComponent>()->IsTravelling());
	PCs[1]->FindComponentByClass<UMapForgeTravelComponent>()->AnswerReadyCheck(false);
	TestFalse(TEXT("Decline ends it"), Subsystem->IsReadyCheckRunning());
	TestTrue(TEXT("Both still in N0"), Subsystem->GetPlayerInstance(PCs[0]) == TEXT("N0") && Subsystem->GetPlayerInstance(PCs[1]) == TEXT("N0"));

	// Accepted: the whole party travels.
	TestTrue(TEXT("Portal use starts another ready check"), Subsystem->UsePortal(PCs[0], Exit, Reason));
	PCs[1]->FindComponentByClass<UMapForgeTravelComponent>()->AnswerReadyCheck(true);
	TestFalse(TEXT("Accept ends it"), Subsystem->IsReadyCheckRunning());
	TestEqual(TEXT("Instigator in N1"), Subsystem->GetPlayerInstance(PCs[0]), FName(TEXT("N1")));
	TestEqual(TEXT("Other player pulled to N1"), Subsystem->GetPlayerInstance(PCs[1]), FName(TEXT("N1")));
	TestTrue(TEXT("Arrivals are spread"), FVector::Dist2D(PCs[0]->GetPawn()->GetActorLocation(), PCs[1]->GetPawn()->GetActorLocation()) > 50.0);

	// Relevancy of the replicated instance follows membership.
	TestTrue(TEXT("N1 relevant to its players"), Subsystem->IsInstanceRelevantTo(TEXT("N1"), PCs[1]));
	TestFalse(TEXT("N0 not relevant to them anymore"), Subsystem->IsInstanceRelevantTo(TEXT("N0"), PCs[1]));
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWorldDottedNodeTest, "MapForge.World.DottedNodeId", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeWorldDottedNodeTest::RunTest(const FString& Parameters)
{
	// Side areas are named "Parent.ChoiceN". PCG keeps its generated components as soft object paths: those must resolve.
	using namespace UE::MapForge::WorldTests;
	// The shipped example Map Type: its stack includes PCG scatter, which is what broke on such names.
	UMapForgeMapType* MapType = LoadObject<UMapForgeMapType>(nullptr, TEXT("/MapForge/Examples/Forest/MFMT_Example_Forest.MFMT_Example_Forest"));
	if (!TestNotNull(TEXT("Example Map Type loads"), MapType))
	{
		return false;
	}
	TStrongObjectPtr<UMapForgeWorldAsset> Asset = MakeChainWorld(MapType, 1);
	Asset->Nodes[0].Id = TEXT("Forest.Cave1");
	// The example's Cave side area.
	Asset->Nodes[0].VariableOverrides.Append(FMapForgeVariableOverrides::FromNumbers(MapType->Graph, { { TEXT("MapSize"), 60000.0 }, { TEXT("CampCount"), 4.0 }, { TEXT("RiverCount"), 0.0 } }));
	FTestWorld TestWorld;
	UMapForgeSubsystem* Subsystem = TestWorld.Subsystem();
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Asset.Get(), 2)))
	{
		return false;
	}
	AMapForgeInstance* Instance = Subsystem->RequestInstanceBlocking(TEXT("Forest.Cave1"));
	if (!TestNotNull(TEXT("Instance realizes"), Instance))
	{
		return false;
	}
	TestFalse(TEXT("Object name has no '.'"), Instance->GetName().Contains(TEXT(".")));
	int32 ScatterInstances = 0;
	TInlineComponentArray<UInstancedStaticMeshComponent*> ISMs(Instance);
	for (const UInstancedStaticMeshComponent* ISM : ISMs)
	{
		ScatterInstances += ISM->GetInstanceCount();
	}
	AddInfo(FString::Printf(TEXT("%d ISM components, %d instances"), ISMs.Num(), ScatterInstances));
	TestTrue(TEXT("PCG scattered into the instance"), ScatterInstances > 0);
	TestEqual(TEXT("World node keeps the id"), Instance->GetWorldNode(), FName(TEXT("Forest.Cave1")));
	UInstancedStaticMeshComponent* Component = NewObject<UInstancedStaticMeshComponent>(Instance, TEXT("HISM_Test"));
	Component->RegisterComponent();
	/**
	 * In PIE, soft pointers always resolve by path (no cached pointer).
	 * PCG keeps its generated components as soft pointers: with a '.' in the instance's name the path did not resolve and PCG asserted (crash travelling to a
	 * side area in PIE).
	 * Resolve by path, as PIE does.
	 */
	TestTrue(TEXT("Path of a component of the instance resolves"), FSoftObjectPath(Component).ResolveObject() == Component);
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeTravelExampleTest, "MapForge.World.TravelExample", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeTravelExampleTest::RunTest(const FString& Parameters)
{
	// The shipped travel example (/MapForge/Examples/Travel): every map of the world realizes, for several seeds, with the portals the example describes.
	using namespace UE::MapForge::WorldTests;
	UMapForgeWorldAsset* Asset = LoadObject<UMapForgeWorldAsset>(nullptr, TEXT("/MapForge/Examples/Travel/MFW_Travel.MFW_Travel"));
	if (!TestNotNull(TEXT("MFW_Travel loads (run Scripts/create_travel_example.py)"), Asset))
	{
		return false;
	}
	TArray<FString> Errors, Warnings;
	Asset->Validate(Errors, Warnings);
	TestEqual(TEXT("World validates"), FString::Join(Errors, TEXT("; ")), FString());

	for (const int32 Seed : { 1, 2, 3, 4, 5 })
	{
		FTestWorld TestWorld;
		UMapForgeSubsystem* Subsystem = TestWorld.Subsystem();
		if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Asset, Seed)))
		{
			return false;
		}
		TestNotNull(TEXT("Meadow rolled its side area"), Subsystem->GetRolledWorld().FindNode(TEXT("Meadow.Hollow0")));
		for (const FMapForgeRolledNode& Node : Subsystem->GetRolledWorld().Nodes)
		{
			const double Start = FPlatformTime::Seconds();
			AMapForgeInstance* Instance = Subsystem->RequestInstanceBlocking(Node.Id);
			if (!TestNotNull(*FString::Printf(TEXT("Seed %d: %s realizes"), Seed, *Node.Id.ToString()), Instance))
			{
				continue;
			}
			const FVector2D Size = Instance->GetLayout()->Header.Bounds.GetSize();
			TestTrue(*FString::Printf(TEXT("%s is at most 60 m (%.0f x %.0f cm)"), *Node.Id.ToString(), Size.X, Size.Y), Size.X <= 6000.5 && Size.Y <= 6000.5);
			TMap<FName, EMapForgePortalState> Portals;
			for (const AMapForgePortal* Portal : Instance->FindRealizer<UMapForgeRealizer_Portals>()->GetPortals())
			{
				Portals.Add(Portal->GetPortalKey(), Portal->GetPortalState());
			}
			AddInfo(FString::Printf(TEXT("Seed %d: %s in %.0f ms, %d portal(s)"), Seed, *Node.Id.ToString(), (FPlatformTime::Seconds() - Start) * 1000.0, Portals.Num()));
			if (Node.Id == TEXT("Hub"))
			{
				TestEqual(TEXT("Hub: MainExit open"), Portals.FindRef(TEXT("MainExit")), EMapForgePortalState::Open);
				TestEqual(TEXT("Hub: Side0 open"), Portals.FindRef(TEXT("Side0")), EMapForgePortalState::Open);
				TestEqual(TEXT("Hub: Side1 locked until a camp is visited"), Portals.FindRef(TEXT("Side1")), EMapForgePortalState::Locked);
				TestEqual(TEXT("Hub: Entry open (from Arena)"), Portals.FindRef(TEXT("Entry")), EMapForgePortalState::Open);
			}
			else if (Node.Id == TEXT("Grove"))
			{
				TestEqual(TEXT("Grove: MainExit sealed"), Portals.FindRef(TEXT("MainExit")), EMapForgePortalState::Sealed);
			}
			else if (Node.Id == TEXT("Meadow"))
			{
				TestTrue(TEXT("Meadow: Side portal"), Portals.Contains(TEXT("Side")));
			}
			Subsystem->UnloadInstance(Node.Id);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWorldSaveLoadTest, "MapForge.World.SaveLoad", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeWorldSaveLoadTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::WorldTests;
	FForestSetup Setup(*this);
	TStrongObjectPtr<UMapForgeWorldAsset> Asset = MakeChainWorld(Setup.MapType.Get(), 2);
	UMapForgeSettings* Settings = GetMutableDefault<UMapForgeSettings>();
	TSettingScope<float> Fade(Settings->FadeSeconds, 0.f);

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UMapForgeSubsystem* Subsystem = TestWorld.Subsystem();
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Asset.Get(), 42)))
	{
		return false;
	}
	AMapForgeInstance* N0 = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	if (!TestNotNull(TEXT("N0 realizes"), N0))
	{
		return false;
	}
	APlayerController* PC = World->SpawnActor<APlayerController>();
	ADefaultPawn* Pawn = World->SpawnActor<ADefaultPawn>(FVector(0.0, 0.0, 500.0), FRotator::ZeroRotator);
	PC->Possess(Pawn);
	UMapForgeTravelComponent* Travel = Subsystem->EnsureTravelComponent(PC);
	Subsystem->SendAllPlayersToStart();
	if (!TestEqual(TEXT("Player is in N0"), Subsystem->GetPlayerInstance(PC), FName(TEXT("N0"))))
	{
		return false;
	}

	// Change the world: visit a camp marker (element state + flag), flag N1, walk somewhere.
	AMapForgeDebugMarker* Camp = nullptr;
	for (TActorIterator<AMapForgeDebugMarker> It(World); It; ++It)
	{
		Camp = It->GetFlagOnVisit() == TEXT("CampVisited") ? *It : Camp;
	}
	if (!TestNotNull(TEXT("N0 has a camp marker"), Camp))
	{
		return false;
	}
	Camp->Visit();
	Subsystem->SetFlag(TEXT("N1"), TEXT("ShrineVisited"));
	const FMapForgeId CampId = Subsystem->GetInstanceState(TEXT("N0"))->ElementState.CreateConstIterator()->Key;
	const FVector WalkedTo = Pawn->GetActorLocation() + FVector(320.0, -210.0, 15.0);
	Pawn->TeleportTo(WalkedTo, FRotator(0.0, 37.0, 0.0), false, true);
	const FTransform LocalPawn = Pawn->GetActorTransform().GetRelativeTransform(N0->GetActorTransform());

	// Export, and round-trip through a save game object in memory (what SaveSessionToSlot writes).
	FMapForgeSessionSave Exported;
	if (!TestTrue(TEXT("Session exports"), Subsystem->ExportSession(Exported)))
	{
		return false;
	}
	TestEqual(TEXT("Every node is saved"), Exported.Nodes.Num(), 2);
	TestEqual(TEXT("One player is saved"), Exported.Players.Num(), 1);
	TestTrue(TEXT("... with a location"), Exported.Players.Num() == 1 && Exported.Players[0].bHasLocation);
	UMapForgeSaveGame* SaveGame = NewObject<UMapForgeSaveGame>();
	SaveGame->Session = Exported;
	TArray<uint8> Bytes;
	TestTrue(TEXT("Save game serializes"), UGameplayStatics::SaveGameToMemory(SaveGame, Bytes));
	const UMapForgeSaveGame* Loaded = Cast<UMapForgeSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	if (!TestNotNull(TEXT("Save game deserializes"), Loaded))
	{
		return false;
	}
	const FMapForgeSessionSave Save = Loaded->Session;
	TestEqual(TEXT("World seed survives"), Save.WorldSeed, 42);
	TestEqual(TEXT("World hash survives"), Save.WorldHash, Exported.WorldHash);
	const FInstancedStruct* SavedCamp = Save.Nodes.Num() == 2 ? Save.Nodes[0].State.ElementState.Find(CampId) : nullptr;
	TestTrue(TEXT("Camp state survives with its struct type"), SavedCamp && SavedCamp->GetPtr<FMapForgeDebugMarkerState>() && SavedCamp->Get<FMapForgeDebugMarkerState>().bVisited);

	// Another session runs when the save is loaded; a node that no longer exists is dropped.
	Subsystem->EndSession();
	TestTrue(TEXT("Other session starts"), Subsystem->StartSession(Asset.Get(), 7));
	FMapForgeSessionSave WithGone = Save;
	FMapForgeSavedNode& Gone = WithGone.Nodes.AddDefaulted_GetRef();
	Gone.Id = TEXT("Gone");
	Gone.State.Flags.Add(TEXT("Lost"));
	AddExpectedMessage(TEXT("no longer exists"), EAutomationExpectedMessageFlags::Contains, 1);
	if (!TestTrue(TEXT("Session imports"), Subsystem->ImportSession(WithGone)))
	{
		return false;
	}
	TestTrue(TEXT("Flags are restored"), Subsystem->HasFlag(TEXT("N0"), TEXT("CampVisited")) && Subsystem->HasFlag(TEXT("N1"), TEXT("ShrineVisited")));
	TestTrue(TEXT("Pawn survives the session change"), IsValid(Pawn) && PC->GetPawn() == Pawn);
	TestTrue(TEXT("Player is travelling to its saved place"), Travel->IsTravelling() && Travel->GetTravelDestination() == FName(TEXT("N0")));
	AMapForgeInstance* N0Again = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	if (!TestNotNull(TEXT("N0 regenerates"), N0Again) || !TestTrue(TEXT("Travel completes"), PumpUntil([Travel] { return !Travel->IsTravelling(); }, 10.0)))
	{
		return false;
	}
	TestFalse(TEXT("Layout matches the save"), Subsystem->DidLayoutChangeSinceSave(TEXT("N0")));
	TestEqual(TEXT("Player is in N0"), Subsystem->GetPlayerInstance(PC), FName(TEXT("N0")));
	const FTransform LocalAgain = Pawn->GetActorTransform().GetRelativeTransform(N0Again->GetActorTransform());
	TestTrue(TEXT("Pawn is where it was saved, relative to the instance"), LocalAgain.GetLocation().Equals(LocalPawn.GetLocation(), 1.0));
	TestEqual(TEXT("... facing the same way"), LocalAgain.Rotator().Yaw, LocalPawn.Rotator().Yaw, 0.5);
	int32 Visited = 0;
	for (TActorIterator<AMapForgeDebugMarker> It(World); It; ++It)
	{
		Visited += !It->IsActorBeingDestroyed() && It->IsVisited() ? 1 : 0;
	}
	TestEqual(TEXT("The visited camp is visited again"), Visited, 1);

	// The graph changed since the save (another layout hash): stale ids are dropped, the player goes to the player start.
	FMapForgeSessionSave Drifted = Save;
	Drifted.Nodes[0].LayoutHash ^= 0x5a5a;
	Drifted.Nodes[0].State.ElementState.Add(FMapForgeId(0x1234), FInstancedStruct::Make(FMapForgeDebugMarkerState()));
	AddExpectedMessage(TEXT("differs from the saved"), EAutomationExpectedMessageFlags::Contains, 1);
	if (!TestTrue(TEXT("Drifted session imports"), Subsystem->ImportSession(Drifted)))
	{
		return false;
	}
	AMapForgeInstance* N0Drifted = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	if (!TestNotNull(TEXT("N0 regenerates"), N0Drifted) || !TestTrue(TEXT("Travel completes"), PumpUntil([Travel] { return !Travel->IsTravelling(); }, 10.0)))
	{
		return false;
	}
	TestTrue(TEXT("Layout change is detected"), Subsystem->DidLayoutChangeSinceSave(TEXT("N0")));
	const FMapForgeInstanceState* State = Subsystem->GetInstanceState(TEXT("N0"));
	TestTrue(TEXT("Stale element id is dropped"), State && !State->ElementState.Contains(FMapForgeId(0x1234)));
	TestTrue(TEXT("Element id still in the layout is kept"), State && State->ElementState.Contains(CampId));
	FTransform Start;
	Subsystem->GetArrivalTransform(TEXT("N0"), NAME_None, 0, Start);
	TestTrue(TEXT("Player arrives at the player start instead"), FVector::Dist2D(Pawn->GetActorLocation(), Start.GetLocation()) < 10.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWorldSessionOptionsTest, "MapForge.World.SessionOptions", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeWorldSessionOptionsTest::RunTest(const FString& Parameters)
{
	// Rolling only, nothing is generated.
	using namespace UE::MapForge::WorldTests;
	FForestSetup Setup(*this);
	const UMapForgeGraph* Graph = Setup.Graph.Get();
	// N0 (persistent) -> N1 -> N2 -> N3, and a locked shortcut N1 -> N3 that must not make N3 closer.
	TStrongObjectPtr<UMapForgeWorldAsset> World = MakeChainWorld(Setup.MapType.Get(), 4);
	World->Nodes[0].bPersistent = true;
	World->Nodes[2].VariableOverrides.SetNumber(Graph, TEXT("AreaLevel"), 10.0);
	FMapForgeWorldLink& Shortcut = World->Links.AddDefaulted_GetRef();
	Shortcut.FromNode = TEXT("N1");
	Shortcut.FromPortal = TEXT("Shortcut");
	Shortcut.ToNode = TEXT("N3");
	Shortcut.ToPortal = TEXT("Shortcut");
	Shortcut.Conditions.Add(FInstancedStruct::Make(FMapForgeCondition_InstanceFlag()));
	for (const TCHAR* Parent : { TEXT("N0"), TEXT("N2") })
	{
		FMapForgeSideAreaRules& Rules = World->SideAreas.AddDefaulted_GetRef();
		Rules.Node = Parent;
		FMapForgeSideAreaRule& Rule = Rules.Rules.AddDefaulted_GetRef();
		Rule.MinCount = 1;
		Rule.MaxCount = 4;
		for (const TCHAR* Name : { TEXT("Cave"), TEXT("Ruin") })
		{
			FMapForgeSideAreaChoice& Choice = Rule.Pool.AddDefaulted_GetRef();
			Choice.Name = Name;
			Choice.MapType = Setup.MapType.Get();
		}
	}

	const TMap<FName, double> Progress = World->GetNodeProgress();
	TestEqual(TEXT("The first map after the persistent one is the start of the way"), Progress.FindRef(TEXT("N1")), 0.0);
	TestEqual(TEXT("N2 is half way"), Progress.FindRef(TEXT("N2")), 0.5);
	TestEqual(TEXT("N3 is the end, in spite of the shortcut"), Progress.FindRef(TEXT("N3")), 1.0);

	auto GetNumber = [&](const FMapForgeRolledWorld& Rolled, const FName Node, const FName Variable)
	{
		const FMapForgeRolledNode* Found = Rolled.FindNode(Node);
		const FMapForgeValueRef Value = Found ? Found->VariableOverrides.Find(Graph->FindVariable(Variable)->ID) : FMapForgeValueRef();
		return Value.Property ? Value.ToNumber() : -1.0;
	};
	FMapForgeSessionOptions Options;
	FMapForgeSessionVariable& Level = Options.Variables.AddDefaulted_GetRef();
	Level.Name = TEXT("AreaLevel");
	Level.Operation = EMapForgeSessionVariableOp::Add;
	Level.Value = 4.0;
	Level.bUseEndValue = true;
	Level.EndValue = 8.0;
	FMapForgeSessionVariable& Size = Options.Variables.AddDefaulted_GetRef();
	Size.Name = TEXT("MapSize");
	Size.Operation = EMapForgeSessionVariableOp::Add;
	Size.Value = 1000.0;
	FMapForgeSessionVariable& Camps = Options.Variables.AddDefaulted_GetRef();
	Camps.Name = TEXT("CampCount");
	Camps.Value = 9.0;
	FMapForgeSessionVariable& Unknown = Options.Variables.AddDefaulted_GetRef();
	Unknown.Name = TEXT("NoSuchVariable");
	AddExpectedMessage(TEXT("NoSuchVariable"), EAutomationExpectedMessageFlags::Contains, 1);
	const FMapForgeRolledWorld Rolled = World->RollWithOptions(5, Options);
	AddInfo(Rolled.ToString());

	TestEqual(TEXT("Add starts from the graph's default (1)"), GetNumber(Rolled, TEXT("N1"), TEXT("AreaLevel")), 5.0);
	TestEqual(TEXT("... or from the node's override"), GetNumber(Rolled, TEXT("N2"), TEXT("AreaLevel")), 16.0);
	TestEqual(TEXT("... and reaches the end value"), GetNumber(Rolled, TEXT("N3"), TEXT("AreaLevel")), 9.0);
	TestEqual(TEXT("... or from the Map Type's override"), GetNumber(Rolled, TEXT("N1"), TEXT("MapSize")), 71000.0);
	TestEqual(TEXT("Set replaces"), GetNumber(Rolled, TEXT("N3"), TEXT("CampCount")), 9.0);
	TestEqual(TEXT("Persistent nodes are left alone"), GetNumber(Rolled, TEXT("N0"), TEXT("CampCount")), -1.0);
	int32 Sides = 0;
	for (const FMapForgeRolledNode& Node : Rolled.Nodes)
	{
		if (Node.Parent == TEXT("N2"))
		{
			++Sides;
			TestEqual(TEXT("Side areas get the values of their parent's place"), GetNumber(Rolled, Node.Id, TEXT("AreaLevel")), 7.0);
			TestFalse(TEXT("Side areas are never persistent"), Node.bPersistent);
		}
	}
	TestTrue(TEXT("N2 has side areas"), Sides > 0);
	TestEqual(TEXT("Options do not change the seeds"), Rolled.FindNode(TEXT("N3"))->Seed, World->Roll(5).FindNode(TEXT("N3"))->Seed);

	// A persistent map keeps its side portals and what kind of map is behind them; the maps themselves are new.
	auto GetSides = [](const FMapForgeRolledWorld& From, const FName Parent, TArray<int32>& OutSeeds)
	{
		FString Ids;
		for (const FMapForgeRolledNode& Node : From.Nodes)
		{
			if (Node.Parent == Parent)
			{
				Ids += Node.Id.ToString() + TEXT(" ");
				OutSeeds.Add(Node.Seed);
			}
		}
		return Ids;
	};
	TSet<FString> PersistentSides, OtherSides;
	TSet<int32> FirstSeeds;
	for (int32 Seed = 0; Seed < 16; ++Seed)
	{
		const FMapForgeRolledWorld W = World->Roll(Seed);
		TArray<int32> Seeds, Ignored;
		PersistentSides.Add(GetSides(W, TEXT("N0"), Seeds));
		OtherSides.Add(GetSides(W, TEXT("N2"), Ignored));
		FirstSeeds.Add(Seeds.IsEmpty() ? 0 : Seeds[0]);
	}
	TestEqual(TEXT("The persistent map has the same side areas with every seed"), PersistentSides.Num(), 1);
	TestEqual(TEXT("... with other maps in them"), FirstSeeds.Num(), 16);
	TestTrue(TEXT("Other maps roll different ones"), OtherSides.Num() > 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWorldNetworkRulesTest, "MapForge.World.NetworkRules", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeWorldNetworkRulesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::WorldTests;

	// The Forest graph with slots for more than one way in and out.
	FForestSetup Forest(*this);
	UMapForgeNode_PlacePortals* Portals = Cast<UMapForgeNode_PlacePortals>(Forest.Graph->FindNodeByName(TEXT("Portals")));
	if (!TestNotNull(TEXT("The graph places portals"), Portals))
	{
		return false;
	}
	for (const TCHAR* Key : { TEXT("ExtraEntry"), TEXT("ExtraExit") })
	{
		FMapForgePortalSlot& Slot = Portals->Slots.AddDefaulted_GetRef();
		Slot.Key = Key;
		Slot.Count = 0;
		TestTrue(*FString::Printf(TEXT("%s is bound"), Key), Forest.Graph->BindNumber(TEXT("Portals"), FString::Printf(TEXT("Slots[%d].Count"), Portals->Slots.Num() - 1),
			FName(*FString::Printf(TEXT("%sCount"), Key)), 0.0));
	}

	TStrongObjectPtr<UMapForgeWorldAsset> World = MakeChainWorld(Forest.MapType.Get(), 2);
	World->Links.Reset();
	UMapForgeNetworkRules_Layered* Rules = NewObject<UMapForgeNetworkRules_Layered>(World.Get());
	World->NetworkRules = Rules;
	World->DestinationFormat = INVTEXT("{Name}, size {MapSize}");
	Rules->FromNode = TEXT("N0");
	Rules->ToNode = TEXT("N1");
	Rules->MinLayers = 0;
	Rules->MaxLayers = 4;
	Rules->MinWidth = 1;
	Rules->MaxWidth = 3;
	for (const TCHAR* Name : { TEXT("Red"), TEXT("Green"), TEXT("Blue") })
	{
		FMapForgeSideAreaChoice& Choice = Rules->Pool.AddDefaulted_GetRef();
		Choice.Name = Name;
		Choice.MapType = Forest.MapType.Get();
	}
	Rules->MaxSideAreaMaps = 2;
	FMapForgeSideAreaRule& Side = Rules->SideAreas.AddDefaulted_GetRef();
	Side.MinCount = 1;
	Side.MaxCount = 1;
	FMapForgeSideAreaChoice& Cave = Side.Pool.AddDefaulted_GetRef();
	Cave.Name = TEXT("Cave");
	Cave.MapType = Forest.MapType.Get();

	TArray<FString> Errors;
	TArray<FString> Warnings;
	World->Validate(Errors, Warnings);
	TestEqual(*FString::Printf(TEXT("No errors (%s)"), *FString::Join(Errors, TEXT(" "))), Errors.Num(), 0);

	const FMapForgeRolledWorld Smallest = World->Roll(1);
	TestEqual(TEXT("Complexity 0 adds no map"), Smallest.Nodes.Num(), 2);
	const FMapForgeRolledLink* Straight = Smallest.FindLink(TEXT("N0"), TEXT("MainExit"));
	TestTrue(TEXT("Without layers the two maps are linked"), Straight && Straight->ToNode == TEXT("N1") && Straight->ToPortal == TEXT("Entry"));

	int32 Problems = 0;
	int32 Forks = 0;
	int32 CrossLinks = 0;
	int32 Twins = 0;
	double Average[3] = {};
	constexpr int32 NumSeeds = 300;
	for (int32 Size = 0; Size < 3; ++Size)
	{
		FMapForgeSessionOptions Options;
		Options.Complexity = Size * 0.5f;
		for (int32 Seed = 0; Seed < NumSeeds; ++Seed)
		{
			const FMapForgeWorldNetwork Network = World->MakeNetwork(Seed, Options);
			Average[Size] += double(Network.Nodes.Num()) / NumSeeds;
			const TMap<FName, double> Progress = Network.GetNodeProgress();
			TMap<FName, int32> Exits;
			TMap<FName, int32> Entries;
			TSet<FString> UsedPortals;
			for (const FMapForgeWorldLink& Link : Network.Links)
			{
				++Exits.FindOrAdd(Link.FromNode);
				++Entries.FindOrAdd(Link.ToNode);
				for (const FString& Portal : { Link.FromNode.ToString() + TEXT(".") + Link.FromPortal.ToString(), Link.ToNode.ToString() + TEXT(".") + Link.ToPortal.ToString() })
				{
					bool bTwice = false;
					UsedPortals.Add(Portal, &bTwice);
					Problems += bTwice ? 1 : 0;
				}
				// Every link goes one layer on.
				Problems += Progress[Link.ToNode] > Progress[Link.FromNode] ? 0 : 1;
			}
			TSet<FString> NamesInLayer;
			for (const FMapForgeWorldNode& Node : Network.Nodes)
			{
				Problems += Node.Id == TEXT("N1") || Exits.Contains(Node.Id) ? 0 : 1;
				Problems += Node.Id == TEXT("N0") || Entries.Contains(Node.Id) ? 0 : 1;
				Forks += Exits.FindRef(Node.Id) > 1 ? 1 : 0;
				bool bTwin = false;
				NamesInLayer.Add(FString::Printf(TEXT("%s %.3f"), *Node.Name.ToString(), Progress[Node.Id]), &bTwin);
				Twins += bTwin ? 1 : 0;
				TArray<FName> Keys;
				Node.MapType->GetPortalKeys(Node.VariableOverrides, Keys);
				const int32 Expected = FMath::Max(Exits.FindRef(Node.Id), 1) + FMath::Max(Entries.FindRef(Node.Id), 1);
				Problems += Keys.FilterByPredicate([](const FName Key) { return !Key.ToString().StartsWith(TEXT("Side")); }).Num() == Expected ? 0 : 1;
			}
			CrossLinks += Network.Links.Num() > Network.Nodes.Num() ? 1 : 0;
			if (Size == 2)
			{
				Problems += Network.Nodes.Num() >= 6 ? 0 : 1;
				Problems += World->RollWithOptions(Seed, Options).Nodes.FilterByPredicate([](const FMapForgeRolledNode& N) { return N.IsSideArea(); }).Num() == 2 ? 0 : 1;
				Problems += World->RollWithOptions(Seed, Options).ToString() == World->RollWithOptions(Seed, Options).ToString() ? 0 : 1;
			}
		}
	}
	TestEqual(TEXT("Every network is linked in order, without dead ends or portals used twice"), Problems, 0);
	TestEqual(TEXT("Maps side by side differ"), Twins, 0);
	TestTrue(TEXT("Some ways fork"), Forks > 0);
	TestTrue(TEXT("Some ways are linked with each other"), CrossLinks > 0);
	TestTrue(*FString::Printf(TEXT("Complexity makes worlds larger (%.1f, %.1f, %.1f maps)"), Average[0], Average[1], Average[2]), Average[0] < Average[1] && Average[1] < Average[2]);

	FMapForgeSessionOptions Large;
	Large.Complexity = 1.f;
	const FMapForgeRolledWorld Rolled = World->RollWithOptions(3, Large);

	// Special maps: after the changes of the session, and always with a way past them.
	Rules->MaxSpecialMaps = 2;
	FMapForgeSessionVariable& Change = Rules->SpecialChanges.AddDefaulted_GetRef();
	Change.Name = TEXT("MapSize");
	Change.Operation = EMapForgeSessionVariableOp::Add;
	Change.Value = 500.0;
	FMapForgeSessionOptions Resized = Large;
	FMapForgeSessionVariable& Size = Resized.Variables.AddDefaulted_GetRef();
	Size.Name = TEXT("MapSize");
	Size.Value = 60000.0;
	const FGuid SizeId = Forest.Graph->FindVariable(TEXT("MapSize"))->ID;
	int32 NumSpecial = 0;
	int32 Forced = 0;
	int32 WrongSizes = 0;
	for (int32 Seed = 0; Seed < NumSeeds; ++Seed)
	{
		const FMapForgeWorldNetwork Network = World->MakeNetwork(Seed, Resized);
		TSet<FName> Special;
		for (const FMapForgeWorldNode& Node : Network.Nodes)
		{
			if (!Node.FinalChanges.IsEmpty())
			{
				Special.Add(Node.Id);
			}
		}
		NumSpecial += Special.Num();
		for (const FMapForgeWorldNode& Node : Network.Nodes)
		{
			const TArray<FMapForgeWorldLink> Ways = Network.Links.FilterByPredicate([&Node](const FMapForgeWorldLink& L) { return L.FromNode == Node.Id; });
			Forced += !Ways.IsEmpty() && !Ways.ContainsByPredicate([&Special](const FMapForgeWorldLink& L) { return !Special.Contains(L.ToNode); }) ? 1 : 0;
		}
		for (const FMapForgeRolledNode& Node : World->RollWithOptions(Seed, Resized).Nodes)
		{
			WrongSizes += Node.VariableOverrides.Find(SizeId).ToNumber() == (Special.Contains(Node.Id) ? 60500.0 : 60000.0) ? 0 : 1;
		}
	}
	TestTrue(*FString::Printf(TEXT("Most worlds have special maps (%d in %d)"), NumSpecial, NumSeeds), NumSpecial > NumSeeds);
	TestEqual(TEXT("Nobody has to enter a special map"), Forced, 0);
	TestEqual(TEXT("They change what the session set"), WrongSizes, 0);
	const FMapForgeRolledWorld WithSpecial = World->RollWithOptions(3, Large);
	TestTrue(TEXT("The rest of the world stays the same"), WithSpecial.Nodes.Num() == Rolled.Nodes.Num() && WithSpecial.Links.Num() == Rolled.Links.Num());
	Rules->SpecialChanges[0].Name = TEXT("Nonsense");
	Warnings.Reset();
	World->Validate(Errors, Warnings);
	TestTrue(TEXT("An unknown variable is a warning"), Warnings.ContainsByPredicate([](const FString& W) { return W.Contains(TEXT("Nonsense")); }));
	Rules->SpecialChanges.Reset();
	const FMapForgeRolledNode* Added = Rolled.Nodes.FindByPredicate([](const FMapForgeRolledNode& N) { return N.Id != TEXT("N0") && N.Id != TEXT("N1") && !N.IsSideArea(); });
	if (TestNotNull(TEXT("There is a rolled map"), Added))
	{
		TestEqual(TEXT("Portals name the map and its variable"), World->DescribeNode(*Added).ToString(),
			FText::Format(INVTEXT("{0}, size {1}"), FText::FromName(Added->Name), 70000.0).ToString());
		World->DestinationFormat = INVTEXT("{Name}, {MapSize}|plural(one=tiny,other=large)");
		TestEqual(TEXT("... or choose a word by it"), World->DescribeNode(*Added).ToString(), Added->Name.ToString() + TEXT(", large"));
	}

	// The network belongs to the session: a saved one comes back the same.
	FTestWorld TestWorld;
	FMapForgeSessionSave Save;
	TestTrue(TEXT("The session starts"), TestWorld.Subsystem()->StartSessionWithOptions(World.Get(), 3, Large) && TestWorld.Subsystem()->ExportSession(Save));
	TestWorld.Subsystem()->EndSession();
	TestTrue(TEXT("The session loads"), TestWorld.Subsystem()->ImportSession(Save));
	TestEqual(TEXT("A loaded session has the same network"), TestWorld.Subsystem()->GetRolledWorld().ToString(), Rolled.ToString());

	Rules->ToNode = TEXT("Missing");
	Errors.Reset();
	World->Validate(Errors, Warnings);
	TestTrue(TEXT("An unknown end is an error"), Errors.Num() > 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWorldNextSessionTest, "MapForge.World.NextSession", UE::MapForge::WorldTests::TestFlags)
bool FMapForgeWorldNextSessionTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::WorldTests;
	FForestSetup Setup(*this);
	TStrongObjectPtr<UMapForgeWorldAsset> First = MakeChainWorld(Setup.MapType.Get(), 2);
	First->Nodes[0].bPersistent = true;
	// The next world: the same N0, but its exit leads to a map with another id, and N1 is somewhere else.
	TStrongObjectPtr<UMapForgeWorldAsset> Second = MakeChainWorld(Setup.MapType.Get(), 3);
	Second->Nodes[0].bPersistent = true;
	Second->RenameNode(TEXT("N1"), TEXT("Other"));
	Second->RenameNode(TEXT("N2"), TEXT("N1"));
	UMapForgeSettings* Settings = GetMutableDefault<UMapForgeSettings>();
	TSettingScope<float> Fade(Settings->FadeSeconds, 0.f);

	FTestWorld TestWorld;
	UWorld* World = TestWorld.World;
	UMapForgeSubsystem* Subsystem = TestWorld.Subsystem();
	int32 Started = 0;
	Subsystem->OnNextSessionStarted.AddLambda([&Started] { ++Started; });
	FString Reason;
	TestFalse(TEXT("Refused without a session"), Subsystem->StartNextSession(Second.Get(), 99, FMapForgeSessionOptions(), Reason));
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(First.Get(), 42)))
	{
		return false;
	}
	AMapForgeInstance* N0 = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	if (!TestNotNull(TEXT("N0 realizes"), N0))
	{
		return false;
	}
	APlayerController* PC = World->SpawnActor<APlayerController>();
	ADefaultPawn* Pawn = World->SpawnActor<ADefaultPawn>(FVector(0.0, 0.0, 500.0), FRotator::ZeroRotator);
	PC->Possess(Pawn);
	UMapForgeTravelComponent* Travel = Subsystem->EnsureTravelComponent(PC);
	Subsystem->SendAllPlayersToStart();
	if (!TestEqual(TEXT("Player is in N0"), Subsystem->GetPlayerInstance(PC), FName(TEXT("N0"))))
	{
		return false;
	}
	AMapForgeDebugMarker* Camp = nullptr;
	for (TActorIterator<AMapForgeDebugMarker> It(World); It; ++It)
	{
		Camp = It->GetFlagOnVisit() == TEXT("CampVisited") ? *It : Camp;
	}
	if (!TestNotNull(TEXT("N0 has a camp marker"), Camp))
	{
		return false;
	}
	Camp->Visit();
	Subsystem->SetFlag(TEXT("N1"), TEXT("ShrineVisited"));
	const int32 N0Seed = Subsystem->GetInstanceInfo(TEXT("N0")).Seed;

	// Every refusal leaves the session as it was.
	const FString Before = Subsystem->GetRolledWorld().ToString();
	auto TestRefused = [&](const TCHAR* What, UMapForgeWorldAsset* Next)
	{
		Reason.Reset();
		TestFalse(What, Subsystem->StartNextSession(Next, 99, FMapForgeSessionOptions(), Reason));
		TestFalse(*FString::Printf(TEXT("%s: says why"), What), Reason.IsEmpty());
		TestEqual(*FString::Printf(TEXT("%s: the world is the same"), What), Subsystem->GetRolledWorld().ToString(), Before);
		TestTrue(*FString::Printf(TEXT("%s: the map and its state are the same"), What), Subsystem->GetInstance(TEXT("N0")) == N0 && Subsystem->HasFlag(TEXT("N0"), TEXT("CampVisited"))
			&& Subsystem->HasFlag(TEXT("N1"), TEXT("ShrineVisited")));
	};
	TestRefused(TEXT("Refused without a world"), nullptr);
	TStrongObjectPtr<UMapForgeWorldAsset> Broken = MakeChainWorld(Setup.MapType.Get(), 2);
	Broken->Nodes[0].bPersistent = true;
	Broken->Links[0].ToNode = TEXT("Nowhere");
	AddExpectedMessage(TEXT("unknown node 'Nowhere'"), EAutomationExpectedMessageFlags::Contains, 0);
	TestRefused(TEXT("Refused with errors in the world"), Broken.Get());
	TStrongObjectPtr<UMapForgeWorldAsset> NotKept = MakeChainWorld(Setup.MapType.Get(), 2);
	TestRefused(TEXT("Refused when the player's map would go"), NotKept.Get());
	TestTrue(TEXT("Player sets off to N1"), Travel->StartTravel(TEXT("N1"), NAME_None, 0) && Travel->IsTravelling());
	TestRefused(TEXT("Refused while somebody travels"), Second.Get());
	AMapForgeInstance* N1 = Subsystem->RequestInstanceBlocking(TEXT("N1"));
	if (!TestNotNull(TEXT("N1 realizes"), N1) || !TestTrue(TEXT("Travel completes"), PumpUntil([Travel] { return !Travel->IsTravelling(); }, 10.0)))
	{
		return false;
	}
	TestRefused(TEXT("Refused while somebody is in a map that goes"), Second.Get());
	TestTrue(TEXT("Player returns to N0"), Travel->StartTravel(TEXT("N0"), NAME_None, 0) && PumpUntil([Travel] { return !Travel->IsTravelling(); }, 10.0));
	TestEqual(TEXT("No event for a refusal"), Started, 0);

	// The next world. A map of the old one is still being generated.
	TArray<FMapForgeSavedExploration> Explored;
	Explored.AddDefaulted_GetRef().WorldNode = TEXT("N0");
	Explored.AddDefaulted_GetRef().WorldNode = TEXT("N1");
	World->GetSubsystem<UMapForgeMinimapSubsystem>()->ImportExploration(Explored);
	Subsystem->UnloadInstance(TEXT("N1"));
	bool bAnswered = false;
	AMapForgeInstance* Late = N0;
	Subsystem->RequestInstance(TEXT("N1"), [&](AMapForgeInstance* Instance) { bAnswered = true; Late = Instance; });
	const FVector PawnLocation = Pawn->GetActorLocation();
	FMapForgeSessionOptions Options;
	FMapForgeSessionVariable& Level = Options.Variables.AddDefaulted_GetRef();
	Level.Name = TEXT("AreaLevel");
	Level.Value = 6.0;
	if (!TestTrue(TEXT("Next session starts"), Subsystem->StartNextSession(Second.Get(), 99, Options, Reason)))
	{
		AddInfo(Reason);
		return false;
	}
	TestEqual(TEXT("The event fires once"), Started, 1);
	TestTrue(TEXT("Who waited for an old map is told that it is gone"), bAnswered && !Late);
	TestTrue(TEXT("N0 is the same instance"), Subsystem->GetInstance(TEXT("N0")) == N0 && IsValid(N0));
	TestEqual(TEXT("... with its seed"), Subsystem->GetInstanceInfo(TEXT("N0")).Seed, N0Seed);
	TestEqual(TEXT("... also in the rolled world"), Subsystem->GetRolledWorld().FindNode(TEXT("N0"))->Seed, N0Seed);
	TestTrue(TEXT("... and its state"), Subsystem->HasFlag(TEXT("N0"), TEXT("CampVisited")) && Subsystem->GetInstanceState(TEXT("N0"))->ElementState.Num() == 1);
	TestEqual(TEXT("The player is still in it"), Subsystem->GetPlayerInstance(PC), FName(TEXT("N0")));
	TestEqual(TEXT("... in the same place"), Pawn->GetActorLocation(), PawnLocation);
	TestFalse(TEXT("... without travelling"), Travel->IsTravelling());
	TestEqual(TEXT("N1 is a new map"), Subsystem->GetInstanceInfo(TEXT("N1")).Seed, UE::MapForge::MakeInstanceSeed(99, TEXT("N1")));
	TestEqual(TEXT("... that nobody loaded"), Subsystem->GetInstanceInfo(TEXT("N1")).Lifecycle, EMapForgeInstanceLifecycle::Rolled);
	TestFalse(TEXT("... with no state"), Subsystem->HasFlag(TEXT("N1"), TEXT("ShrineVisited")));
	const AMapForgePortal* Exit = FindPortal(N0, TEXT("MainExit"));
	TestTrue(TEXT("N0's exit leads into the new world"), Exit && Exit->GetDestinationNode() == TEXT("Other") && Exit->GetPortalState() == EMapForgePortalState::Open);
	World->GetSubsystem<UMapForgeMinimapSubsystem>()->ExportExploration(Explored);
	TestTrue(TEXT("Only N0 stays explored"), Explored.Num() == 1 && Explored[0].WorldNode == TEXT("N0"));

	// The generation of the old N1 ends without effect.
	PumpUntil([] { return false; }, 1.0);
	TestEqual(TEXT("The late result of the old N1 is ignored"), Subsystem->GetInstanceInfo(TEXT("N1")).Lifecycle, EMapForgeInstanceLifecycle::Rolled);

	// Saving and loading: N0 has the seed of the first world, the rest that of the second.
	const FString RolledBefore = Subsystem->GetRolledWorld().ToString();
	const uint64 N0Hash = Subsystem->GetInstanceInfo(TEXT("N0")).LayoutHash;
	FMapForgeSessionSave Exported;
	TestTrue(TEXT("Session exports"), Subsystem->ExportSession(Exported));
	UMapForgeSaveGame* SaveGame = NewObject<UMapForgeSaveGame>();
	SaveGame->Session = Exported;
	TArray<uint8> Bytes;
	UGameplayStatics::SaveGameToMemory(SaveGame, Bytes);
	const UMapForgeSaveGame* Loaded = Cast<UMapForgeSaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	Subsystem->EndSession();
	TestTrue(TEXT("Ending a session forgets its options"), Subsystem->GetSessionOptions().Variables.IsEmpty());
	if (!TestNotNull(TEXT("Save game deserializes"), Loaded) || !TestTrue(TEXT("Session imports"), Subsystem->ImportSession(Loaded->Session)))
	{
		return false;
	}
	TestEqual(TEXT("The same world is rolled, with seeds and options"), Subsystem->GetRolledWorld().ToString(), RolledBefore);
	TestNotNull(TEXT("N0 regenerates"), Subsystem->RequestInstanceBlocking(TEXT("N0")));
	TestTrue(TEXT("Travel completes"), PumpUntil([Travel] { return !Travel->IsTravelling(); }, 10.0));
	TestEqual(TEXT("N0 has the same layout"), Subsystem->GetInstanceInfo(TEXT("N0")).LayoutHash, N0Hash);
	TestFalse(TEXT("... so its state fits"), Subsystem->DidLayoutChangeSinceSave(TEXT("N0")));

	// A save from before options existed.
	FMapForgeSessionSave Old = Loaded->Session;
	Old.Version = 1;
	Old.Options = FMapForgeSessionOptions();
	TestTrue(TEXT("A save of version 1 loads"), Subsystem->ImportSession(Old));
	TestTrue(TEXT("... with its state"), Subsystem->HasFlag(TEXT("N0"), TEXT("CampVisited")));
	Subsystem->RequestInstanceBlocking(TEXT("N0"));
	PumpUntil([Travel] { return !Travel->IsTravelling(); }, 10.0);
	return true;
}

#endif
