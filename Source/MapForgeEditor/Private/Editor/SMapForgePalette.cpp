#include "Editor/SMapForgePalette.h"

#include "Graph/MapForgeEdGraphSchema.h"

void SMapForgePalette::Construct(const FArguments& InArgs)
{
	SGraphPalette::Construct(SGraphPalette::FArguments().AutoExpandActionMenu(true));
}

void SMapForgePalette::CollectAllActions(FGraphActionListBuilderBase& OutAllActions)
{
	FGraphActionMenuBuilder Builder;
	GetDefault<UMapForgeEdGraphSchema>()->GetPaletteActions(Builder);
	OutAllActions.Append(Builder);
}
