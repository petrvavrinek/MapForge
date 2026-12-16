#include "Nodes/MapForgeNodes_Values.h"

#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNodeContext.h"

#define LOCTEXT_NAMESPACE "MapForgeNodes_Values"

const FName UMapForgeValueNode::ResultPinName(TEXT("Result"));

void UMapForgeValueNode::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	TArray<FName> Inputs;
	GetInputProperties(Inputs);
	for (const FName Property : Inputs)
	{
		Pins.AddValueInput(FMapForgeSettingPath(Property), FMapForgeValueType::FromProperty(GetClass()->FindPropertyByName(Property)));
	}
	Pins.AddValueOutput(ResultPinName, GetResultType());
}

EMapForgeNodeResult UMapForgeValueNode::Execute(FMapForgeNodeContext& Ctx) const
{
	Ctx.Error(TEXT("Value nodes are evaluated by the compiler and never run."));
	return EMapForgeNodeResult::Error;
}

// Get Variable

FMapForgeValueType UMapForgeNode_GetVariable::GetResultType() const
{
	const UMapForgeGraph* Graph = GetTypedOuter<UMapForgeGraph>();
	const FPropertyBagPropertyDesc* Desc = Graph ? Graph->FindVariable(Variable) : nullptr;
	return Desc ? FMapForgeValueType::FromVariable(*Desc) : FMapForgeValueType();
}

#if WITH_EDITOR
FText UMapForgeNode_GetVariable::GetNodeDisplayName() const
{
	const UMapForgeGraph* Graph = GetTypedOuter<UMapForgeGraph>();
	if (!Graph)
	{
		return Super::GetNodeDisplayName();
	}
	const FPropertyBagPropertyDesc* Desc = Graph->FindVariable(Variable);
	return Desc ? FText::FromName(Desc->Name) : LOCTEXT("RemovedVariable", "(removed variable)");
}

FText UMapForgeNode_GetVariable::GetNodeTooltip() const
{
	const UMapForgeGraph* Graph = GetTypedOuter<UMapForgeGraph>();
	const FString Tooltip = Graph ? Graph->GetVariableMetaData(Variable, TEXT("ToolTip")) : FString();
	return Tooltip.IsEmpty() ? Super::GetNodeTooltip() : FText::FromString(Tooltip);
}
#endif

// Math

void UMapForgeNode_Math::GetInputProperties(TArray<FName>& OutProperties) const
{
	OutProperties = { GET_MEMBER_NAME_CHECKED(ThisClass, A), GET_MEMBER_NAME_CHECKED(ThisClass, B) };
}

double UMapForgeNode_Math::Evaluate(TFunctionRef<double(FName Property)> Input) const
{
	const double X = Input(GET_MEMBER_NAME_CHECKED(ThisClass, A));
	const double Y = Input(GET_MEMBER_NAME_CHECKED(ThisClass, B));
	switch (Operation)
	{
	case EMapForgeMathOperation::Add: return X + Y;
	case EMapForgeMathOperation::Subtract: return X - Y;
	case EMapForgeMathOperation::Multiply: return X * Y;
	case EMapForgeMathOperation::Divide: return Y != 0.0 ? X / Y : 0.0;
	case EMapForgeMathOperation::Min: return FMath::Min(X, Y);
	default: return FMath::Max(X, Y);
	}
}

#if WITH_EDITOR
FText UMapForgeNode_Math::GetNodeSubtitle() const
{
	return StaticEnum<EMapForgeMathOperation>()->GetDisplayNameTextByValue(int64(Operation));
}
#endif

// Clamp

void UMapForgeNode_ClampValue::GetInputProperties(TArray<FName>& OutProperties) const
{
	OutProperties = { GET_MEMBER_NAME_CHECKED(ThisClass, Value), GET_MEMBER_NAME_CHECKED(ThisClass, Min), GET_MEMBER_NAME_CHECKED(ThisClass, Max) };
}

