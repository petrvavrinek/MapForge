#include "Examples/MapForgeExamplePlayerController.h"

#include "Components/InputComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/DefaultPawn.h"
#include "InputCoreTypes.h"
#include "World/MapForgeTravelComponent.h"

#define LOCTEXT_NAMESPACE "MapForgeExample"

AMapForgeExamplePlayerController::AMapForgeExamplePlayerController()
{
	PrimaryActorTick.bCanEverTick = true;
}

void AMapForgeExamplePlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();
	InputComponent->BindKey(EKeys::E, IE_Pressed, this, &AMapForgeExamplePlayerController::Interact);
}

void AMapForgeExamplePlayerController::Interact()
{
	UMapForgeTravelComponent* Travel = FindComponentByClass<UMapForgeTravelComponent>();
	if (!Travel)
	{
		return;
	}
	if (Travel->IsReadyCheckPending())
	{
		Travel->AnswerReadyCheck(true);
		return;
	}
	Travel->UseNearestPortal();
}

void AMapForgeExamplePlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	if (!BoundTravel.IsValid())
	{
		BindTravelComponent();
	}
}

void AMapForgeExamplePlayerController::BindTravelComponent()
{
	UMapForgeTravelComponent* Travel = FindComponentByClass<UMapForgeTravelComponent>();
	if (!Travel || !IsLocalController())
	{
		return;
	}
	BoundTravel = Travel;
	Travel->OnTravelMessage.AddUObject(this, &AMapForgeExamplePlayerController::ShowMessage);
	Travel->OnReadyCheckPrompt.AddWeakLambda(this, [this](const FText& Prompt, float TimeoutSeconds)
	{
		ShowMessage(FText::Format(LOCTEXT("ReadyCheck", "Ready check: {0} Press E to accept (console: MapForge.Ready 0 declines)."), Prompt));
	});
}

void AMapForgeExamplePlayerController::ShowMessage(const FText& Message) const
{
	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(INDEX_NONE, 4.f, FColor::Orange, Message.ToString());
	}
}

AMapForgeExampleGameMode::AMapForgeExampleGameMode()
{
	PlayerControllerClass = AMapForgeExamplePlayerController::StaticClass();
	DefaultPawnClass = ADefaultPawn::StaticClass();
}

#undef LOCTEXT_NAMESPACE
