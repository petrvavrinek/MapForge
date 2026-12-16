#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraph.h"
#include "Templates/SubclassOf.h"

#include "MapForgeEdGraph.generated.h"

class UMapForgeEdGraphNode;
class UMapForgeGraph;
class UMapForgeNode;
class UMapForgeNode_SaveCached;

/**
 * Editor-only mirror of a UMapForgeGraph (transient, never saved).
 *
 * The runtime graph is the source of truth.
 * RebuildFromRuntime recreates the mirror from it (on open and after undo/redo); SyncToRuntime writes the mirror's nodes, links, positions and comments back,
 * touching only what differs.
 * The graph editor calls SyncToRuntime at the end of every transaction that modified the mirror, so the runtime changes land in the same undo step.
 */
UCLASS()
class UMapForgeEdGraph : public UEdGraph
{
	GENERATED_BODY()

public:
	void Init(UMapForgeGraph* InRuntimeGraph);
	UMapForgeGraph* GetRuntimeGraph() const { return RuntimeGraph; }

	/** Recreates every node, pin, link and comment from the runtime graph. Never marks the runtime graph dirty. */
	void RebuildFromRuntime();

	/** Writes the mirror back to the runtime graph. Calls Modify only on what differs. Returns true if anything changed. */
	bool SyncToRuntime();

	/** True while RebuildFromRuntime runs (its own Modify calls are not user edits). */
	bool IsRebuilding() const { return bIsRebuilding; }

	/** Creates a mirror node with a new runtime node. The runtime node joins the runtime graph on the next SyncToRuntime. */
	UMapForgeEdGraphNode* CreateMapForgeNode(TSubclassOf<UMapForgeNode> NodeClass, const FVector2f& Location, bool bSelectNewNode);

	UMapForgeEdGraphNode* FindNodeByGuid(const FGuid& RuntimeGuid) const;
	TArray<UMapForgeEdGraphNode*> GetMapForgeNodes() const;

	/** A node name not used by any node in the mirror (Ignore excluded): Base, Base_1, Base_2... */
	FName MakeUniqueNodeName(const FString& Base, const UMapForgeNode* Ignore) const;

	/** Default node name for a class: its display name without spaces and punctuation. */
	static FString MakeBaseNodeName(const UMapForgeNode& Node);

	/** False for nodes identified by something else than a node name (reroutes, cached values, variables). */
	static bool UsesNodeName(const UMapForgeNode& Node);

	/** A cache name not used by any Save Cached node in the mirror (Ignore excluded). */
	FName MakeUniqueCacheName(const FString& Base, const UMapForgeNode* Ignore) const;

	/** The Save Cached node in the mirror with this cache name, or null. */
	const UMapForgeNode_SaveCached* FindSaveCached(FName CacheName) const;

private:
	UMapForgeEdGraphNode* CreateMirrorNode(UMapForgeNode* RuntimeNode, bool bSelectNewNode);
	/** Lays out graphs whose nodes have no editor positions yet (all at the origin), by link depth. */
	void AutoLayoutIfNeeded();

	UPROPERTY()
	TObjectPtr<UMapForgeGraph> RuntimeGraph;

	bool bIsRebuilding = false;
};
