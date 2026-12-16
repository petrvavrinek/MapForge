#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Values.generated.h"

/**
 * Base of nodes that supply setting values through value pins: variables and math on them.
 * They are evaluated when the graph is compiled or given new variable values, never during generation, so they cannot read generated data.
 */
UCLASS(Abstract)
class MAPFORGE_API UMapForgeValueNode : public UMapForgeNode
{
	GENERATED_BODY()

public:
	static const FName ResultPinName;

	virtual FMapForgeValueType GetResultType() const { return EPropertyBagPropertyType::Double; }

	/** The result, for nodes that compute a number. Input returns the value linked to an input, or the property's own value if it is unlinked. */
	virtual double Evaluate(TFunctionRef<double(FName Property)> Input) const { return 0.0; }

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
	/** The inputs already are value pins. */
	virtual bool CanBindSetting(FName PropertyName) const override { return false; }

protected:
	/** Properties that are value inputs, in pin order. */
	virtual void GetInputProperties(TArray<FName>& OutProperties) const {}
};

/** The value of a graph variable. */
UCLASS(Hidden, meta = (DisplayName = "Get Variable", MapForgeCategory = "Values"))
class MAPFORGE_API UMapForgeNode_GetVariable : public UMapForgeValueNode
{
	GENERATED_BODY()

public:
	/** Id of the variable. */
	UPROPERTY()
	FGuid Variable;

	virtual FMapForgeValueType GetResultType() const override;
#if WITH_EDITOR
	virtual FText GetNodeDisplayName() const override;
	virtual FText GetNodeTooltip() const override;
#endif
};

UENUM()
enum class EMapForgeMathOperation : uint8
{
	Add,
	Subtract,
	Multiply,
	/** 0 when dividing by 0. */
	Divide,
	Min,
	Max
};

/** Combines two numbers. */
UCLASS(meta = (DisplayName = "Math", MapForgeCategory = "Values"))
class MAPFORGE_API UMapForgeNode_Math : public UMapForgeValueNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	EMapForgeMathOperation Operation = EMapForgeMathOperation::Multiply;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double A = 1.0;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double B = 1.0;

	virtual double Evaluate(TFunctionRef<double(FName Property)> Input) const override;
#if WITH_EDITOR
	virtual FText GetNodeSubtitle() const override;
#endif

protected:
	virtual void GetInputProperties(TArray<FName>& OutProperties) const override;
};

/** Keeps a number between Min and Max. */
UCLASS(meta = (DisplayName = "Clamp", MapForgeCategory = "Values"))
class MAPFORGE_API UMapForgeNode_ClampValue : public UMapForgeValueNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double Value = 0.0;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double Min = 0.0;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double Max = 1.0;

	virtual double Evaluate(TFunctionRef<double(FName Property)> Input) const override;

protected:
	virtual void GetInputProperties(TArray<FName>& OutProperties) const override;
};

/** Maps a number from one range to another, e.g. an area level of 1-10 to 2-6 camps. */
UCLASS(meta = (DisplayName = "Map Range", MapForgeCategory = "Values"))
class MAPFORGE_API UMapForgeNode_MapRange : public UMapForgeValueNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double Value = 0.0;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double InMin = 0.0;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double InMax = 1.0;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double OutMin = 0.0;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double OutMax = 1.0;

	/** Values outside the input range give the nearest end of the output range. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	bool bClamp = true;

	virtual double Evaluate(TFunctionRef<double(FName Property)> Input) const override;

protected:
	virtual void GetInputProperties(TArray<FName>& OutProperties) const override;
};

UENUM()
enum class EMapForgeCompareOperation : uint8
{
	Less UMETA(DisplayName = "A < B"),
	LessOrEqual UMETA(DisplayName = "A <= B"),
	Equal UMETA(DisplayName = "A = B"),
	NotEqual UMETA(DisplayName = "A != B"),
	GreaterOrEqual UMETA(DisplayName = "A >= B"),
	Greater UMETA(DisplayName = "A > B")
};

/** Compares two numbers. The result is a Bool. */
UCLASS(meta = (DisplayName = "Compare", MapForgeCategory = "Values"))
class MAPFORGE_API UMapForgeNode_Compare : public UMapForgeValueNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	EMapForgeCompareOperation Operation = EMapForgeCompareOperation::GreaterOrEqual;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double A = 0.0;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double B = 0.0;

	virtual FMapForgeValueType GetResultType() const override { return EPropertyBagPropertyType::Bool; }
	virtual double Evaluate(TFunctionRef<double(FName Property)> Input) const override;
#if WITH_EDITOR
	virtual FText GetNodeSubtitle() const override;
#endif

protected:
	virtual void GetInputProperties(TArray<FName>& OutProperties) const override;
};

/** One of two numbers, chosen by a condition. */
UCLASS(meta = (DisplayName = "Select", MapForgeCategory = "Values"))
class MAPFORGE_API UMapForgeNode_Select : public UMapForgeValueNode
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	bool bCondition = false;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double IfTrue = 1.0;

	UPROPERTY(EditAnywhere, Category = "MapForge|Value")
	double IfFalse = 0.0;

	virtual double Evaluate(TFunctionRef<double(FName Property)> Input) const override;

protected:
	virtual void GetInputProperties(TArray<FName>& OutProperties) const override;
};
