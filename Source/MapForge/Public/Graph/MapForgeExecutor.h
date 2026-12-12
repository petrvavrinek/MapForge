#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeDiagnostics.h"
#include "Graph/MapForgeNode.h"
#include "Layout/MapForgeLayout.h"

#include <atomic>

struct FMapForgeCompiledGraph;
struct FMapForgePinData;

enum class EMapForgeGenerateStatus : uint8
{
	Success,
	/** Every attempt returned Fail. */
	Failed,
	/** A node returned Error, or the graph/request is invalid. */
	Error,
	Cancelled
};

struct FMapForgeGenerateRequest
{
	TSharedPtr<const FMapForgeCompiledGraph> Graph;
	int32 Seed = 0;
	FName MapTypeId;
	/** Applied over the graph defaults in order (later wins): Map Type overrides, then preview/world overrides. */
	TArray<FMapForgeParameter> ParameterOverrides;
	int32 MaxAttempts = 8;
	/** Run independent branches as UE::Tasks. Off = run nodes one by one in topological order. */
	bool bParallel = true;
	/** Optional. Set to true from any thread to stop at the next node boundary. */
	TSharedPtr<std::atomic<bool>> CancelFlag;
	/**
	 * Editor inspection: every node's outputs are also converted to debug shapes of category "Inspect" (points, polygons, splines, rasters as coloured points).
	 * Does not change the layout.
	 */
	bool bCaptureInspectShapes = false;
	/** Editor: fill FMapForgeGenerateResult::ElementProducers. Does not change the layout. */
	bool bRecordProducers = false;
};

struct FMapForgeGenerateResult
{
	EMapForgeGenerateStatus Status = EMapForgeGenerateStatus::Error;
	FMapLayout Layout;
	/** Attempts made (1 = first try succeeded). */
	int32 Attempts = 0;
	/** Compile/parameter messages, then node messages of every attempt in topological order. */
	TArray<FMapForgeDiagnostic> Diagnostics;
	/** Debug shapes of the final attempt, in topological order. */
	TArray<FMapForgeDebugShape> DebugShapes;
	/** Per-node timings of the final attempt, in topological order. */
	TArray<FMapForgeNodeTiming> NodeTimings;
	double TotalMilliseconds = 0.0;
	/**
	 * With bRecordProducers: the node that first output each layout element of the final attempt (the one that made it;
	 * later nodes only pass it on), as a node title.
	 * A Subgraph node stands for the nodes inside it.
	 */
	TMap<FMapForgeId, FString> ElementProducers;

	bool IsSuccess() const { return Status == EMapForgeGenerateStatus::Success; }
};

namespace UE::MapForge
{
	MAPFORGE_API const TCHAR* GenerateStatusToString(EMapForgeGenerateStatus Status);
}

/** Result of running a compiled subgraph inline (see UMapForgeNode_Subgraph). */
struct FMapForgeSubgraphRun
{
	EMapForgeNodeResult Result = EMapForgeNodeResult::Error;
	/** Parallel to FMapForgeCompiledGraph::SubgraphOutputs. */
	TArray<TSharedPtr<const FMapForgePinData>> Outputs;
	/** In topological order. */
	TArray<FMapForgeDiagnostic> Diagnostics;
	TArray<FMapForgeDebugShape> DebugShapes;
};

/** Runs a compiled graph. Thread-safe and callable from any thread (including worker threads). */
class MAPFORGE_API FMapForgeExecutor
{
public:
	static FMapForgeGenerateResult Generate(const FMapForgeGenerateRequest& Request);

	/**
	 * Runs a graph compiled in subgraph mode on the calling thread, one node after another.
	 * Inputs are parallel to Graph.SubgraphInputs (null = unconnected optional input).
	 */
	static FMapForgeSubgraphRun RunSubgraph(const FMapForgeCompiledGraph& Graph, TConstArrayView<TSharedPtr<const FMapForgePinData>> Inputs,
		TConstArrayView<double> Parameters, int32 Seed, int32 Attempt, const std::atomic<bool>* CancelFlag);
};
