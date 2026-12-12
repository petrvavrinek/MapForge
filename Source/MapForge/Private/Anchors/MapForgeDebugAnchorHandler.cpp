#include "Anchors/MapForgeDebugAnchorHandler.h"

#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "MapForgeSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "Realization/MapForgeInstance.h"
#include "UObject/ConstructorHelpers.h"

AMapForgeDebugMarker::AMapForgeDebugMarker()
{
	bReplicates = true;
	SetReplicatingMovement(false);
	PrimaryActorTick.bCanEverTick = false;
	SetCanBeDamaged(false);

	Trigger = CreateDefaultSubobject<USphereComponent>(TEXT("Trigger"));
	Trigger->InitSphereRadius(180.f);
	Trigger->SetCollisionProfileName(TEXT("OverlapAllDynamic"));
	Trigger->SetGenerateOverlapEvents(true);
	Trigger->SetCanEverAffectNavigation(false);
	RootComponent = Trigger;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cone(TEXT("/Engine/BasicShapes/Cone.Cone"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ShapeMaterial(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	Mesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
	Mesh->SetupAttachment(RootComponent);
	Mesh->SetStaticMesh(Cone.Object);
	Mesh->SetMaterial(0, ShapeMaterial.Object);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCanEverAffectNavigation(false);
	Mesh->SetRelativeLocation(FVector(0.0, 0.0, 60.0));
	Mesh->SetRelativeScale3D(FVector(0.6, 0.6, 1.2));

	Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Label"));
	Label->SetupAttachment(RootComponent);
	Label->SetRelativeLocation(FVector(0.0, 0.0, 220.0));
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetWorldSize(40.f);
	Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AMapForgeDebugMarker::InitMarker(FName InWorldNode, const FMapAnchor& Anchor, bool bInVisited, FName InFlagOnVisit)
{
	WorldNode = InWorldNode;
	AnchorId = Anchor.Id;
	FlagOnVisit = InFlagOnVisit;
	bVisited = bInVisited;
	FString Tag = Anchor.Tag.ToString();
	Tag.RemoveFromStart(TEXT("MapForge.Anchor."));
	LabelText = FString::Printf(TEXT("%s\n%s"), *Tag, *Anchor.Id.ToString().Right(6));
	Trigger->OnComponentBeginOverlap.AddUniqueDynamic(this, &AMapForgeDebugMarker::OnOverlap);
	UpdateVisuals();
}

void AMapForgeDebugMarker::Visit()
{
	if (!HasAuthority() || bVisited)
	{
		return;
	}
	bVisited = true;
	UpdateVisuals();
	UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	if (Subsystem && !WorldNode.IsNone())
	{
		FMapForgeDebugMarkerState State;
		State.bVisited = true;
		Subsystem->SetElementState(WorldNode, AnchorId, FInstancedStruct::Make(State));
		if (!FlagOnVisit.IsNone())
		{
			Subsystem->SetFlag(WorldNode, FlagOnVisit);
		}
	}
}

void AMapForgeDebugMarker::OnOverlap(UPrimitiveComponent*, AActor* OtherActor, UPrimitiveComponent*, int32, bool, const FHitResult&)
{
	const APawn* Pawn = Cast<APawn>(OtherActor);
	if (Pawn && Pawn->IsPlayerControlled())
	{
		Visit();
	}
}

void AMapForgeDebugMarker::OnRep_Visited()
{
	UpdateVisuals();
}

void AMapForgeDebugMarker::UpdateVisuals()
{
	if (!Material)
	{
		Material = Mesh->CreateAndSetMaterialInstanceDynamic(0);
	}
	if (Material)
	{
		Material->SetVectorParameterValue(TEXT("Color"), bVisited ? FLinearColor(0.1f, 0.9f, 0.1f) : FLinearColor(1.f, 0.8f, 0.f));
	}
	Label->SetText(FText::FromString(LabelText + (bVisited ? TEXT("\nvisited") : TEXT(""))));
	Label->SetTextRenderColor(bVisited ? FColor::Green : FColor::Yellow);
}

void AMapForgeDebugMarker::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AMapForgeDebugMarker, bVisited);
	DOREPLIFETIME(AMapForgeDebugMarker, LabelText);
}

void UMapForgeDebugAnchorHandler::SpawnForAnchor_Implementation(const FMapForgeAnchorContext& Context, TArray<AActor*>& OutSpawned)
{
	UWorld* World = Context.Instance ? Context.Instance->GetWorld() : nullptr;
	if (!World)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	Params.Owner = Context.Instance;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AMapForgeDebugMarker* Marker = World->SpawnActor<AMapForgeDebugMarker>(AMapForgeDebugMarker::StaticClass(), Context.WorldTransform, Params);
	if (!Marker)
	{
		return;
	}
	const FMapForgeDebugMarkerState* State = Context.State.GetPtr<FMapForgeDebugMarkerState>();
	Marker->InitMarker(Context.WorldNode, Context.Anchor, State && State->bVisited, FlagOnVisit);
	OutSpawned.Add(Marker);
}

void UMapForgeDebugAnchorHandler::TeardownForAnchor_Implementation(const FMapForgeAnchorContext& Context, const TArray<AActor*>& Spawned)
{
	// Nothing beyond the default: the realizer destroys the markers.
}
