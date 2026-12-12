#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"

#include "MapForgeLoadingScreen.generated.h"

/**
 * Default travel loading screen: black with "Loading...".
 * Replace it with any UMG widget class in Project Settings > MapForge > Loading Screen Widget.
 */
UCLASS()
class MAPFORGE_API UMapForgeLoadingScreen : public UUserWidget
{
	GENERATED_BODY()

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
};
