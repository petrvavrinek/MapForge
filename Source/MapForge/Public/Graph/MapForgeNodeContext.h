#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeDataTypes.h"
#include "Graph/MapForgeDiagnostics.h"
#include "Math/RandomStream.h"

#include <atomic>
#include <type_traits>

/**
 * Everything a node may use during Execute: typed inputs/outputs, its random stream, the cancellation flag and a diagnostics sink.
 * Settings are read straight from the node's properties: values bound to graph variables were written to them when the graph was compiled.
 */
class MAPFORGE_API FMapForgeNodeContext
{
public:
	FMapForgeNodeContext(
		const FMapForgeCompiledGraph& InGraph,
		int32 InNodeIndex,
		TArray<TSharedPtr<const FMapForgePinData>>& InSlots,
		int32 InSeed,
		int32 InAttempt,
		const std::atomic<bool>* InCancelFlag);

	/** First (or only) data linked to an input pin, or null if unconnected. */
	template <typename T>
	TSharedPtr<const T> GetInput(FName PinName) const
	{
		const FMapForgeCompiledInput* Input = FindInput(PinName, T::StaticType);
		if (!Input || Input->Slots.IsEmpty())
		{
			return nullptr;
		}
		return StaticCastSharedPtr<const T>(Slots[Input->Slots[0]]);
	}

	/** All data linked to a (multi) input pin, in link order. */
	template <typename T>
	TArray<TSharedRef<const T>> GetInputs(FName PinName) const
	{
		TArray<TSharedRef<const T>> Out;
		if (const FMapForgeCompiledInput* Input = FindInput(PinName, T::StaticType))
		{
			for (const int32 Slot : Input->Slots)
			{
				if (Slots[Slot].IsValid())
				{
					Out.Add(StaticCastSharedRef<const T>(Slots[Slot].ToSharedRef()));
				}
			}
		}
		return Out;
	}

	/** Publishes immutable data on an output pin. Every declared output must be set on Success. */
	template <typename T>
	void SetOutput(FName PinName, TSharedRef<T> Data)
	{
		using FData = std::remove_const_t<T>;
		const TSharedRef<const FData> ConstData = Data;
		SetOutputRaw(PinName, FData::StaticType, TSharedPtr<const FMapForgePinData>(ConstData));
	}

	/** Untyped access for pass-through nodes (Reroute, Subgraph): first data linked to an input pin, or null. */
	TSharedPtr<const FMapForgePinData> GetInputData(FName PinName) const;

	/** Untyped output for pass-through nodes. The data's type must match the pin. Null data is an error. */
	void SetOutputData(FName PinName, TSharedPtr<const FMapForgePinData> Data);

	/** Subgraph nodes: the referenced graph, compiled. Null for other nodes. */
	const FMapForgeCompiledGraph* GetSubgraph() const { return NodeData.Subgraph.Get(); }

	const std::atomic<bool>* GetCancelFlag() const { return CancelFlag; }

	/** Seeded with Hash(Seed, NodeGuid, Attempt). The only source of randomness a node may use. */
	FRandomStream& GetRandom() { return Random; }

	int32 GetSeed() const { return Seed; }
	int32 GetAttempt() const { return Attempt; }
	const FGuid& GetNodeGuid() const { return NodeData.Guid; }
	const FString& GetNodeTitle() const { return NodeData.Title; }

	/** Stable element id for the Index-th element of this node's sorted output. */
	FMapForgeId MakeId(int32 Index, uint32 Salt = 0) const { return FMapForgeId::Make(NodeData.Guid, Index, Salt); }

	bool IsCancelled() const { return CancelFlag && CancelFlag->load(std::memory_order_relaxed); }

	void Info(const FString& Message) { AddDiagnostic(EMapForgeSeverity::Info, Message); }
	void Warning(const FString& Message) { AddDiagnostic(EMapForgeSeverity::Warning, Message); }
	void Error(const FString& Message) { AddDiagnostic(EMapForgeSeverity::Error, Message); }

	void AddDebugShape(FMapForgeDebugShape&& Shape);

	/** Executor use: moves out what the node reported. */
	TArray<FMapForgeDiagnostic> TakeDiagnostics() { return MoveTemp(Diagnostics); }
	TArray<FMapForgeDebugShape> TakeDebugShapes() { return MoveTemp(DebugShapes); }
	bool HasReportedErrors() const { return UE::MapForge::HasErrors(Diagnostics); }

private:
	const FMapForgeCompiledInput* FindInput(FName PinName, EMapForgeDataType ExpectedType) const;
	void SetOutputRaw(FName PinName, EMapForgeDataType Type, TSharedPtr<const FMapForgePinData> Data);
	void AddDiagnostic(EMapForgeSeverity Severity, const FString& Message);

	const FMapForgeCompiledNode& NodeData;
	TArray<TSharedPtr<const FMapForgePinData>>& Slots;
	FRandomStream Random;
	int32 Seed = 0;
	int32 Attempt = 0;
	const std::atomic<bool>* CancelFlag = nullptr;

	TArray<FMapForgeDiagnostic> Diagnostics;
	TArray<FMapForgeDebugShape> DebugShapes;
};
