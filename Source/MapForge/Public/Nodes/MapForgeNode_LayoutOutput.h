#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNode_LayoutOutput.generated.h"

/**
 * The graph's single output: collects everything into FMapLayout, sorted by element id.
 * A Domain with cave walls adds its WallSDF mask unless a mask of that name is connected.
 * An optional RoomGraph (Place Room Modules) becomes FMapLayout::Rooms for the Room Kit realizer.
 */
UCLASS(meta = (DisplayName = "Layout Output", MapForgeCategory = "Output"))
class MAPFORGE_API UMapForgeNode_LayoutOutput : public UMapForgeNode
{
	GENERATED_BODY()

public:
	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
