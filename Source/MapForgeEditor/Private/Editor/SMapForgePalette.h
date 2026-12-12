#pragma once

#include "CoreMinimal.h"
#include "SGraphPalette.h"

/** Searchable node palette, grouped by node category. Drag an entry into the graph to add the node. */
class SMapForgePalette : public SGraphPalette
{
public:
	SLATE_BEGIN_ARGS(SMapForgePalette) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

protected:
	virtual void CollectAllActions(FGraphActionListBuilderBase& OutAllActions) override;
};
