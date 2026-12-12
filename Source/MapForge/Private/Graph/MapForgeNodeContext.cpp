#include "Graph/MapForgeNodeContext.h"

FMapForgeNodeContext::FMapForgeNodeContext(
	const FMapForgeCompiledGraph& InGraph,
	int32 InNodeIndex,
	TArray<TSharedPtr<const FMapForgePinData>>& InSlots,
	TConstArrayView<double> InParameters,
	int32 InSeed,
	int32 InAttempt,
	const std::atomic<bool>* InCancelFlag)
	: Graph(InGraph)
	, NodeData(InGraph.Nodes[InNodeIndex])
	, Slots(InSlots)
	, Parameters(InParameters)
	, Random(UE::MapForge::MakeNodeSeed(InSeed, InGraph.Nodes[InNodeIndex].Guid, InAttempt))
	, Seed(InSeed)
	, Attempt(InAttempt)
	, CancelFlag(InCancelFlag)
{
}

double FMapForgeNodeContext::GetParameter(FName ParameterName, double Default) const
{
	const int32 Index = Graph.FindParameter(ParameterName);
	return Index != INDEX_NONE ? Parameters[Index] : Default;
}

bool FMapForgeNodeContext::TryGetParameter(FName ParameterName, double& OutValue) const
{
	const int32 Index = Graph.FindParameter(ParameterName);
	if (Index == INDEX_NONE)
	{
		return false;
	}
	OutValue = Parameters[Index];
	return true;
}

TSharedPtr<const FMapForgePinData> FMapForgeNodeContext::GetInputData(FName PinName) const
{
	const FMapForgeCompiledInput* Input = NodeData.Inputs.FindByPredicate([PinName](const FMapForgeCompiledInput& In) { return In.Name == PinName; });
	if (!Input)
	{
		const_cast<FMapForgeNodeContext*>(this)->Error(FString::Printf(TEXT("Node reads undeclared input pin '%s'."), *PinName.ToString()));
		return nullptr;
	}
	return Input->Slots.IsEmpty() ? nullptr : Slots[Input->Slots[0]];
}

void FMapForgeNodeContext::SetOutputData(FName PinName, TSharedPtr<const FMapForgePinData> Data)
{
	if (!Data.IsValid())
	{
		Error(FString::Printf(TEXT("Node wrote no data to output pin '%s'."), *PinName.ToString()));
		return;
	}
	const EMapForgeDataType Type = Data->GetType();
	SetOutputRaw(PinName, Type, MoveTemp(Data));
}

void FMapForgeNodeContext::AddDebugShape(FMapForgeDebugShape&& Shape)
{
	Shape.SourceNode = NodeData.Guid;
	DebugShapes.Add(MoveTemp(Shape));
}

const FMapForgeCompiledInput* FMapForgeNodeContext::FindInput(FName PinName, EMapForgeDataType ExpectedType) const
{
	const FMapForgeCompiledInput* Input = NodeData.Inputs.FindByPredicate([PinName](const FMapForgeCompiledInput& In) { return In.Name == PinName; });
	if (!Input)
	{
		const_cast<FMapForgeNodeContext*>(this)->Error(FString::Printf(TEXT("Node reads undeclared input pin '%s'."), *PinName.ToString()));
		return nullptr;
	}
	if (Input->Type != ExpectedType)
	{
		const_cast<FMapForgeNodeContext*>(this)->Error(FString::Printf(TEXT("Input pin '%s' is %s but was read as %s."),
			*PinName.ToString(), *UE::MapForge::DataTypeToString(Input->Type), *UE::MapForge::DataTypeToString(ExpectedType)));
		return nullptr;
	}
	return Input;
}

void FMapForgeNodeContext::SetOutputRaw(FName PinName, EMapForgeDataType Type, TSharedPtr<const FMapForgePinData> Data)
{
	const FMapForgeCompiledOutput* Output = NodeData.Outputs.FindByPredicate([PinName](const FMapForgeCompiledOutput& Out) { return Out.Name == PinName; });
	if (!Output)
	{
		Error(FString::Printf(TEXT("Node writes undeclared output pin '%s'."), *PinName.ToString()));
		return;
	}
	if (Output->Type != Type)
	{
		Error(FString::Printf(TEXT("Output pin '%s' is %s but was written as %s."),
			*PinName.ToString(), *UE::MapForge::DataTypeToString(Output->Type), *UE::MapForge::DataTypeToString(Type)));
		return;
	}
	Slots[Output->Slot] = MoveTemp(Data);
}

void FMapForgeNodeContext::AddDiagnostic(EMapForgeSeverity Severity, const FString& Message)
{
	FMapForgeDiagnostic& D = Diagnostics.AddDefaulted_GetRef();
	D.Severity = Severity;
	D.Message = Message;
	D.NodeGuid = NodeData.Guid;
	D.NodeTitle = NodeData.Title;
	D.Attempt = Attempt;
}
