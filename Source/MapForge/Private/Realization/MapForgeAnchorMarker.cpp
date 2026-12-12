#include "Realization/MapForgeAnchorMarker.h"

UMapForgeAnchorMarker::UMapForgeAnchorMarker()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetCanEverAffectNavigation(false);
#if WITH_EDITORONLY_DATA
	// Editor sprite, so designers can see and pick the marker in the prefab.
	bVisualizeComponent = true;
#endif
}

AMapForgeAnchorMarkerActor::AMapForgeAnchorMarkerActor()
{
	PrimaryActorTick.bCanEverTick = false;
	Marker = CreateDefaultSubobject<UMapForgeAnchorMarker>(TEXT("Marker"));
	RootComponent = Marker;
}
