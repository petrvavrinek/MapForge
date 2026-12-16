#pragma once

#include "CoreMinimal.h"
#include "EdGraph/EdGraphNode.h"

#include "MapForgeEdGraphNode.generated.h"

class UMapForgeEdGraph;
class UMapForgeNode;
struct FMapForgePinDesc;
struct FMapForgeSettingPath;

/** Mirror of one UMapForgeNode. Pins come from the runtime node's GetAllPins. */
UCLASS()
class UMapForgeEdGraphNode : public UEdGraphNode
{
	GENERATED_BODY()

public:
	UMapForgeEdGraphNode();

	/** The runtime node (owned by the runtime graph). Instanced so copy/paste carries it along. */
	UPROPERTY(Instanced)
	TObjectPtr<UMapForgeNode> RuntimeNode;

	/** Results of the last generation (graph editor run or preview actor). Shown in the node body. */
	bool bHasRunStats = false;
	double LastMilliseconds = 0.0;
	FString LastResultSummary;

	UMapForgeEdGraph* GetMapForgeGraph() const;

	/** Creates an orphaned pin (a link in the runtime graph to a pin the node no longer declares). */
	UEdGraphPin* CreateOrphanPin(EEdGraphPinDirection Direction, FName PinName, const FEdGraphPinType& Type);

	/** Before ExportNodesToText: moves the runtime node under this node so it is exported with it. */
	void PrepareForCopying() override;
	/** After ExportNodesToText: gives the runtime node back to the runtime graph. */
	void PostCopyNode();

	//~ UEdGraphNode
	virtual void AllocateDefaultPins() override;
	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FLinearColor GetNodeTitleColor() const override;
	virtual FText GetTooltipText() const override;
	virtual void OnRenameNode(const FString& NewName) override;
	virtual void AutowireNewNode(UEdGraphPin* FromPin) override;
	virtual void GetPinHoverText(const UEdGraphPin& Pin, FString& HoverTextOut) const override;
	virtual TSharedPtr<SGraphNode> CreateVisualWidget() override;
	virtual bool GetCanRenameNode() const override;
	virtual bool CanDuplicateNode() const override { return true; }
	virtual bool CanUserDeleteNode() const override { return true; }
	virtual bool IncludeParentNodeContextMenu() const override { return true; }

protected:
	/** The value a setting has while its pin is not linked. */
	FString DescribeOwnValue(const FMapForgeSettingPath& Setting) const;
	UEdGraphPin* CreateMapForgePin(EEdGraphPinDirection Direction, const FMapForgePinDesc& Desc);
};

/** Reroute: drawn as a knot on the link. */
UCLASS()
class UMapForgeEdGraphNode_Reroute : public UMapForgeEdGraphNode
{
	GENERATED_BODY()

public:
	UMapForgeEdGraphNode_Reroute();

	virtual FText GetNodeTitle(ENodeTitleType::Type TitleType) const override;
	virtual FText GetTooltipText() const override;
	virtual bool ShouldOverridePinNames() const override { return true; }
	virtual FText GetPinNameOverride(const UEdGraphPin& Pin) const override { return FText::GetEmpty(); }
	virtual bool ShouldDrawNodeAsControlPointOnly(int32& OutInputPinIndex, int32& OutOutputPinIndex) const override;
	virtual UEdGraphPin* GetPassThroughPin(const UEdGraphPin* FromPin) const override;
	virtual TSharedPtr<SGraphNode> CreateVisualWidget() override;
};
