#include "Minimap/MapForgeMinimapMarkerComponent.h"

#include "Engine/World.h"
#include "Minimap/MapForgeMinimapSubsystem.h"

void UMapForgeMinimapMarkerComponent::BeginPlay()
{
	Super::BeginPlay();
	if (UMapForgeMinimapSubsystem* Minimap = GetWorld()->GetSubsystem<UMapForgeMinimapSubsystem>())
	{
		Minimap->RegisterMarker(*this);
	}
}

void UMapForgeMinimapMarkerComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UMapForgeMinimapSubsystem* Minimap = GetWorld()->GetSubsystem<UMapForgeMinimapSubsystem>())
	{
		Minimap->UnregisterMarker(*this);
	}
	Super::EndPlay(EndPlayReason);
}
