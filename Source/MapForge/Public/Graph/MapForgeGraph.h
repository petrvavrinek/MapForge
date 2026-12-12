#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeDiagnostics.h"
#include "UObject/Object.h"

#include "MapForgeGraph.generated.h"

class UMapForgeNode;
struct FMapForgePortalSlotInfo;
struct FMapForgeCompiledGraph;

/** (FromNode, FromPin) -> (ToNode, ToPin). Nodes are referenced by GUID. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeGraphLink
{
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	/** Editing aid: type a node name here; the GUID below is resolved from it when the graph is edited. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Link")
	FName FromNodeName;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Link")
	FName FromPin;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category = "MapForge|Link")
	FName ToNodeName;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Link")
	FName ToPin;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Link", AdvancedDisplay)
	FGuid FromNode;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Link", AdvancedDisplay)
	FGuid ToNode;
};

/** A comment box of the graph editor. Editor-only data: it never affects generation. */
USTRUCT()
struct MAPFORGE_API FMapForgeGraphComment
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid Id;

	UPROPERTY()
	FString Text;

	UPROPERTY()
	FIntPoint Position = FIntPoint::ZeroValue;

	UPROPERTY()
	FIntPoint Size = FIntPoint(400, 100);

	UPROPERTY()
	FLinearColor Color = FLinearColor::White;

	UPROPERTY()
	int32 FontSize = 18;

	bool operator==(const FMapForgeGraphComment& Other) const = default;
};

/**
 * Generation graph asset (runtime representation): instanced nodes, links and exposed parameters.
 * Edited in the MapForge graph editor (a UEdGraph mirror that writes back here) or in the details panel.
 */
UCLASS(BlueprintType)
class MAPFORGE_API UMapForgeGraph : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Instanced, Category = "MapForge|Graph")
	TArray<TObjectPtr<UMapForgeNode>> Nodes;

	UPROPERTY(EditAnywhere, Category = "MapForge|Graph")
	TArray<FMapForgeGraphLink> Links;

	/** Exposed parameters with defaults. Map Types and the preview override them by name. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Graph")
	TArray<FMapForgeParameter> Parameters;

#if WITH_EDITORONLY_DATA
	/** Comment boxes of the graph editor. */
	UPROPERTY()
	TArray<FMapForgeGraphComment> Comments;
#endif

	/** True if the graph has Subgraph Output nodes: it runs inside Subgraph nodes, not on its own. */
	bool IsSubgraph() const;

	/** Creates a node of the given class inside this graph. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph")
	UMapForgeNode* AddNode(TSubclassOf<UMapForgeNode> NodeClass, FName NodeName);

	/** Links two pins by node name. Returns false if either node is not found. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph")
	bool AddLink(FName FromNodeName, FName FromPin, FName ToNodeName, FName ToPin);

	/** Binds a numeric node property to a graph parameter (adding/updating the parameter default). */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph")
	bool BindParameter(FName NodeName, FName PropertyName, FName ParameterName, double DefaultValue);

	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph")
	UMapForgeNode* FindNodeByName(FName NodeName) const;

	UMapForgeNode* FindNodeByGuid(const FGuid& Guid) const;

	/** Portal slots the graph's nodes declare (UMapForgeNode::GetPortalSlots), subgraphs included, sorted by key. */
	void GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots) const;

	/** Compiles and logs the result. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "MapForge|Graph")
	bool Validate();

	/** Game thread. Returns null on errors; see OutDiagnostics. */
	TSharedPtr<const FMapForgeCompiledGraph> Compile(TArray<FMapForgeDiagnostic>& OutDiagnostics) const;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	/**
	 * Removes links whose node GUID names a node that is not in the graph (left by a deleted node).
	 * Links without a GUID yet (being typed in the details panel) stay.
	 * Calls Modify only if something is removed; returns the count.
	 */
	int32 RemoveDanglingLinks();

	/** Gives duplicated nodes fresh GUIDs and syncs link node names <-> GUIDs. */
	void FixupAfterEdit();
#endif
};
