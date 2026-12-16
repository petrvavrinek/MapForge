#include "GameplayTagsManager.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "HAL/PlatformTime.h"
#include "MapForgeMapType.h"
#include "Misc/AutomationTest.h"
#include "Nodes/MapForgeNode_Bounds.h"
#include "Nodes/MapForgeNode_LayoutOutput.h"
#include "Nodes/MapForgeNode_PoissonPoints.h"
#include "Nodes/MapForgeNode_VoronoiRegions.h"
#include "Nodes/MapForgeNodes_Points.h"
#include "Nodes/MapForgeNodes_Subgraph.h"
#include "Nodes/MapForgeNodes_Topology.h"
#include "Nodes/MapForgeNodes_Values.h"
#include "Serialization/BitReader.h"
#include "Serialization/BitWriter.h"
#include "Tests/MapForgeTestValues.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::VariableTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** Bounds -> Poisson -> Voronoi -> Layout Output, with MapSize bound to both sizes and Spacing to the point distance. */
	TStrongObjectPtr<UMapForgeGraph> MakeGraph()
	{
		TStrongObjectPtr<UMapForgeGraph> Graph(NewObject<UMapForgeGraph>(GetTransientPackage()));
		Graph->AddNode(UMapForgeNode_Bounds::StaticClass(), TEXT("Bounds"));
		Graph->AddNode(UMapForgeNode_PoissonPoints::StaticClass(), TEXT("Poisson"));
		Graph->AddNode(UMapForgeNode_VoronoiRegions::StaticClass(), TEXT("Voronoi"));
		Graph->AddNode(UMapForgeNode_LayoutOutput::StaticClass(), TEXT("Output"));
		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Poisson"), TEXT("Domain"));
		Graph->AddLink(TEXT("Poisson"), TEXT("Points"), TEXT("Voronoi"), TEXT("Points"));
		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Voronoi"), TEXT("Domain"));
		Graph->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Output"), TEXT("Domain"));
		Graph->AddLink(TEXT("Voronoi"), TEXT("Regions"), TEXT("Output"), TEXT("Regions"));
		Graph->BindNumber(TEXT("Bounds"), TEXT("SizeX"), TEXT("MapSize"), 20000.0);
		Graph->BindNumber(TEXT("Bounds"), TEXT("SizeY"), TEXT("MapSize"), 20000.0);
		Graph->BindNumber(TEXT("Poisson"), TEXT("MinDistance"), TEXT("Spacing"), 3000.0);
		return Graph;
	}

	template<typename T>
	const T* FindNode(const TSharedPtr<const FMapForgeCompiledGraph>& Compiled)
	{
		for (const FMapForgeCompiledNode& Node : Compiled->Nodes)
		{
			if (const T* Found = Cast<T>(Node.Node.Get()))
			{
				return Found;
			}
		}
		return nullptr;
	}

	bool HasMessage(const TArray<FMapForgeDiagnostic>& Diagnostics, EMapForgeSeverity Severity, const TCHAR* Text)
	{
		return Diagnostics.ContainsByPredicate([&](const FMapForgeDiagnostic& D) { return D.Severity == Severity && D.Message.Contains(Text); });
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeVariableBindingTest, "MapForge.Variables.Binding", UE::MapForge::VariableTests::TestFlags)
bool FMapForgeVariableBindingTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::VariableTests;

	const TStrongObjectPtr<UMapForgeGraph> Graph = MakeGraph();
	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Base = Graph->Compile(Diagnostics);
	if (!TestTrue(TEXT("Graph compiles"), Base.IsValid()) || !TestNotNull(TEXT("Bounds node"), FindNode<UMapForgeNode_Bounds>(Base)))
	{
		return false;
	}
	TestEqual(TEXT("One variable drives both sizes"), Graph->GetVariables().Num(), 2);
	TestEqual(TEXT("The default reaches the setting"), double(FindNode<UMapForgeNode_Bounds>(Base)->SizeX), 20000.0);

	// Applying values copies only the nodes they change.
	const FMapForgeVariableOverrides Larger = FMapForgeVariableOverrides::FromNumbers(Graph.Get(), { { TEXT("MapSize"), 30000.0 } });
	const TSharedPtr<const FMapForgeCompiledGraph> Applied = FMapForgeCompiler::ApplyOverrides(Base.ToSharedRef(), Larger, Diagnostics);
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(Diagnostics, Larger);
	if (!TestTrue(TEXT("Overrides apply"), Applied.IsValid() && Compiled.IsValid()))
	{
		return false;
	}
	TestEqual(TEXT("The override reaches X"), double(FindNode<UMapForgeNode_Bounds>(Applied)->SizeX), 30000.0);
	TestEqual(TEXT("The override reaches Y"), double(FindNode<UMapForgeNode_Bounds>(Applied)->SizeY), 30000.0);
	TestEqual(TEXT("The compiled graph it came from keeps its values"), double(FindNode<UMapForgeNode_Bounds>(Base)->SizeX), 20000.0);
	TestTrue(TEXT("Unchanged nodes are shared"), FindNode<UMapForgeNode_PoissonPoints>(Applied) == FindNode<UMapForgeNode_PoissonPoints>(Base));
	TestEqual(TEXT("Applying and compiling give one version"), Applied->GraphVersion, Compiled->GraphVersion);
	TestNotEqual(TEXT("Other values give another version"), Applied->GraphVersion, Base->GraphVersion);
	const TSharedPtr<const FMapForgeCompiledGraph> Same = FMapForgeCompiler::ApplyOverrides(Base.ToSharedRef(),
		FMapForgeVariableOverrides::FromNumbers(Graph.Get(), { { TEXT("MapSize"), 20000.0 } }), Diagnostics);
	TestEqual(TEXT("An override equal to the default changes nothing"), Same->GraphVersion, Base->GraphVersion);

	// Bindings and overrides follow the id, not the name.
	const FGuid Id = Graph->FindVariable(TEXT("MapSize"))->ID;
	TestTrue(TEXT("Rename"), Graph->RenameVariable(Id, TEXT("Extent")));
	TestFalse(TEXT("A taken name is refused"), Graph->RenameVariable(Id, TEXT("Spacing")));
	const TSharedPtr<const FMapForgeCompiledGraph> Renamed = Graph->Compile(Diagnostics, Larger);
	TestTrue(TEXT("Same result after a rename"), Renamed && Renamed->GraphVersion == Applied->GraphVersion);

	// A private variable still drives its settings but cannot be overridden.
	Graph->SetVariableExposed(Id, false);
	Diagnostics.Reset();
	const TSharedPtr<const FMapForgeCompiledGraph> Private = Graph->Compile(Diagnostics, Larger);
	TestTrue(TEXT("Private: the override is ignored"), Private && Private->GraphVersion == Base->GraphVersion);
	TestTrue(TEXT("Private: with a warning"), Diagnostics.ContainsByPredicate([](const FMapForgeDiagnostic& D) { return D.Severity == EMapForgeSeverity::Warning; }));
	Graph->SetVariableExposed(Id, true);

	// Removing the variable gives the settings back.
	UMapForgeNode_Bounds* Bounds = CastChecked<UMapForgeNode_Bounds>(Graph->FindNodeByName(TEXT("Bounds")));
	Bounds->SizeX = 12000.f;
	Graph->RemoveVariable(Id);
	Diagnostics.Reset();
	const TSharedPtr<const FMapForgeCompiledGraph> Unbound = Graph->Compile(Diagnostics);
	TestTrue(TEXT("Without the variable the setting's own value counts"), Unbound && FindNode<UMapForgeNode_Bounds>(Unbound)->SizeX == 12000.f);

	// A type that does not fit is an error, not a silent conversion.
	const FGuid Name = Graph->AddVariable(TEXT("Label"), EPropertyBagPropertyType::Name);
	Bounds->BindToVariable(FMapForgeSettingPath(TEXT("SizeX")), Name);
	Diagnostics.Reset();
	TestFalse(TEXT("A Name cannot set a size"), Graph->Compile(Diagnostics).IsValid());
	TestTrue(TEXT("The error names the node"), Diagnostics.ContainsByPredicate([Bounds](const FMapForgeDiagnostic& D) { return D.NodeGuid == Bounds->GetNodeGuid(); }));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeVariableArrayTest, "MapForge.Variables.ArrayEntries", UE::MapForge::VariableTests::TestFlags)
bool FMapForgeVariableArrayTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;

	const TStrongObjectPtr<UMapForgeGraph> Graph(NewObject<UMapForgeGraph>(GetTransientPackage()));
	UMapForgeNode_PlacePortals* Portals = CastChecked<UMapForgeNode_PlacePortals>(Graph->AddNode(UMapForgeNode_PlacePortals::StaticClass(), TEXT("Portals")));
	TestTrue(TEXT("Bind a slot's count"), Graph->BindNumber(TEXT("Portals"), TEXT("Slots[2].Count"), TEXT("SideExitCount"), 1.0));
	AddExpectedError(TEXT("BindVariable cannot bind"), EAutomationExpectedErrorFlags::Contains, 1);
	TestFalse(TEXT("No such slot"), Graph->BindNumber(TEXT("Portals"), TEXT("Slots[9].Count"), TEXT("SideExitCount"), 1.0));
	const FName Key = Portals->Slots[2].Key;

	auto GetSlot = [&](const FMapForgeVariableOverrides& Overrides)
	{
		TArray<FMapForgePortalSlotInfo> Slots;
		Graph->GetPortalSlots(Slots, Overrides);
		const FMapForgePortalSlotInfo* Slot = Slots.FindByPredicate([Key](const FMapForgePortalSlotInfo& S) { return S.Key == Key; });
		return Slot ? *Slot : FMapForgePortalSlotInfo();
	};
	const FMapForgeVariableOverrides Three = FMapForgeVariableOverrides::FromNumbers(Graph.Get(), { { TEXT("SideExitCount"), 3.0 } });
	TestEqual(TEXT("Slot count from the variable"), GetSlot(Three).Count, 3);
	TestEqual(TEXT("Worlds find the variable"), GetSlot(Three).CountVariable, Graph->FindVariable(TEXT("SideExitCount"))->ID);

	Portals->Slots.Swap(0, 2);
	TestEqual(TEXT("The binding follows the slot when slots are reordered"), GetSlot(Three).Count, 3);

	Portals->Slots.RemoveAt(0);
	TestEqual(TEXT("A deleted slot takes its binding along"), Portals->RemoveStaleBindings(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeVariableValueNodeTest, "MapForge.Variables.ValueNodes", UE::MapForge::VariableTests::TestFlags)
bool FMapForgeVariableValueNodeTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::VariableTests;

	// MinDistance = MapSize * 0.1, through a Get node, a Math node and a value pin.
	const TStrongObjectPtr<UMapForgeGraph> Graph = MakeGraph();
	UMapForgeNode* Poisson = Graph->FindNodeByName(TEXT("Poisson"));
	const FMapForgeSettingPath Distance(TEXT("MinDistance"));
	Poisson->ShowAsPin(Distance);
	CastChecked<UMapForgeNode_PoissonPoints>(Poisson)->MinDistance = 2500.f;

	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Unlinked = Graph->Compile(Diagnostics);
	TestTrue(TEXT("An unlinked pin keeps the setting's own value"), Unlinked && FindNode<UMapForgeNode_PoissonPoints>(Unlinked)->MinDistance == 2500.f);

	UMapForgeNode_GetVariable* Get = CastChecked<UMapForgeNode_GetVariable>(Graph->AddNode(UMapForgeNode_GetVariable::StaticClass(), TEXT("Get")));
	Get->Variable = Graph->FindVariable(TEXT("MapSize"))->ID;
	UMapForgeNode_Math* Math = CastChecked<UMapForgeNode_Math>(Graph->AddNode(UMapForgeNode_Math::StaticClass(), TEXT("Math")));
	Math->B = 0.1;
	Graph->AddLink(TEXT("Get"), UMapForgeValueNode::ResultPinName, TEXT("Math"), FMapForgeSettingPath(TEXT("A")).GetPinName());
	Graph->AddLink(TEXT("Math"), UMapForgeValueNode::ResultPinName, TEXT("Poisson"), Distance.GetPinName());

	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(Diagnostics);
	if (!TestTrue(TEXT("Graph with value nodes compiles"), Compiled.IsValid()))
	{
		LogDiagnostics(Diagnostics, TEXT("Value node test: "));
		return false;
	}
	TestEqual(TEXT("The result reaches the setting"), double(FindNode<UMapForgeNode_PoissonPoints>(Compiled)->MinDistance), 2000.0, 0.01);
	TestNull(TEXT("Value nodes are not generation steps"), FindNode<UMapForgeValueNode>(Compiled));
	const TSharedPtr<const FMapForgeCompiledGraph> Larger = Tests::WithValues(Compiled, { { TEXT("MapSize"), 30000.0 } });
	TestEqual(TEXT("It follows overrides"), double(FindNode<UMapForgeNode_PoissonPoints>(Larger)->MinDistance), 3000.0, 0.01);

	FMapForgeGenerateRequest Request;
	Request.Graph = Larger;
	TestTrue(TEXT("It generates"), FMapForgeExecutor::Generate(Request).IsSuccess());

	// Math nodes on their own.
	UMapForgeNode_Math* Divide = NewObject<UMapForgeNode_Math>();
	Divide->Operation = EMapForgeMathOperation::Divide;
	Divide->B = 0.0;
	TestEqual(TEXT("Dividing by zero gives 0"), Divide->Evaluate([](FName Property) { return Property == TEXT("A") ? 5.0 : 0.0; }), 0.0);
	UMapForgeNode_MapRange* Range = NewObject<UMapForgeNode_MapRange>();
	auto RangeInput = [](FName Property)
	{
		return Property == TEXT("Value") ? 20.0 : Property == TEXT("InMin") ? 1.0 : Property == TEXT("InMax") ? 10.0 : Property == TEXT("OutMin") ? 2.0 : 6.0;
	};
	TestEqual(TEXT("Map Range clamps"), Range->Evaluate(RangeInput), 6.0);

	// A loop of value nodes is an error.
	Graph->AddLink(TEXT("Math"), UMapForgeValueNode::ResultPinName, TEXT("Math"), FMapForgeSettingPath(TEXT("B")).GetPinName());
	Diagnostics.Reset();
	TestFalse(TEXT("A loop does not compile"), Graph->Compile(Diagnostics).IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeVariableSubgraphTest, "MapForge.Variables.Subgraph", UE::MapForge::VariableTests::TestFlags)
bool FMapForgeVariableSubgraphTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::VariableTests;

	// The inner graph makes the points, with its own Spacing variable.
	const TStrongObjectPtr<UMapForgeGraph> Inner(NewObject<UMapForgeGraph>(GetTransientPackage(), TEXT("MFG_Test_PointsSubgraph")));
	UMapForgeNode_SubgraphInput* In = CastChecked<UMapForgeNode_SubgraphInput>(Inner->AddNode(UMapForgeNode_SubgraphInput::StaticClass(), TEXT("In")));
	In->PinName = TEXT("Domain");
	In->Type = EMapForgeDataType::Domain;
	Inner->AddNode(UMapForgeNode_PoissonPoints::StaticClass(), TEXT("Points"));
	UMapForgeNode_SubgraphOutput* Out = CastChecked<UMapForgeNode_SubgraphOutput>(Inner->AddNode(UMapForgeNode_SubgraphOutput::StaticClass(), TEXT("Out")));
	Out->PinName = TEXT("Points");
	Out->Type = EMapForgeDataType::Points;
	Inner->AddLink(TEXT("In"), UMapForgeNode_SubgraphInput::OutputPinName, TEXT("Points"), TEXT("Domain"));
	Inner->AddLink(TEXT("Points"), TEXT("Points"), TEXT("Out"), UMapForgeNode_SubgraphOutput::InputPinName);
	Inner->BindNumber(TEXT("Points"), TEXT("MinDistance"), TEXT("Spacing"), 4000.0);

	const TStrongObjectPtr<UMapForgeGraph> Outer = MakeGraph();
	UMapForgeNode_Subgraph* Sub = CastChecked<UMapForgeNode_Subgraph>(Outer->AddNode(UMapForgeNode_Subgraph::StaticClass(), TEXT("Sub")));
	Sub->Graph = Inner.Get();
	Outer->Links.RemoveAll([&](const FMapForgeGraphLink& L) { return L.ToPin == TEXT("Points"); });
	Outer->AddLink(TEXT("Bounds"), TEXT("Domain"), TEXT("Sub"), TEXT("Domain"));
	Outer->AddLink(TEXT("Sub"), TEXT("Points"), TEXT("Voronoi"), TEXT("Points"));

	auto InnerDistance = [&](const FMapForgeVariableOverrides& Overrides) -> double
	{
		TArray<FMapForgeDiagnostic> Diagnostics;
		const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Outer->Compile(Diagnostics, Overrides);
		const FMapForgeCompiledNode* Node = Compiled ? Compiled->Nodes.FindByPredicate([](const FMapForgeCompiledNode& N) { return N.Subgraph.IsValid(); }) : nullptr;
		if (!Node)
		{
			LogDiagnostics(Diagnostics, TEXT("Subgraph variable test: "));
			return -1.0;
		}
		return FindNode<UMapForgeNode_PoissonPoints>(Node->Subgraph)->MinDistance;
	};
	const FMapForgeVariableOverrides Wide = FMapForgeVariableOverrides::FromNumbers(Outer.Get(), { { TEXT("Spacing"), 5000.0 } });
	TestEqual(TEXT("Same-named variables do not connect by themselves"), InnerDistance(Wide), 4000.0);
	Sub->VariableOverrides.SetNumber(Inner.Get(), TEXT("Spacing"), 4500.0);
	TestEqual(TEXT("The Subgraph node overrides the inner default"), InnerDistance(Wide), 4500.0);
	TestTrue(TEXT("Bind the inner variable"), Outer->BindVariable(TEXT("Sub"), TEXT("Spacing"), TEXT("Spacing")));
	TestEqual(TEXT("A bound inner variable follows the outer one"), InnerDistance(Wide), 5000.0);
	TestEqual(TEXT("And its default"), InnerDistance({}), 3000.0);

	Inner->SetVariableExposed(Inner->FindVariable(TEXT("Spacing"))->ID, false);
	TestEqual(TEXT("A private inner variable loses its binding"), Sub->RemoveStaleBindings(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeVariableOverridesTest, "MapForge.Variables.Overrides", UE::MapForge::VariableTests::TestFlags)
bool FMapForgeVariableOverridesTest::RunTest(const FString& Parameters)
{
	const TStrongObjectPtr<UMapForgeGraph> Graph(NewObject<UMapForgeGraph>(GetTransientPackage()));
	TestTrue(TEXT("Bool"), Graph->AddVariableByTypeName(TEXT("Open"), TEXT("Bool"), TEXT("False")));
	TestTrue(TEXT("Int"), Graph->AddVariableByTypeName(TEXT("Count"), TEXT("Int"), TEXT("2")));
	TestTrue(TEXT("Float"), Graph->AddVariableByTypeName(TEXT("Size"), TEXT("Float"), TEXT("1.5")));
	TestTrue(TEXT("Name"), Graph->AddVariableByTypeName(TEXT("Label"), TEXT("Name"), TEXT("Old")));
	TestTrue(TEXT("Vector"), Graph->AddVariableByTypeName(TEXT("Offset"), TEXT("Vector2D"), TEXT("(X=1,Y=2)")));
	TestTrue(TEXT("Tag"), Graph->AddVariableByTypeName(TEXT("Kind"), TEXT("GameplayTag"), TEXT("")));
	TestTrue(TEXT("Enum"), Graph->AddVariableByTypeName(TEXT("Where"), StaticEnum<EMapForgePortalPlacement>()->GetPathName(), TEXT("Wall")));
	TestTrue(TEXT("Asset"), Graph->AddVariableByTypeName(TEXT("Mesh"), TEXT("/Script/Engine.StaticMesh"), TEXT("")));
	TestEqual(TEXT("The default is read from text"), Graph->GetVariableDefault(Graph->FindVariable(TEXT("Count"))->ID).ToNumber(), 2.0);

	FGameplayTagContainer AllTags;
	UGameplayTagsManager::Get().RequestAllGameplayTags(AllTags, /*OnlyIncludeDictionaryTags*/ false);
	const FString TagName = AllTags.Num() > 0 ? AllTags.GetByIndex(0).ToString() : FString();

	FMapForgeVariableOverrides Overrides;
	TestTrue(TEXT("Set bool"), Overrides.SetText(Graph.Get(), TEXT("Open"), TEXT("True")));
	TestTrue(TEXT("Set int"), Overrides.SetNumber(Graph.Get(), TEXT("Count"), 7.0));
	TestTrue(TEXT("Set float"), Overrides.SetNumber(Graph.Get(), TEXT("Size"), 0.1));
	TestTrue(TEXT("Set name"), Overrides.SetText(Graph.Get(), TEXT("Label"), TEXT("New")));
	TestTrue(TEXT("Set vector"), Overrides.SetText(Graph.Get(), TEXT("Offset"), TEXT("(X=3.25,Y=-4)")));
	TestTrue(TEXT("Set tag"), Overrides.SetText(Graph.Get(), TEXT("Kind"), FString::Printf(TEXT("(TagName=\"%s\")"), *TagName)));
	TestTrue(TEXT("Set enum"), Overrides.SetText(Graph.Get(), TEXT("Where"), TEXT("Region")));
	TestTrue(TEXT("Set asset"), Overrides.SetText(Graph.Get(), TEXT("Mesh"), TEXT("/Engine/BasicShapes/Cube.Cube")));
	TestEqual(TEXT("Every variable is overridden"), Overrides.Num(), 8);

	// The replicated request carries every type.
	FNetBitWriter Writer(nullptr, 8192);
	bool bSuccess = true;
	Overrides.NetSerialize(Writer, nullptr, bSuccess);
	TestTrue(TEXT("Written"), bSuccess && !Writer.IsError());
	FNetBitReader Reader(nullptr, Writer.GetData(), Writer.GetNumBits());
	FMapForgeVariableOverrides Received;
	Received.SetNumber(Graph.Get(), TEXT("Count"), 99.0);
	Received.NetSerialize(Reader, nullptr, bSuccess);
	TestTrue(TEXT("Read"), bSuccess && !Reader.IsError());
	TestEqual(TEXT("Received values are the sent ones"), Received.ToString(), Overrides.ToString());
	TestTrue(TEXT("And compare equal"), Received == Overrides);

	// Layers: the later one wins, the rest stays.
	FMapForgeVariableOverrides Extra;
	Extra.SetNumber(Graph.Get(), TEXT("Count"), 1.0);
	Overrides.Append(Extra);
	TestEqual(TEXT("Append replaces"), Overrides.Find(Graph->FindVariable(TEXT("Count"))->ID).ToNumber(), 1.0);
	TestEqual(TEXT("Append keeps the others"), Overrides.Num(), 8);
	TestTrue(TEXT("Remove"), Overrides.Remove(Graph->FindVariable(TEXT("Count"))->ID));
	TestEqual(TEXT("Removed"), Overrides.Num(), 7);

	// Changing the order or the type of variables keeps the values that still fit.
	const FGuid Count = Graph->FindVariable(TEXT("Count"))->ID;
	Graph->MoveVariable(Count, 0);
	TestEqual(TEXT("Moved to the top"), Graph->GetVariables()[0].ID, Count);
	TestTrue(TEXT("Type change"), Graph->SetVariableType(Count, EPropertyBagPropertyType::Double));
	TestEqual(TEXT("The default converts"), Graph->GetVariableDefault(Count).ToNumber(), 2.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeVariableApplyCostTest, "MapForge.Variables.ApplyCost", UE::MapForge::VariableTests::TestFlags)
bool FMapForgeVariableApplyCostTest::RunTest(const FString& Parameters)
{
	const UMapForgeMapType* MapType = LoadObject<UMapForgeMapType>(nullptr, TEXT("/MapForge/Examples/Forest/MFMT_Example_Forest.MFMT_Example_Forest"));
	if (!MapType || !MapType->Graph)
	{
		AddWarning(TEXT("MFMT_Example_Forest not found; run Plugins/MapForge/Scripts/create_example_content.py."));
		return true;
	}
	TArray<FMapForgeDiagnostic> Diagnostics;
	constexpr int32 Runs = 20;
	TSharedPtr<const FMapForgeCompiledGraph> Compiled;
	double Start = FPlatformTime::Seconds();
	for (int32 Run = 0; Run < Runs; ++Run)
	{
		Compiled = MapType->Graph->Compile(Diagnostics);
	}
	const double CompileMs = (FPlatformTime::Seconds() - Start) * 1000.0 / Runs;
	if (!TestTrue(TEXT("Forest compiles"), Compiled.IsValid()))
	{
		return false;
	}
	const FMapForgeVariableOverrides Overrides = FMapForgeVariableOverrides::FromNumbers(MapType->Graph, { { TEXT("AreaLevel"), 4.0 }, { TEXT("CampCount"), 7.0 } });
	Start = FPlatformTime::Seconds();
	for (int32 Run = 0; Run < Runs; ++Run)
	{
		TestTrue(TEXT("Values apply"), FMapForgeCompiler::ApplyOverrides(Compiled.ToSharedRef(), Overrides, Diagnostics).IsValid());
	}
	const double ApplyMs = (FPlatformTime::Seconds() - Start) * 1000.0 / Runs;
	AddInfo(FString::Printf(TEXT("Forest: compile %.3f ms, apply 2 values %.3f ms"), CompileMs, ApplyMs));
	TestTrue(TEXT("Applying values is cheaper than compiling"), ApplyMs < CompileMs);
	return true;
}

#endif
