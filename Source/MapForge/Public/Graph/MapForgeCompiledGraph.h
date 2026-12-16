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

/** Where a bound setting or a value input gets its value: a variable, or the result of a value node. */
struct FMapForgeCompiledValueSource
{
	FGuid Variable;
	/** Index into FMapForgeCompiledGraph::ValueNodes, or INDEX_NONE for a variable. */
	int32 ValueNode = INDEX_NONE;
};

struct FMapForgeCompiledBinding
{
	FMapForgeSettingPath Setting;
	FMapForgeCompiledValueSource Source;
};

/** A math node on variable values. Evaluated whenever variable values are applied, never during generation. */
struct FMapForgeCompiledValueNode
{
	TStrongObjectPtr<UMapForgeNode> Node;
	/** Linked inputs. The others use the node's own property. */
	TArray<FMapForgeCompiledBinding> Inputs;
};

struct FMapForgeCompiledNode
{
	/**
	 * Private snapshot of the authored node with the bound values written to its settings, so editing the asset never races a running generation.
	 * Immutable: graphs compiled for other variable values share it as long as its values are the same.
	 */
	TStrongObjectPtr<UMapForgeNode> Node;
	/** Seeds the node's random stream and element ids. Inside a subgraph: combined with the Subgraph node's GUID. */
	FGuid Guid;
	FString Title;
	TArray<FMapForgeCompiledInput> Inputs;
	TArray<FMapForgeCompiledOutput> Outputs;
	/** Compiled indices of nodes this one reads from (sorted, unique). */
	TArray<int32> Upstream;
	/** Settings that depend on variables. */
	TArray<FMapForgeCompiledBinding> Bindings;
	/** Subgraph nodes: the referenced graph, compiled in subgraph mode. */
	TSharedPtr<const FMapForgeCompiledGraph> Subgraph;
	/** Subgraph Input nodes are not executed: the Subgraph node fills their output slot. */
	bool bIsSubgraphInput = false;
	/** Hash of the node's class, identity, setting values and links, and of what SnapshotReferencedAssets reported about referenced assets. */
	uint64 ContentHash = 0;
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
	/** Content hash of nodes, links and the setting values they run with. Renaming or regrouping variables does not change it. */
	uint64 GraphVersion = 0;
	TArray<FMapForgeCompiledNode> Nodes;
	int32 NumSlots = 0;
	/** Compiled index of the Layout Output node and the slot of its Layout pin. */
	int32 OutputNodeIndex = INDEX_NONE;
	int32 OutputSlot = INDEX_NONE;

	/** The graph's variables with their defaults, and those that cannot be overridden. */
	FInstancedPropertyBag Variables;
	TSet<FGuid> PrivateVariables;
	/** Assets the defaults refer to. */
	TArray<TStrongObjectPtr<UObject>> VariableReferences;
	/** In evaluation order. */
	TArray<FMapForgeCompiledValueNode> ValueNodes;

	/** Compiled in subgraph mode: no Layout Output; data enters and leaves through the interface pins. */
	bool bIsSubgraph = false;
	/** In the order of the Subgraph Input / Output nodes in the graph asset. */
	TArray<FMapForgeCompiledInterfacePin> SubgraphInputs;
	TArray<FMapForgeCompiledInterfacePin> SubgraphOutputs;
};

struct FMapForgeCompileOptions
{
	/** Combined into every node GUID (inner nodes of a Subgraph node use the Subgraph node's GUID), so two uses of one subgraph get different random streams and element ids. */
	FGuid GuidSalt;
	/** Graphs being compiled further up (subgraph recursion guard). */
	TArray<const UMapForgeGraph*> CallStack;
};

/**
 * Validates pin types, links and variable bindings, detects cycles, and sorts topologically.
 * Graphs with Subgraph Output nodes compile in subgraph mode.
 * Game thread only (snapshots the node objects).
 */
class MAPFORGE_API FMapForgeCompiler
{
public:
	/** Returns null if any error was reported. Messages name the offending node. */
	static TSharedPtr<const FMapForgeCompiledGraph> Compile(const UMapForgeGraph& Graph, TArray<FMapForgeDiagnostic>& OutDiagnostics);
	static TSharedPtr<const FMapForgeCompiledGraph> Compile(const UMapForgeGraph& Graph, TArray<FMapForgeDiagnostic>& OutDiagnostics, const FMapForgeCompileOptions& Options);

	/**
	 * The graph with other variable values: defaults with Overrides on top.
	 * Much cheaper than compiling: only nodes whose values change are copied, everything else is shared with Compiled.
	 * Overrides of unknown or private variables are ignored with a warning.
	 * Game thread only.
	 * Returns null if a referenced asset the new values select cannot be used.
	 */
	static TSharedPtr<const FMapForgeCompiledGraph> ApplyOverrides(const TSharedRef<const FMapForgeCompiledGraph>& Compiled, const FMapForgeVariableOverrides& Overrides,
		TArray<FMapForgeDiagnostic>& OutDiagnostics);

	/** Deep subgraph nesting is refused beyond this depth. */
	static constexpr int32 MaxSubgraphDepth = 8;
};

namespace UE::MapForge
{
	/** Stable (platform- and engine-independent) combination of two GUIDs. Returns B if A is invalid. */
	MAPFORGE_API FGuid CombineGuids(const FGuid& A, const FGuid& B);
}
