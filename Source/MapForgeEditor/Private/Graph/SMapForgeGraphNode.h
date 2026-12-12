#pragma once

#include "CoreMinimal.h"
#include "SGraphNode.h"

class UMapForgeEdGraphNode;

/** Default node look plus a line with the last execution time and result size. */
class SMapForgeGraphNode : public SGraphNode
{
public:
	SLATE_BEGIN_ARGS(SMapForgeGraphNode) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMapForgeEdGraphNode* InNode);

protected:
	virtual void CreateBelowPinControls(TSharedPtr<SVerticalBox> MainBox) override;

private:
	FText GetStatsText() const;
	EVisibility GetStatsVisibility() const;
};
