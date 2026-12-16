#include "Debug/MapForgeDebug.h"
#include "Debug/MapForgeDebugOverlay.h"
#include "Debug/MapForgeOverlay.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Examples/MapForgeExampleLibrary.h"
#include "GameFramework/DefaultPawn.h"
#include "GameFramework/PlayerController.h"
#include "Graph/MapForgeGraph.h"
#include "HAL/IConsoleManager.h"
#include "MapForgeMapType.h"
#include "MapForgeSubsystem.h"
#include "Misc/AutomationTest.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_Portals.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "World/MapForgeWorldAsset.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::DebugTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** A temporary game world (its subsystems included) with a two-node session N0 -MainExit-> N1 of a small Forest. */
	struct FDebugTestSession
	{
		explicit FDebugTestSession(FAutomationTestBase& Test)
		{
			World = UWorld::CreateWorld(EWorldType::Game, /*bInformEngineOfWorld*/ false, TEXT("MapForgeDebugTest"));
			FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
			Context.SetCurrentWorld(World);
			World->InitializeActorsForPlay(FURL());

			Graph = TStrongObjectPtr<UMapForgeGraph>(NewObject<UMapForgeGraph>(GetTransientPackage()));
			Test.TestTrue(TEXT("Forest graph builds"), UMapForgeExampleLibrary::BuildForestExampleGraph(Graph.Get(), /*bEditorLayout*/ false));
			MapType = TStrongObjectPtr<UMapForgeMapType>(NewObject<UMapForgeMapType>(GetTransientPackage()));
			MapType->Graph = Graph.Get();
			for (UClass* Class : { UMapForgeRealizer_Terrain::StaticClass(), UMapForgeRealizer_Portals::StaticClass() })
			{
				MapType->Realizers.Add(NewObject<UMapForgeRealizer>(MapType.Get(), Class));
			}
			MapType->VariableOverrides = FMapForgeVariableOverrides::FromNumbers(MapType->Graph, { { TEXT("MapSize"), 70000.0 }, { TEXT("RiverCount"), 0.0 } });

			WorldAsset = TStrongObjectPtr<UMapForgeWorldAsset>(NewObject<UMapForgeWorldAsset>(GetTransientPackage()));
			for (int32 I = 0; I < 2; ++I)
			{
				FMapForgeWorldNode& Node = WorldAsset->Nodes.AddDefaulted_GetRef();
				Node.Id = FName(*FString::Printf(TEXT("N%d"), I));
				Node.MapType = MapType.Get();
				Node.VariableOverrides = FMapForgeVariableOverrides::FromNumbers(MapType->Graph, { { TEXT("SideExitCount"), 0.0 } });
			}
			FMapForgeWorldLink& Link = WorldAsset->Links.AddDefaulted_GetRef();
			Link.FromNode = TEXT("N0");
			Link.FromPortal = TEXT("MainExit");
			Link.ToNode = TEXT("N1");
			Link.ToPortal = TEXT("Entry");
		}

		~FDebugTestSession()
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
		TStrongObjectPtr<UMapForgeGraph> Graph;
		TStrongObjectPtr<UMapForgeMapType> MapType;
		TStrongObjectPtr<UMapForgeWorldAsset> WorldAsset;
	};

	/** Sets console variables for the scope of a test and restores them. */
	struct FCVarScope
	{
		void Set(const TCHAR* Name, const TCHAR* Value)
		{
			if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
			{
				Saved.Emplace(Var, Var->GetString());
				Var->Set(Value);
			}
		}

		~FCVarScope()
		{
			for (int32 I = Saved.Num() - 1; I >= 0; --I)
			{
				Saved[I].Key->Set(*Saved[I].Value);
			}
		}

		TArray<TPair<IConsoleVariable*, FString>> Saved;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeDebugOverlayBuilderTest, "MapForge.Debug.OverlayBuilder", UE::MapForge::DebugTests::TestFlags)
bool FMapForgeDebugOverlayBuilderTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::DebugTests;
	FDebugTestSession Session(*this);
	UMapForgeSubsystem* Subsystem = Session.Subsystem();
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Session.WorldAsset.Get(), 21)))
	{
		return false;
	}
	AMapForgeInstance* Instance = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	if (!TestNotNull(TEXT("N0 realizes"), Instance) || !TestTrue(TEXT("N0 has a layout"), Instance->GetLayout().IsValid()))
	{
		return false;
	}
	const FMapLayout& Layout = *Instance->GetLayout();

	FMapForgeOverlayOptions All;
	FMapForgeOverlayBuilder Full(Layout, Instance->GetActorTransform(), All);
	Full.BuildLayout();
	TestTrue(TEXT("Full overlay has lines"), Full.Lines.Num() > Layout.Regions.Num());
	// One label per portal and POI, plus the anchors that are not player starts / arrivals.
	TestTrue(TEXT("Every portal has a label"), Full.Labels.Num() >= Layout.Portals.Num() + Layout.POIs.Num());
	for (const FMapPortal& Portal : Layout.Portals)
	{
		TestTrue(*FString::Printf(TEXT("Label for portal %s"), *Portal.Key.ToString()),
			Full.Labels.ContainsByPredicate([&](const FMapForgeOverlayLabel& L) { return L.Text == Portal.Key.ToString(); }));
	}
	// Lines are in world space: the instance sits at its slot origin.
	const FBox WorldBox = UE::MapForge::Debug::GetInstanceWorldBox(*Instance);
	TestTrue(TEXT("Instance world box is valid"), WorldBox.IsValid != 0);
	if (Full.Lines.Num() > 0)
	{
		const FVector P = Full.Lines[0].Start;
		TestTrue(TEXT("Lines lie over the instance"), P.X >= WorldBox.Min.X - 1.0 && P.X <= WorldBox.Max.X + 1.0 && P.Y >= WorldBox.Min.Y - 1.0 && P.Y <= WorldBox.Max.Y + 1.0);
	}

	FMapForgeOverlayOptions BoundsOnly;
	BoundsOnly.bRegions = BoundsOnly.bPaths = BoundsOnly.bPOIs = BoundsOnly.bPortals = BoundsOnly.bAnchors = BoundsOnly.bLabels = false;
	FMapForgeOverlayBuilder Bounds(Layout, Instance->GetActorTransform(), BoundsOnly);
	Bounds.BuildLayout();
	TestTrue(TEXT("Bounds only: fewer lines"), Bounds.Lines.Num() > 0 && Bounds.Lines.Num() < Full.Lines.Num());
	TestEqual(TEXT("Bounds only: no labels"), Bounds.Labels.Num(), 0);
	TestNotEqual(TEXT("Options change the signature"), All.GetSignature(), BoundsOnly.GetSignature());

	FMapForgeOverlayOptions Same;
	TestEqual(TEXT("Equal options, equal signature"), All.GetSignature(), Same.GetSignature());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeDebugRuntimeOverlayTest, "MapForge.Debug.RuntimeOverlay", UE::MapForge::DebugTests::TestFlags)
bool FMapForgeDebugRuntimeOverlayTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::DebugTests;
	FCVarScope CVars;
	CVars.Set(TEXT("MapForge.Debug.Overlay"), TEXT("0"));
	CVars.Set(TEXT("MapForge.Debug.Overlay.Regions"), TEXT("1"));

	FDebugTestSession Session(*this);
	UMapForgeSubsystem* Subsystem = Session.Subsystem();
	UMapForgeDebugOverlaySubsystem* Overlay = Session.World->GetSubsystem<UMapForgeDebugOverlaySubsystem>();
	if (!TestNotNull(TEXT("Overlay subsystem exists in a game world"), Overlay) || !TestTrue(TEXT("Session starts"), Subsystem->StartSession(Session.WorldAsset.Get(), 22)))
	{
		return false;
	}
	AMapForgeInstance* N0 = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	AMapForgeInstance* N1 = Subsystem->RequestInstanceBlocking(TEXT("N1"));
	if (!TestNotNull(TEXT("N0 realizes"), N0) || !TestNotNull(TEXT("N1 realizes"), N1))
	{
		return false;
	}

	Overlay->UpdateOverlay();
	TestEqual(TEXT("Off: no overlay"), Overlay->GetOverlayCount(), 0);

	CVars.Set(TEXT("MapForge.Debug.Overlay"), TEXT("1"));
	Overlay->UpdateOverlay();
	TestEqual(TEXT("On: one overlay per live instance"), Overlay->GetOverlayCount(), 2);
	const int32 WithRegions = Overlay->GetLineCount(N0);
	TestTrue(TEXT("N0 overlay has lines"), WithRegions > 0);
	TestTrue(TEXT("N0 overlay has labels"), Overlay->GetLabels(N0).Num() >= N0->GetLayout()->Portals.Num());

	CVars.Set(TEXT("MapForge.Debug.Overlay.Regions"), TEXT("0"));
	Overlay->UpdateOverlay();
	TestTrue(TEXT("Turning regions off rebuilds with fewer lines"), Overlay->GetLineCount(N0) < WithRegions);

	Subsystem->UnloadInstance(TEXT("N1"));
	Overlay->UpdateOverlay();
	TestEqual(TEXT("Unloaded instances lose their overlay"), Overlay->GetOverlayCount(), 1);
	TestEqual(TEXT("N1 has no lines"), Overlay->GetLineCount(N1), 0);

	CVars.Set(TEXT("MapForge.Debug.Overlay"), TEXT("0"));
	Overlay->UpdateOverlay();
	TestEqual(TEXT("Off again: overlays removed"), Overlay->GetOverlayCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeDebugPlayerReportTest, "MapForge.Debug.PlayerReport", UE::MapForge::DebugTests::TestFlags)
bool FMapForgeDebugPlayerReportTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::DebugTests;
	using UE::MapForge::NodeUtil::Pos2D;
	FDebugTestSession Session(*this);
	UMapForgeSubsystem* Subsystem = Session.Subsystem();
	if (!TestTrue(TEXT("Session starts"), Subsystem->StartSession(Session.WorldAsset.Get(), 23)))
	{
		return false;
	}
	AMapForgeInstance* N0 = Subsystem->RequestInstanceBlocking(TEXT("N0"));
	if (!TestNotNull(TEXT("N0 realizes"), N0))
	{
		return false;
	}
	const FMapLayout& Layout = *N0->GetLayout();
	const FMapPortal* Exit = Layout.Portals.FindByPredicate([](const FMapPortal& P) { return P.Key == TEXT("MainExit"); });
	if (!TestNotNull(TEXT("N0 has a MainExit portal"), Exit))
	{
		return false;
	}

	// The pawn stands 3 m from MainExit.
	const FVector2D LocalPos = Pos2D(Exit->Transform) + FVector2D(300.0, 0.0);
	const FVector PawnLocation = N0->GetActorTransform().TransformPosition(FVector(LocalPos.X, LocalPos.Y, Layout.HeightField.SampleHeight(LocalPos) + 200.0));
	APlayerController* PC = Session.World->SpawnActor<APlayerController>();
	PC->Possess(Session.World->SpawnActor<ADefaultPawn>(PawnLocation, FRotator::ZeroRotator));
	Subsystem->SetPlayerInstance(PC, TEXT("N0"));

	const FMapForgePlayerDebugReport Report = UE::MapForge::Debug::MakePlayerReport(*Subsystem, *PC);
	TestEqual(TEXT("Report node"), Report.Node, FName(TEXT("N0")));
	TestTrue(TEXT("Report has the server's instance info"), Report.bHasInfo);
	TestTrue(TEXT("Layout hash"), Report.LayoutHash == Layout.Header.LayoutHash);
	TestTrue(TEXT("Collision hash is known once realized"), Report.CollisionHash != 0);
	TestTrue(TEXT("Realization is done"), Report.Realization.StartsWith(TEXT("done")));
	TestEqual(TEXT("Nearest portal"), Report.PortalKey, FName(TEXT("MainExit")));
	TestTrue(TEXT("Portal distance about 3 m"), FMath::IsNearlyEqual(Report.PortalDistance, 300.0, 1.0));
	TestEqual(TEXT("Portal link"), Report.PortalLink, FString(TEXT("-> N1.Entry")));
	TestFalse(TEXT("Unconditional link is not locked"), Report.bPortalLocked);

	const FMapRegion* Expected = Layout.Regions.FindByPredicate([&](const FMapRegion& R) { return UE::MapForge::Geometry::IsPointInPolygon(R.Polygon, LocalPos); });
	TestEqual(TEXT("Region found iff the pawn is inside one"), Report.bInRegion, Expected != nullptr);
	if (Expected)
	{
		TestTrue(TEXT("Region id"), Report.RegionId == Expected->Id);
		TestEqual(TEXT("Region outline in world space"), Report.RegionOutline.Num(), Expected->Polygon.Num());
	}
	TestTrue(TEXT("Travel state is reported"), Report.Travel.IsEmpty() || Report.Travel == TEXT("idle"));
	const TArray<FString> Lines = Report.ToLines();
	AddInfo(FString::Join(Lines, TEXT("\n")));
	TestTrue(TEXT("Report has text"), Lines.Num() >= 4);

	// A player outside every instance.
	Subsystem->SetPlayerInstance(PC, NAME_None);
	PC->GetPawn()->SetActorLocation(FVector(-1.0e8, -1.0e8, 0.0));
	const FMapForgePlayerDebugReport Outside = UE::MapForge::Debug::MakePlayerReport(*Subsystem, *PC);
	TestTrue(TEXT("Outside: no node"), Outside.Node.IsNone());
	TestTrue(TEXT("Outside: no map type"), Outside.MapTypeName.IsEmpty());
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
