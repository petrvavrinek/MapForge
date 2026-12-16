#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeMapType.h"
#include "Misc/AutomationTest.h"
#include "Nodes/MapForgeNodes_Topology.h"
#include "UObject/Package.h"
#include "World/MapForgeWorldAsset.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::NetworkEditTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;
	const TCHAR* ForestPath = TEXT("/MapForge/Examples/Forest/MFMT_Example_Forest.MFMT_Example_Forest");
	const TCHAR* CavePath = TEXT("/MapForge/Examples/Cave/MFMT_Example_Cave.MFMT_Example_Cave");
	const TCHAR* CryptPath = TEXT("/MapForge/Examples/Crypt/MFMT_Example_Crypt.MFMT_Example_Crypt");

	FString Keys(const TArray<FName>& Names)
	{
		TArray<FString> Strings;
		for (const FName N : Names)
		{
			Strings.Add(N.ToString());
		}
		return FString::Join(Strings, TEXT(","));
	}

	bool HasIssue(const TArray<FMapForgeWorldIssue>& Issues, EMapForgeSeverity Severity, FName Node, FName Portal, const TCHAR* Text)
	{
		return Issues.ContainsByPredicate([&](const FMapForgeWorldIssue& I)
		{
			return I.Severity == Severity && I.Node == Node && (Portal.IsNone() || I.Portal == Portal) && I.Message.Contains(Text);
		});
	}

	FMapForgeSideAreaChoice MakeChoice(FName Name, UMapForgeMapType* MapType)
	{
		FMapForgeSideAreaChoice Choice;
		Choice.Name = Name;
		Choice.MapType = MapType;
		return Choice;
	}

	int32 CountErrors(const TArray<FMapForgeWorldIssue>& Issues)
	{
		return Issues.FilterByPredicate([](const FMapForgeWorldIssue& I) { return I.Severity == EMapForgeSeverity::Error; }).Num();
	}

	FString JoinIssues(const TArray<FMapForgeWorldIssue>& Issues, EMapForgeSeverity Severity)
	{
		TArray<FString> Out;
		for (const FMapForgeWorldIssue& I : Issues)
		{
			if (I.Severity == Severity)
			{
				Out.Add(I.Message);
			}
		}
		return FString::Join(Out, TEXT(" | "));
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgePortalSlotsTest, "MapForge.World.PortalSlots", UE::MapForge::NetworkEditTests::TestFlags)
bool FMapForgePortalSlotsTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::NetworkEditTests;
	UMapForgeMapType* Forest = LoadObject<UMapForgeMapType>(nullptr, ForestPath);
	UMapForgeMapType* Cave = LoadObject<UMapForgeMapType>(nullptr, CavePath);
	UMapForgeMapType* Crypt = LoadObject<UMapForgeMapType>(nullptr, CryptPath);
	if (!TestNotNull(TEXT("Example Map Types load (run Scripts/create_example_content.py)"), Forest) || !TestNotNull(TEXT("Cave"), Cave) || !TestNotNull(TEXT("Crypt"), Crypt))
	{
		return false;
	}

	// Declared slots resolve to the keys the layouts really have.
	for (UMapForgeMapType* MapType : { Forest, Cave, Crypt })
	{
		TArray<FName> Declared;
		MapType->GetPortalKeys({}, Declared);
		TArray<FMapForgeDiagnostic> Diagnostics;
		FMapForgeGenerateRequest Request;
		Request.Graph = MapType->Compile(Diagnostics);
		Request.Seed = 1;
		Request.MaxAttempts = MapType->MaxAttempts;
		const FMapForgeGenerateResult Result = FMapForgeExecutor::Generate(Request);
		if (!TestTrue(FString::Printf(TEXT("%s generates"), *MapType->GetName()), Result.IsSuccess()))
		{
			continue;
		}
		TArray<FName> Actual;
		for (const FMapPortal& Portal : Result.Layout.Portals)
		{
			Actual.Add(Portal.Key);
		}
		Actual.Sort(FNameLexicalLess());
		TestEqual(FString::Printf(TEXT("%s: declared portal keys = layout portal keys"), *MapType->GetName()), Keys(Declared), Keys(Actual));
	}

	// Room Grammar numbers side exits even when there is one; Place Portals does not.
	TestEqual(TEXT("Crypt side portal key (1 of 1)"), UE::MapForge::MakeSidePortalKey(Crypt, TEXT("Side"), 0, 1), FName(TEXT("Side0")));
	TestEqual(TEXT("Forest side portal key (1 of 1)"), UE::MapForge::MakeSidePortalKey(Forest, TEXT("Side"), 0, 1), FName(TEXT("Side")));
	TestEqual(TEXT("Forest side portal key (2 of 3)"), UE::MapForge::MakeSidePortalKey(Forest, TEXT("Side"), 1, 3), FName(TEXT("Side1")));

	// The shipped worlds have no errors.
	for (const TCHAR* Path : { TEXT("/MapForge/Examples/World/MFW_Example_World.MFW_Example_World"), TEXT("/MapForge/Examples/Travel/MFW_Travel.MFW_Travel") })
	{
		const UMapForgeWorldAsset* World = LoadObject<UMapForgeWorldAsset>(nullptr, Path);
		if (!TestNotNull(FString::Printf(TEXT("%s loads"), Path), World))
		{
			continue;
		}
		TArray<FMapForgeWorldIssue> Issues;
		World->Validate(Issues);
		TestEqual(FString::Printf(TEXT("%s: no errors"), Path), JoinIssues(Issues, EMapForgeSeverity::Error), FString());
		AddInfo(FString::Printf(TEXT("%s warnings: %s"), Path, *JoinIssues(Issues, EMapForgeSeverity::Warning)));
	}

	// Broken worlds report the problem on the node and portal.
	UMapForgeWorldAsset* World = NewObject<UMapForgeWorldAsset>(GetTransientPackage());
	World->AddNode(TEXT("Forest"), Forest, FVector2D(0.0, 0.0));
	// A crypt that keeps its side exit count to itself.
	UMapForgeMapType* PrivateCrypt = DuplicateObject<UMapForgeMapType>(Crypt, GetTransientPackage());
	PrivateCrypt->Graph = DuplicateObject<UMapForgeGraph>(Crypt->Graph, GetTransientPackage());
	PrivateCrypt->Graph->SetVariableExposed(PrivateCrypt->Graph->FindVariable(TEXT("SideExitCount"))->ID, false);
	World->AddNode(TEXT("Crypt"), PrivateCrypt, FVector2D(300.0, 0.0));
	World->AddNode(TEXT("Lost"), Cave, FVector2D(600.0, 0.0));
	World->ConnectPortals(TEXT("Forest"), TEXT("MainExit"), TEXT("Crypt"), TEXT("Entry"));
	World->ConnectPortals(TEXT("Crypt"), TEXT("Gate"), TEXT("Forest"), TEXT("Entry"));
	FMapForgeSideAreaRules& Rules = World->SideAreas.AddDefaulted_GetRef();
	Rules.Node = TEXT("Forest");
	FMapForgeSideAreaRule& Good = Rules.Rules.AddDefaulted_GetRef();
	Good.PortalSlot = TEXT("Side");
	Good.Pool.Add(MakeChoice(TEXT("Cave"), Cave));
	FMapForgeSideAreaRule& BadSlot = Rules.Rules.AddDefaulted_GetRef();
	BadSlot.PortalSlot = TEXT("Nowhere");
	BadSlot.Pool.Add(MakeChoice(TEXT("Cave"), Cave));
	FMapForgeSideAreaRules& CryptRules = World->SideAreas.AddDefaulted_GetRef();
	CryptRules.Node = TEXT("Crypt");
	FMapForgeSideAreaRule& NotExposed = CryptRules.Rules.AddDefaulted_GetRef();
	NotExposed.PortalSlot = TEXT("Side");
	NotExposed.ArrivalPortal = TEXT("Back");
	NotExposed.Pool.Add(MakeChoice(TEXT("Cave"), Cave));

	TArray<FMapForgeWorldIssue> Issues;
	World->Validate(Issues);
	TestTrue(TEXT("Link to a portal the Map Type does not place"), HasIssue(Issues, EMapForgeSeverity::Error, TEXT("Crypt"), TEXT("Gate"), TEXT("places no portal")));
	TestTrue(TEXT("Side-area rule on a missing slot"), HasIssue(Issues, EMapForgeSeverity::Error, TEXT("Forest"), TEXT("Nowhere"), TEXT("no such portal slot")));
	TestTrue(TEXT("Side-area rule on a slot whose count is not exposed"), HasIssue(Issues, EMapForgeSeverity::Error, TEXT("Crypt"), TEXT("Side"), TEXT("not bound to an exposed")));
	TestTrue(TEXT("Side area without the arrival portal"), HasIssue(Issues, EMapForgeSeverity::Error, TEXT("Crypt"), TEXT("Side"), TEXT("arrival portal 'Back'")));
	TestTrue(TEXT("Unreachable node"), HasIssue(Issues, EMapForgeSeverity::Warning, TEXT("Lost"), NAME_None, TEXT("unreachable")));
	TestTrue(TEXT("Unlinked portal"), HasIssue(Issues, EMapForgeSeverity::Warning, TEXT("Lost"), TEXT("Entry"), TEXT("not linked")));
	TestFalse(TEXT("Side slot portals are not reported as unlinked"), HasIssue(Issues, EMapForgeSeverity::Warning, TEXT("Forest"), TEXT("Side"), TEXT("not linked")));
	TestFalse(TEXT("A good rule has no problems"), Issues.ContainsByPredicate([](const FMapForgeWorldIssue& I) { return I.Node == TEXT("Forest") && I.Portal == TEXT("Side"); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeWorldEditingTest, "MapForge.World.Editing", UE::MapForge::NetworkEditTests::TestFlags)
bool FMapForgeWorldEditingTest::RunTest(const FString& Parameters)
{
	UMapForgeWorldAsset* World = NewObject<UMapForgeWorldAsset>(GetTransientPackage());
	const int32 A = World->AddNode(TEXT("Forest"), nullptr, FVector2D(0.0, 0.0));
	const int32 B = World->AddNode(TEXT("Forest"), nullptr, FVector2D(10.0, 0.0));
	const int32 C = World->AddNode(TEXT("Crypt"), nullptr, FVector2D(20.0, 0.0));
	TestEqual(TEXT("First id kept"), World->Nodes[A].Id, FName(TEXT("Forest")));
	TestEqual(TEXT("Second id made unique"), World->Nodes[B].Id, FName(TEXT("Forest2")));

	TestNotEqual(TEXT("Link"), World->ConnectPortals(TEXT("Forest"), TEXT("MainExit"), TEXT("Forest2"), TEXT("Entry")), int32(INDEX_NONE));
	TestEqual(TEXT("Same portal twice is refused"), World->ConnectPortals(TEXT("Forest"), TEXT("MainExit"), TEXT("Forest"), TEXT("MainExit")), int32(INDEX_NONE));
	TestEqual(TEXT("Unknown node is refused"), World->ConnectPortals(TEXT("Forest"), TEXT("MainExit"), TEXT("Nope"), TEXT("Entry")), int32(INDEX_NONE));
	// Relinking a portal replaces its old link.
	World->ConnectPortals(TEXT("Forest"), TEXT("MainExit"), TEXT("Crypt"), TEXT("Entry"));
	TestEqual(TEXT("One link per portal"), World->Links.Num(), 1);
	TestEqual(TEXT("Relinked to the crypt"), World->Links[0].ToNode, FName(TEXT("Crypt")));

	FMapForgeSideAreaRules& Rules = World->SideAreas.AddDefaulted_GetRef();
	Rules.Node = TEXT("Forest");
	Rules.Rules.AddDefaulted();
	World->StartNode = TEXT("Forest");

	TestTrue(TEXT("Rename"), World->RenameNode(TEXT("Forest"), TEXT("Woods")));
	TestFalse(TEXT("Rename to a taken id fails"), World->RenameNode(TEXT("Woods"), TEXT("Crypt")));
	TestEqual(TEXT("Rename updates links"), World->Links[0].FromNode, FName(TEXT("Woods")));
	TestEqual(TEXT("Rename updates side areas"), World->SideAreas[0].Node, FName(TEXT("Woods")));
	TestEqual(TEXT("Rename updates the start"), World->StartNode, FName(TEXT("Woods")));

	TestEqual(TEXT("Disconnect"), World->DisconnectPortal(TEXT("Crypt"), TEXT("Entry")), 1);
	World->ConnectPortals(TEXT("Woods"), TEXT("MainExit"), TEXT("Crypt"), TEXT("Entry"));
	TestTrue(TEXT("Remove"), World->RemoveNode(TEXT("Woods")));
	TestEqual(TEXT("Removing a node removes its links"), World->Links.Num(), 0);
	TestEqual(TEXT("... its side areas"), World->SideAreas.Num(), 0);
	TestTrue(TEXT("... and the start"), World->StartNode.IsNone());
	TestEqual(TEXT("Nodes left"), World->Nodes.Num(), 2);
	TestEqual(TEXT("Unique id after removal"), World->MakeUniqueNodeId(TEXT("Crypt")), FName(TEXT("Crypt2")));
	(void)C;
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeProducersTest, "MapForge.Layout.Producers", UE::MapForge::NetworkEditTests::TestFlags)
bool FMapForgeProducersTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::NetworkEditTests;
	const UMapForgeMapType* Forest = LoadObject<UMapForgeMapType>(nullptr, ForestPath);
	if (!TestNotNull(TEXT("Forest loads"), Forest))
	{
		return false;
	}
	TArray<FMapForgeDiagnostic> Diagnostics;
	FMapForgeGenerateRequest Request;
	Request.Graph = Forest->Compile(Diagnostics);
	Request.Seed = 7;
	Request.MaxAttempts = Forest->MaxAttempts;
	const FMapForgeGenerateResult Plain = FMapForgeExecutor::Generate(Request);
	Request.bRecordProducers = true;
	const FMapForgeGenerateResult Recorded = FMapForgeExecutor::Generate(Request);
	if (!TestTrue(TEXT("Generates"), Plain.IsSuccess() && Recorded.IsSuccess()))
	{
		return false;
	}
	TestEqual(TEXT("Recording producers does not change the layout"), Recorded.Layout.Header.LayoutHash, Plain.Layout.Header.LayoutHash);
	TestTrue(TEXT("Not recorded unless asked"), Plain.ElementProducers.IsEmpty());

	const FMapLayout& L = Recorded.Layout;
	int32 Missing = 0;
	auto Check = [&](const FMapForgeId& Id) { Missing += Recorded.ElementProducers.Contains(Id) ? 0 : 1; };
	for (const FMapRegion& E : L.Regions) { Check(E.Id); }
	for (const FMapPath& E : L.Paths) { Check(E.Id); }
	for (const FMapPOI& E : L.POIs) { Check(E.Id); }
	for (const FMapPortal& E : L.Portals) { Check(E.Id); }
	for (const FMapAnchor& E : L.Anchors) { Check(E.Id); }
	TestEqual(TEXT("Every element has a producing node"), Missing, 0);
	for (const FMapPortal& Portal : L.Portals)
	{
		const FString* Producer = Recorded.ElementProducers.Find(Portal.Id);
		TestTrue(FString::Printf(TEXT("Portal %s made by Place Portals (%s)"), *Portal.Key.ToString(), Producer ? **Producer : TEXT("-")),
			Producer && Producer->Contains(TEXT("Place Portals")));
	}
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
