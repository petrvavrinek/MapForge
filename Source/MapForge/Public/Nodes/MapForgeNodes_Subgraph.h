#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeDiagnostics.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Subgraph.generated.h"

class UMapForgeGraph;

/**
 * Runs another graph inline.
 * Its pins mirror the Subgraph Input / Subgraph Output nodes of that graph.
 * The exposed variables of that graph are settings of this node: override their defaults here, or bind them to variables of this graph.
 * Inner random streams and element ids combine this node's GUID with the inner node GUIDs, so two uses of one subgraph differ.
 */
UCLASS(meta = (DisplayName = "Subgraph", MapForgeCategory = "Subgraph"))
class MAPFORGE_API UMapForgeNode_Subgraph : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** A graph with Subgraph Output nodes. Recursion (a graph that ends up running itself) is a compile error. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Subgraph")
	TObjectPtr<UMapForgeGraph> Graph;

	/** Values for the graph's exposed variables. Variables without one use their default. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Subgraph")
	FMapForgeVariableOverrides VariableOverrides;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
	virtual const UMapForgeGraph* GetSubgraph() const override;
	virtual const FMapForgeVariableOverrides* GetSubgraphOverrides() const override { return &VariableOverrides; }
	/** The variables are bound one by one, never the graph or the whole list. */
	virtual bool CanBindSetting(FName PropertyName) const override { return PropertyName == SubgraphOverridesName; }
#if WITH_EDITOR
	virtual FText GetNodeSubtitle() const override;
#endif
};

/** Data entering a subgraph: becomes an input pin of the Subgraph nodes that run this graph. */
UCLASS(meta = (DisplayName = "Subgraph Input", MapForgeCategory = "Subgraph"))
class MAPFORGE_API UMapForgeNode_SubgraphInput : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Name of the pin on the Subgraph node. Unique among the graph's Subgraph Inputs. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Subgraph")
	FName PinName = TEXT("In");

	UPROPERTY(EditAnywhere, Category = "MapForge|Subgraph")
	EMapForgeDataType Type = EMapForgeDataType::Points;

	/** The Subgraph node pin may stay unconnected. Every pin this node feeds must then be optional too. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Subgraph")
	bool bOptional = false;

	static const FName OutputPinName;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
	virtual bool CanBindSetting(FName PropertyName) const override { return false; }
#if WITH_EDITOR
	virtual FText GetNodeSubtitle() const override;
#endif
};

/** Data leaving a subgraph: becomes an output pin of the Subgraph nodes that run this graph. */
UCLASS(meta = (DisplayName = "Subgraph Output", MapForgeCategory = "Subgraph"))
class MAPFORGE_API UMapForgeNode_SubgraphOutput : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Name of the pin on the Subgraph node. Unique among the graph's Subgraph Outputs. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Subgraph")
	FName PinName = TEXT("Out");

	UPROPERTY(EditAnywhere, Category = "MapForge|Subgraph")
	EMapForgeDataType Type = EMapForgeDataType::Points;

	static const FName InputPinName;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
	virtual bool CanBindSetting(FName PropertyName) const override { return false; }
#if WITH_EDITOR
	virtual FText GetNodeSubtitle() const override;
#endif
};

/** Passes its input through unchanged. Created by the graph editor to route links (double-click a link). */
UCLASS(Hidden, meta = (DisplayName = "Reroute", MapForgeCategory = "Utility"))
class MAPFORGE_API UMapForgeNode_Reroute : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Set by the editor from the link the reroute was placed on. */
	UPROPERTY()
	EMapForgeDataType Type = EMapForgeDataType::None;

	static const FName InputPinName;
	static const FName OutputPinName;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
	virtual bool CanBindSetting(FName PropertyName) const override { return false; }
};
