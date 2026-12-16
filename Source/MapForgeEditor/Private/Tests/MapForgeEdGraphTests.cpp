#include "EdGraph/EdGraphPin.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeEdGraph.h"
#include "Graph/MapForgeEdGraphNode.h"
#include "Graph/MapForgeEdGraphSchema.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "Misc/AutomationTest.h"
#include "Nodes/MapForgeNode_Bounds.h"
#include "Nodes/MapForgeNode_PoissonPoints.h"
#include "Nodes/MapForgeNodes_Values.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"
#include "Variables/MapForgeVariableEditing.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::EdGraphTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** Everything generation and the editor read: nodes, links (in order), variables, editor positions. */
	FString Describe(const UMapForgeGraph& Graph)
	{
		FString Out;
		for (const UMapForgeNode* Node : Graph.Nodes)
		{
			Out += FString::Printf(TEXT("N %s %s %s @%s\n"), *Node->GetNodeGuid().ToString(), *Node->GetNodeName().ToString(),
				*Node->GetClass()->GetName(), *Node->GetEditorPosition().ToString());
		}
		for (const FMapForgeGraphLink& Link : Graph.Links)
		{
			Out += FString::Printf(TEXT("L %s.%s -> %s.%s\n"), *Link.FromNode.ToString(), *Link.FromPin.ToString(), *Link.ToNode.ToString(), *Link.ToPin.ToString());
		}
		Out += FString::Printf(TEXT("V %d C %d\n"), Graph.GetVariables().Num(), Graph.Comments.Num());
		return Out;
	}

	uint64 GraphVersion(const UMapForgeGraph& Graph)
	{
		TArray<FMapForgeDiagnostic> Diagnostics;
		const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph.Compile(Diagnostics);
		return Compiled ? Compiled->GraphVersion : 0;
	}

	UMapForgeEdGraph* MakeMirror(UMapForgeGraph* Graph)
	{
		UMapForgeEdGraph* EdGraph = NewObject<UMapForgeEdGraph>(GetTransientPackage(), NAME_None, RF_Transient);
		EdGraph->Init(Graph);
		return EdGraph;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeEdGraphRoundTripTest, "MapForge.Editor.GraphMirror.RoundTrip", UE::MapForge::EdGraphTests::TestFlags)
bool FMapForgeEdGraphRoundTripTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::EdGraphTests;

	const UMapForgeGraph* Asset = LoadObject<UMapForgeGraph>(nullptr, TEXT("/MapForge/Examples/Forest/MFG_Example_Forest.MFG_Example_Forest"));
	if (!Asset)
	{
		AddWarning(TEXT("MFG_Example_Forest not found; run Plugins/MapForge/Scripts/create_example_content.py."));
		return true;
	}
	// Work on a copy: the test must not dirty the example asset.
	const TStrongObjectPtr<UMapForgeGraph> Graph(DuplicateObject<UMapForgeGraph>(Asset, GetTransientPackage()));
	const uint64 VersionBefore = GraphVersion(*Graph);
	TestNotEqual(TEXT("Forest graph compiles"), VersionBefore, uint64(0));

	UMapForgeEdGraph* EdGraph = MakeMirror(Graph.Get());
	const FString AfterOpen = Describe(*Graph); // Opening may lay out graphs without positions; nothing else.

	TestEqual(TEXT("One mirror node per runtime node"), EdGraph->GetMapForgeNodes().Num(), Graph->Nodes.Num());
	int32 MirrorLinks = 0;
	for (const UMapForgeEdGraphNode* Node : EdGraph->GetMapForgeNodes())
	{
		for (const UEdGraphPin* Pin : Node->Pins)
		{
			MirrorLinks += Pin->Direction == EGPD_Input ? Pin->LinkedTo.Num() : 0;
		}
	}
	TestEqual(TEXT("One mirror link per runtime link"), MirrorLinks, Graph->Links.Num());

	TestFalse(TEXT("Writing an unedited mirror back changes nothing"), EdGraph->SyncToRuntime());
	TestEqual(TEXT("Runtime graph unchanged by open + sync"), Describe(*Graph), AfterOpen);
	TestEqual(TEXT("Graph version unchanged"), GraphVersion(*Graph), VersionBefore);

	// Rebuild (as after undo) and sync again: still a fixed point.
	EdGraph->RebuildFromRuntime();
	TestFalse(TEXT("Rebuilt mirror writes back nothing"), EdGraph->SyncToRuntime());
	TestEqual(TEXT("Runtime graph unchanged by rebuild + sync"), Describe(*Graph), AfterOpen);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeEdGraphEditTest, "MapForge.Editor.GraphMirror.Edits", UE::MapForge::EdGraphTests::TestFlags)
bool FMapForgeEdGraphEditTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::EdGraphTests;

	const TStrongObjectPtr<UMapForgeGraph> Graph(NewObject<UMapForgeGraph>(GetTransientPackage()));
	Graph->AddNode(UMapForgeNode_Bounds::StaticClass(), TEXT("Bounds"));
	UMapForgeEdGraph* EdGraph = MakeMirror(Graph.Get());
	const UMapForgeEdGraphSchema* Schema = CastChecked<UMapForgeEdGraphSchema>(EdGraph->GetSchema());

	// Add a node in the mirror: it joins the runtime graph with a unique name and its position.
	UMapForgeEdGraphNode* Poisson = EdGraph->CreateMapForgeNode(UMapForgeNode_PoissonPoints::StaticClass(), FVector2f(400.f, 32.f), false);
	if (!TestNotNull(TEXT("Mirror node created"), Poisson))
	{
		return false;
	}
	TestTrue(TEXT("Adding a node is written back"), EdGraph->SyncToRuntime());
	TestEqual(TEXT("Runtime graph has the new node"), Graph->Nodes.Num(), 2);
	TestTrue(TEXT("New runtime node is owned by the graph"), Poisson->RuntimeNode && Poisson->RuntimeNode->GetOuter() == Graph.Get());
	TestEqual(TEXT("Position written back"), Poisson->RuntimeNode->GetEditorPosition(), FIntPoint(Poisson->NodePosX, Poisson->NodePosY));

	// Connect Bounds.Domain -> Poisson.Domain through the schema.
	UMapForgeEdGraphNode* Bounds = EdGraph->FindNodeByGuid(Graph->FindNodeByName(TEXT("Bounds"))->GetNodeGuid());
	UEdGraphPin* DomainOut = Bounds ? Bounds->FindPin(TEXT("Domain"), EGPD_Output) : nullptr;
	UEdGraphPin* DomainIn = Poisson->FindPin(TEXT("Domain"), EGPD_Input);
	UEdGraphPin* PointsOut = Poisson->FindPin(TEXT("Points"), EGPD_Output);
	if (!TestTrue(TEXT("Pins exist"), DomainOut && DomainIn && PointsOut))
	{
		return false;
	}

	const FPinConnectionResponse Bad = Schema->CanCreateConnection(PointsOut, DomainOut);
	TestEqual(TEXT("Output to output is refused"), Bad.Response, CONNECT_RESPONSE_DISALLOW);
	TestTrue(TEXT("Schema connects matching types"), Schema->TryCreateConnection(DomainOut, DomainIn));
	TestTrue(TEXT("Link is written back"), EdGraph->SyncToRuntime());
	TestEqual(TEXT("Runtime graph has one link"), Graph->Links.Num(), 1);
	if (Graph->Links.Num() == 1)
	{
		TestEqual(TEXT("Link source"), Graph->Links[0].FromNode, Bounds->RuntimeNode->GetNodeGuid());
		TestEqual(TEXT("Link target"), Graph->Links[0].ToNode, Poisson->RuntimeNode->GetNodeGuid());
	}

	// Moving a node writes only the position.
	Poisson->NodePosX += 64;
	TestTrue(TEXT("Move is written back"), EdGraph->SyncToRuntime());
	TestEqual(TEXT("Moved position"), Poisson->RuntimeNode->GetEditorPosition().X, Poisson->NodePosX);

	// Break the link and delete the node.
	Schema->BreakPinLinks(*DomainIn, true);
	TestTrue(TEXT("Break is written back"), EdGraph->SyncToRuntime());
	TestEqual(TEXT("Runtime graph has no links"), Graph->Links.Num(), 0);
	Poisson->DestroyNode();
	TestTrue(TEXT("Delete is written back"), EdGraph->SyncToRuntime());
	TestEqual(TEXT("Runtime graph back to one node"), Graph->Nodes.Num(), 1);
	TestFalse(TEXT("Nothing left to write"), EdGraph->SyncToRuntime());

	// Deleting a node that is still linked removes its links too (e.g. a reroute between two nodes).
	UMapForgeEdGraphNode* Linked = EdGraph->CreateMapForgeNode(UMapForgeNode_PoissonPoints::StaticClass(), FVector2f(400.f, 32.f), false);
	TestTrue(TEXT("Relinked"), Linked && Schema->TryCreateConnection(DomainOut, Linked->FindPin(TEXT("Domain"), EGPD_Input)));
	EdGraph->SyncToRuntime();
	TestEqual(TEXT("Linked node has its link"), Graph->Links.Num(), 1);
	Linked->DestroyNode();
	TestTrue(TEXT("Delete of a linked node is written back"), EdGraph->SyncToRuntime());
	TestEqual(TEXT("Its links are gone"), Graph->Links.Num(), 0);

	// A dangling link already saved in the asset (from before this fix) is repaired on the next sync.
	FMapForgeGraphLink& Stale = Graph->Links.AddDefaulted_GetRef();
	Stale.FromNode = Bounds->RuntimeNode->GetNodeGuid();
	Stale.FromPin = TEXT("Domain");
	Stale.ToNode = FGuid::NewGuid();
	Stale.ToPin = TEXT("In");
	TestTrue(TEXT("Dangling link is removed"), EdGraph->SyncToRuntime() && Graph->Links.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeEdGraphVariablesTest, "MapForge.Editor.GraphMirror.Variables", UE::MapForge::EdGraphTests::TestFlags)
bool FMapForgeEdGraphVariablesTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::EdGraphTests;

	const TStrongObjectPtr<UMapForgeGraph> Graph(NewObject<UMapForgeGraph>(GetTransientPackage(), NAME_None, RF_Transactional));
	UMapForgeNode_Bounds* Bounds = CastChecked<UMapForgeNode_Bounds>(Graph->AddNode(UMapForgeNode_Bounds::StaticClass(), TEXT("Bounds")));
	Bounds->SizeX = 12345.f;
	const FMapForgeSettingPath SizeX(TEXT("SizeX"));
	const FMapForgeSettingPath SizeY(TEXT("SizeY"));

	// Promote: a variable with the setting's value, bound to it.
	const FGuid Promoted = UE::MapForge::Editor::PromoteToVariable(*Bounds, SizeX);
	const FPropertyBagPropertyDesc* Variable = Graph->FindVariable(Promoted);
	if (!TestNotNull(TEXT("Promoted variable"), Variable))
	{
		return false;
	}
	TestEqual(TEXT("Named after the setting"), Variable->Name, FName(TEXT("SizeX")));
	TestEqual(TEXT("With its value"), Graph->GetVariableDefault(Promoted).ToNumber(), 12345.0);
	TestTrue(TEXT("Setting is bound"), Bounds->FindBinding(SizeX) && Bounds->FindBinding(SizeX)->Variable == Promoted);

	// Show as Pin, then link a Get node to it through the schema.
	UE::MapForge::Editor::ShowSettingAsPin(*Bounds, SizeY);
	const FGuid Label = Graph->AddVariable(TEXT("Label"), EPropertyBagPropertyType::Name);
	UMapForgeEdGraph* EdGraph = MakeMirror(Graph.Get());
	const UMapForgeEdGraphSchema* Schema = CastChecked<UMapForgeEdGraphSchema>(EdGraph->GetSchema());
	UMapForgeEdGraphNode* BoundsNode = EdGraph->FindNodeByGuid(Bounds->GetNodeGuid());
	UEdGraphPin* ValuePin = BoundsNode ? BoundsNode->FindPin(SizeY.GetPinName(), EGPD_Input) : nullptr;
	if (!TestNotNull(TEXT("Value pin"), ValuePin))
	{
		return false;
	}
	auto AddGet = [&](const FGuid& Id)
	{
		const UEdGraphNode* Node = UMapForgeEdGraphSchema::MakeGetVariableAction(*Graph, Id)->PerformAction(EdGraph, nullptr, FVector2f(-300.f, 0.f), false);
		return Node ? Node->FindPin(UMapForgeValueNode::ResultPinName, EGPD_Output) : nullptr;
	};
	UEdGraphPin* SizeOut = AddGet(Promoted);
	UEdGraphPin* LabelOut = AddGet(Label);
	UEdGraphPin* DomainOut = BoundsNode->FindPin(TEXT("Domain"), EGPD_Output);
	if (!TestTrue(TEXT("Get nodes have a result pin"), SizeOut && LabelOut && DomainOut))
	{
		return false;
	}
	TestTrue(TEXT("The pin has the variable's type"), UMapForgeEdGraphSchema::GetPinValueType(SizeOut->PinType) == FMapForgeValueType::FromVariable(*Graph->FindVariable(Promoted)));
	TestEqual(TEXT("A Name cannot set a size"), Schema->CanCreateConnection(LabelOut, ValuePin).Response, CONNECT_RESPONSE_DISALLOW);
	TestTrue(TEXT("The variable links to the setting"), Schema->TryCreateConnection(SizeOut, ValuePin));
	EdGraph->SyncToRuntime();
	TestEqual(TEXT("The link is in the graph"), Graph->Links.Num(), 1);

	// Rebuilding the mirror from the graph keeps the value pin and its link.
	EdGraph->RebuildFromRuntime();
	BoundsNode = EdGraph->FindNodeByGuid(Bounds->GetNodeGuid());
	ValuePin = BoundsNode->FindPin(SizeY.GetPinName(), EGPD_Input);
	TestTrue(TEXT("Still linked after a rebuild"), ValuePin && ValuePin->LinkedTo.Num() == 1 && !ValuePin->bOrphanedPin);
	TestFalse(TEXT("A rebuilt mirror writes back nothing"), EdGraph->SyncToRuntime());

	// Hiding the pin takes its link along.
	UE::MapForge::Editor::UnbindSetting(*Bounds, SizeY);
	TestEqual(TEXT("No link is left behind"), Graph->Links.Num(), 0);
	EdGraph->RebuildFromRuntime();
	TestNull(TEXT("The pin is gone"), EdGraph->FindNodeByGuid(Bounds->GetNodeGuid())->FindPin(SizeY.GetPinName(), EGPD_Input));
	return true;
}

#endif
