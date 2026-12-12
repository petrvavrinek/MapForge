#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeTestNodes.generated.h"

/** Test-only: passes Points through and returns Fail until the given attempt. Hidden from pickers. */
UCLASS(Hidden, HideDropdown, NotBlueprintable)
class UMapForgeTestNode_PointsPassThrough : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Attempts 0 .. FailUntilAttempt-1 fail. */
	UPROPERTY()
	int32 FailUntilAttempt = 0;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
};
