#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraphSchema.h"
#include "Graph/MapForgeDataTypes.h"
#include "Graph/MapForgeVariables.h"
#include "Templates/SubclassOf.h"

#include "MapForgeEdGraphSchema.generated.h"

class UMapForgeGraph;
class UMapForgeNode;

/** Palette / context menu entry: adds a node of one class. */
USTRUCT()
struct FMapForgeSchemaAction_NewNode : public FEdGraphSchemaAction
{
	GENERATED_BODY()

	static FName StaticGetTypeId() { static FName Type("FMapForgeSchemaAction_NewNode"); return Type; }
	virtual FName GetTypeId() const override { return StaticGetTypeId(); }

	UPROPERTY()
	TObjectPtr<UClass> NodeClass;

	/** Subgraph nodes created from a dropped asset. */
	UPROPERTY()
	TObjectPtr<UMapForgeGraph> SubgraphAsset;

	/** Use Cached nodes: the cache they read. */
	UPROPERTY()
	FName CacheName;

	/** Get Variable nodes: the variable they read. */
	UPROPERTY()
	FGuid Variable;

	FMapForgeSchemaAction_NewNode() = default;
	FMapForgeSchemaAction_NewNode(FText InCategory, FText InMenuDesc, FText InToolTip, int32 InGrouping)
		: FEdGraphSchemaAction(MoveTemp(InCategory), MoveTemp(InMenuDesc), MoveTemp(InToolTip), InGrouping)
	{
	}

	virtual UEdGraphNode* PerformAction(UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2f& Location, bool bSelectNewNode = true) override;
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
};

/** Adds a comment box (around the selection, if any). */
USTRUCT()
struct FMapForgeSchemaAction_NewComment : public FEdGraphSchemaAction
{
	GENERATED_BODY()

	static FName StaticGetTypeId() { static FName Type("FMapForgeSchemaAction_NewComment"); return Type; }
	virtual FName GetTypeId() const override { return StaticGetTypeId(); }

	FMapForgeSchemaAction_NewComment() = default;
	FMapForgeSchemaAction_NewComment(FText InCategory, FText InMenuDesc, FText InToolTip, int32 InGrouping)
		: FEdGraphSchemaAction(MoveTemp(InCategory), MoveTemp(InMenuDesc), MoveTemp(InToolTip), InGrouping)
	{
	}

	virtual UEdGraphNode* PerformAction(UEdGraph* ParentGraph, UEdGraphPin* FromPin, const FVector2f& Location, bool bSelectNewNode = true) override;
};

/**
 * Typed pins, connection rules, palette and context menus.
 * Data pins have one category and the data type as sub-category.
 * Value pins have another, and a property bag type as sub-category.
 */
UCLASS()
class UMapForgeEdGraphSchema : public UEdGraphSchema
{
	GENERATED_BODY()

public:
	static const FName PC_MapForgeData;
	static const FName PC_MapForgeValue;

	static FEdGraphPinType MakePinType(EMapForgeDataType Type, bool bMulti);
	static FEdGraphPinType MakeValuePinType(const FMapForgeValueType& Type);
	static EMapForgeDataType GetPinDataType(const UEdGraphPin& Pin);
	/** None for data pins. */
	static FMapForgeValueType GetPinValueType(const FEdGraphPinType& PinType);
	static bool IsValuePin(const UEdGraphPin& Pin) { return Pin.PinType.PinCategory == PC_MapForgeValue; }
	static bool IsMultiPin(const UEdGraphPin& Pin);
	static FLinearColor GetDataTypeColor(EMapForgeDataType Type);

	/** Adds a Get node of a variable. */
	static TSharedRef<FEdGraphSchemaAction> MakeGetVariableAction(const UMapForgeGraph& Graph, const FGuid& Variable);

	/** Every node action for the palette (no pin filter). */
	void GetPaletteActions(FGraphActionMenuBuilder& ActionMenuBuilder) const;

	//~ UEdGraphSchema
	virtual void GetGraphContextActions(FGraphContextMenuBuilder& ContextMenuBuilder) const override;
	virtual void GetContextMenuActions(UToolMenu* Menu, UGraphNodeContextMenuContext* Context) const override;
	virtual const FPinConnectionResponse CanCreateConnection(const UEdGraphPin* A, const UEdGraphPin* B) const override;
	virtual bool TryCreateConnection(UEdGraphPin* A, UEdGraphPin* B) const override;
	virtual void BreakNodeLinks(UEdGraphNode& TargetNode) const override;
	virtual void BreakPinLinks(UEdGraphPin& TargetPin, bool bSendsNodeNotifcation) const override;
	virtual void BreakSinglePinLink(UEdGraphPin* SourcePin, UEdGraphPin* TargetPin) const override;
	virtual FLinearColor GetPinTypeColor(const FEdGraphPinType& PinType) const override;
	virtual bool ShouldHidePinDefaultValue(UEdGraphPin* Pin) const override { return true; }
	virtual void OnPinConnectionDoubleCicked(UEdGraphPin* PinA, UEdGraphPin* PinB, const FVector2f& GraphPosition) const override;
	virtual TSharedPtr<FEdGraphSchemaAction> GetCreateCommentAction() const override;
	virtual int32 GetNodeSelectionCount(const UEdGraph* Graph) const override;
	virtual void DroppedAssetsOnGraph(const TArray<FAssetData>& Assets, const FVector2f& GraphPosition, UEdGraph* Graph) const override;
	virtual void GetAssetsGraphHoverMessage(const TArray<FAssetData>& Assets, const UEdGraph* HoverGraph, FString& OutTooltipText, bool& OutOkIcon) const override;

private:
	void AddNodeActions(FGraphActionListBuilderBase& Builder, const UEdGraphPin* FromPin) const;
	/** One "Use Cached 'Name'" entry per Save Cached node of the graph (matching FromPin's type, if any). */
	void AddUseCachedActions(FGraphContextMenuBuilder& Builder, const UEdGraphPin* FromPin) const;
	/** One Get entry per variable that can feed FromPin, or every variable without a pin. */
	void AddVariableActions(FGraphContextMenuBuilder& Builder, const UEdGraphPin* FromPin) const;
	/** True if a link Output -> Input would close a cycle. */
	static bool WouldCreateCycle(const UEdGraphPin* OutputPin, const UEdGraphPin* InputPin);
};