double UMapForgeNode_ClampValue::Evaluate(TFunctionRef<double(FName Property)> Input) const
{
	const double Low = Input(GET_MEMBER_NAME_CHECKED(ThisClass, Min));
	return FMath::Max(FMath::Min(Input(GET_MEMBER_NAME_CHECKED(ThisClass, Value)), Input(GET_MEMBER_NAME_CHECKED(ThisClass, Max))), Low);
}

// Map Range

void UMapForgeNode_MapRange::GetInputProperties(TArray<FName>& OutProperties) const
{
	OutProperties = { GET_MEMBER_NAME_CHECKED(ThisClass, Value), GET_MEMBER_NAME_CHECKED(ThisClass, InMin), GET_MEMBER_NAME_CHECKED(ThisClass, InMax),
		GET_MEMBER_NAME_CHECKED(ThisClass, OutMin), GET_MEMBER_NAME_CHECKED(ThisClass, OutMax) };
}

double UMapForgeNode_MapRange::Evaluate(TFunctionRef<double(FName Property)> Input) const
{
	const double Start = Input(GET_MEMBER_NAME_CHECKED(ThisClass, InMin));
	const double Range = Input(GET_MEMBER_NAME_CHECKED(ThisClass, InMax)) - Start;
	double Alpha = Range != 0.0 ? (Input(GET_MEMBER_NAME_CHECKED(ThisClass, Value)) - Start) / Range : 0.0;
	Alpha = bClamp ? FMath::Clamp(Alpha, 0.0, 1.0) : Alpha;
	return FMath::Lerp(Input(GET_MEMBER_NAME_CHECKED(ThisClass, OutMin)), Input(GET_MEMBER_NAME_CHECKED(ThisClass, OutMax)), Alpha);
}

// Compare

void UMapForgeNode_Compare::GetInputProperties(TArray<FName>& OutProperties) const
{
	OutProperties = { GET_MEMBER_NAME_CHECKED(ThisClass, A), GET_MEMBER_NAME_CHECKED(ThisClass, B) };
}

double UMapForgeNode_Compare::Evaluate(TFunctionRef<double(FName Property)> Input) const
{
	const double X = Input(GET_MEMBER_NAME_CHECKED(ThisClass, A));
	const double Y = Input(GET_MEMBER_NAME_CHECKED(ThisClass, B));
	bool bResult = false;
	switch (Operation)
	{
	case EMapForgeCompareOperation::Less: bResult = X < Y; break;
	case EMapForgeCompareOperation::LessOrEqual: bResult = X <= Y; break;
	case EMapForgeCompareOperation::Equal: bResult = X == Y; break;
	case EMapForgeCompareOperation::NotEqual: bResult = X != Y; break;
	case EMapForgeCompareOperation::GreaterOrEqual: bResult = X >= Y; break;
	case EMapForgeCompareOperation::Greater: bResult = X > Y; break;
	}
	return bResult ? 1.0 : 0.0;
}

#if WITH_EDITOR
FText UMapForgeNode_Compare::GetNodeSubtitle() const
{
	return StaticEnum<EMapForgeCompareOperation>()->GetDisplayNameTextByValue(int64(Operation));
}
#endif

// Select

void UMapForgeNode_Select::GetInputProperties(TArray<FName>& OutProperties) const
{
	OutProperties = { GET_MEMBER_NAME_CHECKED(ThisClass, bCondition), GET_MEMBER_NAME_CHECKED(ThisClass, IfTrue), GET_MEMBER_NAME_CHECKED(ThisClass, IfFalse) };
}

double UMapForgeNode_Select::Evaluate(TFunctionRef<double(FName Property)> Input) const
{
	return Input(GET_MEMBER_NAME_CHECKED(ThisClass, bCondition)) != 0.0 ? Input(GET_MEMBER_NAME_CHECKED(ThisClass, IfTrue)) : Input(GET_MEMBER_NAME_CHECKED(ThisClass, IfFalse));
}

#undef LOCTEXT_NAMESPACE
