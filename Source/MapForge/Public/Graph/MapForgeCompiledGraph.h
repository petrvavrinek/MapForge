#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeDiagnostics.h"
#include "Graph/MapForgeNode.h"
#include "UObject/StrongObjectPtr.h"

class UMapForgeGraph;
struct FMapForgeCompiledGraph;

struct FMapForgeCompiledInput
{
	FName Name;
	EMapForgeDataType Type = EMapForgeDataType::None;
	bool bOptional = false;
	bool bMulti = false;
	/** Slots of the linked outputs, in link order. */
	TArray<int32> Slots;
};

struct FMapForgeCompiledOutput
{
	FName Name;
	EMapForgeDataType Type = EMapForgeDataType::None;
	int32 Slot = INDEX_NONE;
};

struct FMapForgeCompiledNode
{
	/** Private snapshot of the authored node, so editing the asset never races a running generation. */
	TStrongObjectPtr<UMapForgeNode> Node;
	/** Seeds the node's random stream and element ids. Inside a subgraph: combined with the Subgraph node's GUID. */
	FGuid Guid;
	FString Title;
	TArray<FMapForgeCompiledInput> Inputs;
	TArray<FMapForgeCompiledOutput> Outputs;
	/** Compiled indices of nodes this one reads from (sorted, unique). */
	TArray<int32> Upstream;
	/** Bound node property -> index into the graph parameters. */
	TArray<TPair<FName, int32>> Bindings;
	/** Subgraph nodes: the referenced graph, compiled in subgraph mode. */
	TSharedPtr<const FMapForgeCompiledGraph> Subgraph;
	/** Subgraph Input nodes are not executed: the Subgraph node fills their output slot. */
	bool bIsSubgraphInput = false;
	/** What UMapForgeNode::SnapshotReferencedAssets reported about referenced assets (part of the graph version). */
	FString AssetVersion;
};

/** One pin of a subgraph's interface (a Subgraph Input or Subgraph Output node). */
struct FMapForgeCompiledInterfacePin
{
	FName Name;
	EMapForgeDataType Type = EMapForgeDataType::None;
	bool bOptional = false;
	/** Input: the Subgraph Input node's output slot. Output: the slot linked into the Subgraph Output node. INDEX_NONE if pruned. */
	int32 Slot = INDEX_NONE;
};

/** Flat, topologically sorted task list produced by FMapForgeCompiler. Immutable and shareable across threads. */
struct MAPFORGE_API FMapForgeCompiledGraph
{
	FString GraphName;
	/** Content hash of nodes, settings, links and parameters. */
	uint64 GraphVersion = 0;
	TArray<FMapForgeCompiledNode> Nodes;
	int32 NumSlots = 0;
	/** Compiled index of the Layout Output node and the slot of its Layout pin. */
	int32 OutputNodeIndex = INDEX_NONE;
	int32 OutputSlot = INDEX_NONE;
	/** Exposed parameters with their defaults. */
	TArray<FMapForgeParameter> Parameters;

	/** Compiled in subgraph mode: no Layout Output; data enters and leaves through the interface pins. */
	bool bIsSubgraph = false;
	/** In the order of the Subgraph Input / Output nodes in the graph asset. */
	TArray<FMapForgeCompiledInterfacePin> SubgraphInputs;
	TArray<FMapForgeCompiledInterfacePin> SubgraphOutputs;

	int32 FindParameter(FName Name) const;

	/** Defaults with overrides applied in order (later wins). Unknown names produce warnings. */
	TArray<double> ResolveParameters(TConstArrayView<FMapForgeParameter> Overrides, TArray<FMapForgeDiagnostic>& OutDiagnostics) const;
};

struct FMapForgeCompileOptions
{
	/** Combined into every node GUID (inner nodes of a Subgraph node use the Subgraph node's GUID), so two uses of one subgraph get different random streams and element ids. */
	FGuid GuidSalt;
	/** Graphs being compiled further up (subgraph recursion guard). */
	TArray<const UMapForgeGraph*> CallStack;
};

/**
 * Validates pin types, links and parameter bindings, detects cycles, and sorts topologically.
 * Graphs with Subgraph Output nodes compile in subgraph mode.
 * Game thread only (snapshots the node objects).
 */
class MAPFORGE_API FMapForgeCompiler
{
public:
	/** Returns null if any error was reported. Messages name the offending node. */
	static TSharedPtr<const FMapForgeCompiledGraph> Compile(const UMapForgeGraph& Graph, TArray<FMapForgeDiagnostic>& OutDiagnostics);
	static TSharedPtr<const FMapForgeCompiledGraph> Compile(const UMapForgeGraph& Graph, TArray<FMapForgeDiagnostic>& OutDiagnostics, const FMapForgeCompileOptions& Options);

	/** Deep subgraph nesting is refused beyond this depth. */
	static constexpr int32 MaxSubgraphDepth = 8;
};

namespace UE::MapForge
{
	/** Stable (platform- and engine-independent) combination of two GUIDs. Returns B if A is invalid. */
	MAPFORGE_API FGuid CombineGuids(const FGuid& A, const FGuid& B);
}
