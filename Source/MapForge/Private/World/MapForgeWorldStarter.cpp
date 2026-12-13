#include "World/MapForgeWorldStarter.h"

#include "Components/BillboardComponent.h"
#include "Kismet/GameplayStatics.h"
#include "MapForgeModule.h"
#include "MapForgeSubsystem.h"
#include "World/MapForgeWorldAsset.h"

AMapForgeWorldStarter::AMapForgeWorldStarter()
{
	PrimaryActorTick.bCanEverTick = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
#if WITH_EDITORONLY_DATA
	if (UBillboardComponent* Sprite = CreateEditorOnlyDefaultSubobject<UBillboardComponent>(TEXT("Sprite")))
	{
		Sprite->SetupAttachment(RootComponent);
	}
#endif
}

void AMapForgeWorldStarter::BeginPlay()
{
	Super::BeginPlay();
	if (bStartOnBeginPlay && HasAuthority())
	{
		StartWorld();
	}
}

bool AMapForgeWorldStarter::StartWorld()
{
	UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	if (!Subsystem || !WorldAsset)
	{
		UE_LOG(LogMapForge, Error, TEXT("%s: no World asset or no MapForge subsystem."), *GetActorNameOrLabel());
		return false;
	}
	if (!ResumeSlotName.IsEmpty() && UGameplayStatics::DoesSaveGameExist(ResumeSlotName, 0) && Subsystem->LoadSessionFromSlot(ResumeSlotName))
	{
		return true;
	}
	const int32 Seed = bRandomSeed ? int32(FPlatformTime::Cycles() & 0x7fffffff) : WorldSeed;
	if (!Subsystem->StartSession(WorldAsset, Seed))
	{
		return false;
	}
	Subsystem->SendAllPlayersToStart();
	return true;
}
