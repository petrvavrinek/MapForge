---
title: Custom nodes
sidebar_position: 1
---

# Custom nodes

A graph node is a C++ class derived from `UMapForgeNode`. It declares typed pins and implements `Execute`. Node classes appear in the graph editor's palette automatically.

## Rules

`Execute` runs on **worker threads**:

- Do not create UObjects, touch the world, or read or write global state.
- Take **all randomness** from `Ctx.GetRandom()`. It is seeded from the seed, the node's GUID and the attempt number.
- Input data is immutable. Build new data and publish it with `Ctx.SetOutput`.
- Every declared output must be set when you return `Success`.
- Sort your output, and give elements stable ids with `Ctx.MakeId(Index)`.
- Check `Ctx.IsCancelled()` in long loops.

Return values:

| Result    | Meaning                                                           |
| --------- | ----------------------------------------------------------------- |
| `Success` | Outputs are set.                                                  |
| `Fail`    | A validation failure: the whole graph reruns with `Attempt + 1`.  |
| `Error`   | Bad input or misconfiguration: generation stops without retrying. |

## Example: keep the N highest points

```cpp
// MyHighPointsNode.h
#pragma once

#include "Graph/MapForgeNode.h"
#include "MyHighPointsNode.generated.h"

/** Keeps the Count points with the highest terrain, e.g. to place lookout towers. */
UCLASS(meta = (DisplayName = "Highest Points", MapForgeCategory = "Domain & Sampling"))
class UMyHighPointsNode : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** How many points to keep. */
	UPROPERTY(EditAnywhere, Category = "Settings", meta = (ClampMin = "1"))
	int32 Count = 3;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override
	{
		Pins.AddInput(TEXT("Points"), EMapForgeDataType::Points);
		Pins.AddInput(TEXT("HeightField"), EMapForgeDataType::HeightField);
		Pins.AddOutput(TEXT("Points"), EMapForgeDataType::Points);
	}

	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
```

```cpp
// MyHighPointsNode.cpp
#include "MyHighPointsNode.h"

#include "Graph/MapForgeNodeContext.h"

EMapForgeNodeResult UMyHighPointsNode::Execute(FMapForgeNodeContext& Ctx) const
{
	const TSharedPtr<const FMapForgePointsData> In = Ctx.GetInput<FMapForgePointsData>(TEXT("Points"));
	const TSharedPtr<const FMapForgeHeightFieldData> Height = Ctx.GetInput<FMapForgeHeightFieldData>(TEXT("HeightField"));
	if (!In || !Height)
	{
		Ctx.Error(TEXT("Points and HeightField are required."));
		return EMapForgeNodeResult::Error;
	}

	// If Count is bound to a graph variable, it already holds the variable's value.
	const int32 Keep = FMath::Max(1, Count);

	TArray<FMapForgePoint> Points = In->Points;
	Points.StableSort([&](const FMapForgePoint& A, const FMapForgePoint& B)
	{
		return Height->HeightField.SampleHeight(A.Position) > Height->HeightField.SampleHeight(B.Position);
	});
	Points.SetNum(FMath::Min(Keep, Points.Num()));

	if (Points.Num() < Keep)
	{
		Ctx.Warning(FString::Printf(TEXT("Only %d points available."), Points.Num()));
	}

	TSharedRef<FMapForgePointsData> Out = MakeShared<FMapForgePointsData>();
	Out->Points = MoveTemp(Points);
	Ctx.SetOutput(TEXT("Points"), Out);
	return EMapForgeNodeResult::Success;
}
```

## Node context

| Function                                          | Use                                                                    |
| ------------------------------------------------- | ---------------------------------------------------------------------- |
| `GetInput<T>(Pin)`                                | First data linked to an input, or null if unconnected                  |
| `GetInputs<T>(Pin)`                               | All data linked to a multi-link input, in link order                   |
| `SetOutput(Pin, Data)`                            | Publishes immutable data on an output                                  |
| `GetRandom()`                                     | The node's random stream, the only source of randomness                |
| `MakeId(Index, Salt)`                             | Stable element id for the Index-th element of the node's sorted output |
| `GetSeed()`, `GetAttempt()`                       | The run's seed and attempt                                             |
| `Info`, `Warning`, `Error`                        | Diagnostics shown on the node and in Compiler Results                  |
| `AddDebugShape`                                   | Shapes drawn when the node is selected in the editor                   |
| `IsCancelled()`                                   | True when the run was cancelled                                        |

## Settings and variables

Every `EditAnywhere` property of a supported type can be bound to a [graph variable](../graph/variables-and-subgraphs.md) without extra code. Bound values are written to a private copy of the node before `Execute` runs, so read the properties directly.

- Override `CanBindSetting(PropertyName)` and return false for settings that must stay fixed, for example ones that change the node's pins.
- For settings in an array of structs, give the struct a hidden `UPROPERTY() FGuid ElementId;`. Its fields can then be bound, and the binding stays with the entry when the array is reordered.

## Pins

`AddInput(Name, Type, bOptional, bMulti)` and `AddOutput(Name, Type)`. Optional inputs may stay unconnected; multi inputs accept several links, delivered in a fixed order. Types are listed in [The layout](../concepts/layout.md#pin-data-types).

## Editor metadata

From the `UCLASS` meta and the class comment:

| Meta               | Effect                                                     |
| ------------------ | ---------------------------------------------------------- |
| `DisplayName`      | Node title and palette entry                               |
| `MapForgeCategory` | Palette category                                           |
| `MapForgeColor`    | Optional title colour, for example `"(R=0.2,G=0.4,B=0.8)"` |
| Class comment      | Tooltip                                                    |

Override `GetNodeDisplayName`, `GetNodeSubtitle`, `GetNodeTooltip` or `GetNodeColor` for anything dynamic. Validation nodes override `IsValidationNode()`. Nodes that place portals override `GetPortalSlots()` so the world editor knows their slots.
