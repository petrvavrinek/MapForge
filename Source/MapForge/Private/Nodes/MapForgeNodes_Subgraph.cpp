#include "Nodes/MapForgeNodes_Subgraph.h"

#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNodeContext.h"

#define LOCTEXT_NAMESPACE "MapForgeNodes_Subgraph"

const FName UMapForgeNode_SubgraphInput::OutputPinName = TEXT("Out");
const FName UMapForgeNode_SubgraphOutput::InputPinName = TEXT("In");
const FName UMapForgeNode_Reroute::InputPinName = TEXT("In");
const FName UMapForgeNode_Reroute::OutputPinName = TEXT("Out");

// Subgraph

void UMapForgeNode_Subgraph::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	if (!Graph)
	{
		return;
	}
	// Graph order, like the compiled interface (FMapForgeCompiledGraph::SubgraphInputs/Outputs).
	for (const UMapForgeNode* Node : Graph->Nodes)
	{
		if (const UMapForgeNode_SubgraphInput* In = Cast<UMapForgeNode_SubgraphInput>(Node))
		{
			Pins.AddInput(In->PinName, In->Type, In->bOptional);
		}
		else if (const UMapForgeNode_SubgraphOutput* Out = Cast<UMapForgeNode_SubgraphOutput>(Node))
		{
			Pins.AddOutput(Out->PinName, Out->Type);
		}
	}
}

const UMapForgeGraph* UMapForgeNode_Subgraph::GetSubgraph() const
{
	return Graph;
}

EMapForgeNodeResult UMapForgeNode_Subgraph::Execute(FMapForgeNodeContext& Ctx) const
{
	const FMapForgeCompiledGraph* Sub = Ctx.GetSubgraph();
	if (!Sub)
	{
		Ctx.Error(TEXT("Subgraph was not compiled (no graph set?)."));
		return EMapForgeNodeResult::Error;
	}

	TArray<TSharedPtr<const FMapForgePinData>> Inputs;
	for (const FMapForgeCompiledInterfacePin& Pin : Sub->SubgraphInputs)
	{
		Inputs.Add(Ctx.GetInputData(Pin.Name));
	}

	// Same-named outer parameter, else this node's override, else the inner default.
	TArray<double> Parameters;
	for (const FMapForgeParameter& Inner : Sub->Parameters)
	{
		double Value = Inner.Value;
		if (!Ctx.TryGetParameter(Inner.Name, Value))
		{
			for (const FMapForgeParameter& Override : ParameterOverrides)
			{
				if (Override.Name == Inner.Name)
				{
					Value = Override.Value;
				}
			}
		}
		Parameters.Add(Value);
	}

	FMapForgeSubgraphRun Run = FMapForgeExecutor::RunSubgraph(*Sub, Inputs, Parameters, Ctx.GetSeed(), Ctx.GetAttempt(), Ctx.GetCancelFlag());

	for (const FMapForgeDiagnostic& D : Run.Diagnostics)
	{
		const FString Message = FString::Printf(TEXT("[%s] %s"), *D.NodeTitle, *D.Message);
		switch (D.Severity)
		{
		case EMapForgeSeverity::Error: Ctx.Error(Message); break;
		case EMapForgeSeverity::Warning: Ctx.Warning(Message); break;
		default: Ctx.Info(Message); break;
		}
	}
	for (FMapForgeDebugShape& Shape : Run.DebugShapes)
	{
		Ctx.AddDebugShape(MoveTemp(Shape));
	}

	if (Run.Result != EMapForgeNodeResult::Success)
	{
		return Run.Result;
	}
	for (int32 Index = 0; Index < Sub->SubgraphOutputs.Num(); ++Index)
	{
		Ctx.SetOutputData(Sub->SubgraphOutputs[Index].Name, Run.Outputs[Index]);
	}
	return EMapForgeNodeResult::Success;
}

#if WITH_EDITOR
FText UMapForgeNode_Subgraph::GetNodeSubtitle() const
{
	return Graph ? FText::FromString(Graph->GetName()) : LOCTEXT("NoGraph", "No graph set");
}
#endif

// Subgraph Input

void UMapForgeNode_SubgraphInput::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddOutput(OutputPinName, Type);
}

EMapForgeNodeResult UMapForgeNode_SubgraphInput::Execute(FMapForgeNodeContext& Ctx) const
{
	// The executor fills this node's slot from the Subgraph node and never runs it.
	Ctx.Error(TEXT("Subgraph Input only runs inside a Subgraph node."));
	return EMapForgeNodeResult::Error;
}

#if WITH_EDITOR
FText UMapForgeNode_SubgraphInput::GetNodeSubtitle() const
{
	return FText::Format(LOCTEXT("InputSubtitle", "{0} : {1}{2}"), FText::FromName(PinName),
		FText::FromString(UE::MapForge::DataTypeToString(Type)), bOptional ? LOCTEXT("Optional", " (optional)") : FText::GetEmpty());
}
#endif

// Subgraph Output

void UMapForgeNode_SubgraphOutput::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(InputPinName, Type);
}

EMapForgeNodeResult UMapForgeNode_SubgraphOutput::Execute(FMapForgeNodeContext& Ctx) const
{
	// The Subgraph node reads the slot linked into this node.
	return EMapForgeNodeResult::Success;
}

#if WITH_EDITOR
FText UMapForgeNode_SubgraphOutput::GetNodeSubtitle() const
{
	return FText::Format(LOCTEXT("OutputSubtitle", "{0} : {1}"), FText::FromName(PinName), FText::FromString(UE::MapForge::DataTypeToString(Type)));
}
#endif

// Reroute

void UMapForgeNode_Reroute::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(InputPinName, Type);
	Pins.AddOutput(OutputPinName, Type);
}

EMapForgeNodeResult UMapForgeNode_Reroute::Execute(FMapForgeNodeContext& Ctx) const
{
	// Pin data is immutable, so passing the shared pointer on is free.
	Ctx.SetOutputData(OutputPinName, Ctx.GetInputData(InputPinName));
	return EMapForgeNodeResult::Success;
}

#undef LOCTEXT_NAMESPACE
