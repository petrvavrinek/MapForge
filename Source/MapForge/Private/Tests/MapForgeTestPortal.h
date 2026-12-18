#pragma once

#include "CoreMinimal.h"
#include "World/MapForgePortal.h"

#include "MapForgeTestPortal.generated.h"

/** A portal class of its own, for the tests of the Portals realizer's class settings. */
UCLASS(NotBlueprintable, NotPlaceable, HideDropdown)
class AMapForgeTestPortal : public AMapForgePortal
{
	GENERATED_BODY()
};
