#include "World/MapForgePortal.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "MapForgeSettings.h"
#include "MapForgeSubsystem.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

#define LOCTEXT_NAMESPACE "MapForgePortal"

namespace UE::MapForge::PortalPrivate
{
	/** Height difference still counted as "at the portal", cm. */
	constexpr double UseHeightTolerance = 600.0;
}

AMapForgePortal::AMapForgePortal()
{
	bReplicates = true;
	SetReplicatingMovement(false);
	// Relevancy by distance like any other actor: never bAlwaysRelevant (instances in other slots must not replicate).
	bAlwaysRelevant = false;
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.1f;
	SetCanBeDamaged(false);

	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ShapeMaterial(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	Mesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Mesh"));
	Mesh->SetupAttachment(RootComponent);
	Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Mesh->SetCanEverAffectNavigation(false);
	Mesh->SetStaticMesh(Cylinder.Object);
	Mesh->SetMaterial(0, ShapeMaterial.Object);
	// Placeholder: a flat glowing pad, 2.5 m across.
	Mesh->SetRelativeScale3D(FVector(2.5, 2.5, 0.12));
	Mesh->SetRelativeLocation(FVector(0.0, 0.0, 6.0));

	Prompt = CreateDefaultSubobject<UTextRenderComponent>(TEXT("Prompt"));
	Prompt->SetupAttachment(RootComponent);
	Prompt->SetRelativeLocation(FVector(0.0, 0.0, 260.0));
	Prompt->SetHorizontalAlignment(EHTA_Center);
	Prompt->SetVerticalAlignment(EVRTA_TextCenter);
	Prompt->SetWorldSize(36.f);
	Prompt->SetHiddenInGame(true);
	Prompt->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

void AMapForgePortal::InitPortal(FName InWorldNode, FName InPortalKey, const FMapForgeRolledLink* Link, UStaticMesh* InMesh)
{
	WorldNode = InWorldNode;
	PortalKey = InPortalKey;
	PortalMesh = InMesh;
	SetLink(Link);
}

void AMapForgePortal::RefreshLink()
{
	const UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	if (HasAuthority() && Subsystem)
	{
		SetLink(Subsystem->FindLink(WorldNode, PortalKey));
	}
}

void AMapForgePortal::SetLink(const FMapForgeRolledLink* Link)
{
	DestinationNode = Link ? Link->ToNode : NAME_None;
	const UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	const FMapForgeRolledNode* Destination = Subsystem && Link ? Subsystem->GetRolledWorld().FindNode(Link->ToNode) : nullptr;
	DestinationMapType = Destination ? Destination->MapType : nullptr;
	DestinationText = Destination && Subsystem->GetWorldAsset() ? Subsystem->GetWorldAsset()->DescribeNode(*Destination) : FText::GetEmpty();
	Policy = Link ? Link->Policy : EMapForgeTravelPolicy::Solo;
	RefreshState();
}

void AMapForgePortal::RefreshState()
{
	if (!HasAuthority())
	{
		return;
	}
	const UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(this);
	const FMapForgeRolledLink* Link = Subsystem ? Subsystem->FindLink(WorldNode, PortalKey) : nullptr;
	FString Reason;
	if (!Link)
	{
		State = EMapForgePortalState::Sealed;
	}
	else if (!Subsystem->AreLinkConditionsMet(*Link, nullptr, &Reason))
	{
		State = EMapForgePortalState::Locked;
	}
	else
	{
		State = EMapForgePortalState::Open;
	}
	LockedReason = State == EMapForgePortalState::Locked ? Reason : FString();
	UpdateVisuals();
}

bool AMapForgePortal::IsInUseRange(const APawn* Pawn) const
{
	if (!Pawn)
	{
		return false;
	}
	const FVector Delta = Pawn->GetActorLocation() - GetActorLocation();
	const double Radius = UMapForgeSettings::Get().PortalUseRadius;
	return Delta.SizeSquared2D() <= Radius * Radius && FMath::Abs(Delta.Z) <= UE::MapForge::PortalPrivate::UseHeightTolerance;
}

FText AMapForgePortal::GetPromptText() const
{
	switch (State)
	{
	case EMapForgePortalState::Open:
	{
		FText Text = FText::Format(LOCTEXT("Open", "Travel to {0}"), DestinationText);
		if (Policy == EMapForgeTravelPolicy::ReadyCheck)
		{
			Text = FText::Format(LOCTEXT("OpenReady", "{0}\n(whole party, ready check)"), Text);
		}
		else if (Policy == EMapForgeTravelPolicy::PullParty)
		{
			Text = FText::Format(LOCTEXT("OpenPull", "{0}\n(whole party)"), Text);
		}
		return Text;
	}
	case EMapForgePortalState::Locked:
		return LockedReason.IsEmpty() ? LOCTEXT("Locked", "Locked") : FText::Format(LOCTEXT("LockedReason", "Locked: {0}"), FText::FromString(LockedReason));
	case EMapForgePortalState::Sealed:
	default:
		return LOCTEXT("Sealed", "Sealed");
	}
}

void AMapForgePortal::BeginPlay()
{
	Super::BeginPlay();
	UpdateVisuals();
	NotifiedState = State;
	OnPortalStateChanged(State);
	// The tick only shows the prompt: off on a dedicated server (no one to show it to) and when the game shows its own.
	SetActorTickEnabled(GetNetMode() != NM_DedicatedServer && UMapForgeSettings::Get().bShowPortalPrompts);
}

void AMapForgePortal::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	bool bShow = false;
	FVector CameraLocation = FVector::ZeroVector;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (PC && PC->IsLocalController() && IsInUseRange(PC->GetPawn()))
		{
			bShow = true;
			CameraLocation = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraLocation() : PC->GetPawn()->GetActorLocation();
			break;
		}
	}
	if (bShow)
	{
		Prompt->SetText(GetPromptText());
		const FVector ToCamera = CameraLocation - Prompt->GetComponentLocation();
		Prompt->SetWorldRotation(FRotator(0.0, ToCamera.Rotation().Yaw, 0.0));
	}
	// Hidden-in-game, not visibility: the instance's SetContentHidden owns visibility.
	Prompt->SetHiddenInGame(!bShow);
}

void AMapForgePortal::OnRep_State()
{
	UpdateVisuals();
}

void AMapForgePortal::NotifyStateChanged()
{
	// BeginPlay reports the first state.
	if (NotifiedState.IsSet() && NotifiedState.GetValue() != State)
	{
		NotifiedState = State;
		OnPortalStateChanged(State);
	}
}

void AMapForgePortal::MulticastPortalUsed_Implementation()
{
	OnPortalUsed();
}

void AMapForgePortal::UpdateVisuals()
{
	NotifyStateChanged();
	if (PortalMesh && Mesh->GetStaticMesh() != PortalMesh)
	{
		Mesh->SetStaticMesh(PortalMesh);
		Mesh->SetRelativeScale3D(FVector::OneVector);
		Mesh->SetRelativeLocation(FVector::ZeroVector);
		Mesh->SetHiddenInGame(false);
		MeshMaterial = nullptr;
		return; // Theme meshes keep their own materials.
	}
	if (PortalMesh)
	{
		return;
	}
	if (GetClass() != StaticClass())
	{
		// A child class brings its own look: no placeholder pad.
		Mesh->SetHiddenInGame(true);
		return;
	}
	if (!MeshMaterial)
	{
		MeshMaterial = Mesh->CreateAndSetMaterialInstanceDynamic(0);
	}
	if (MeshMaterial)
	{
		const FLinearColor Color = State == EMapForgePortalState::Open ? FLinearColor(0.1f, 0.6f, 1.f)
			: State == EMapForgePortalState::Locked ? FLinearColor(0.8f, 0.15f, 0.1f) : FLinearColor(0.15f, 0.15f, 0.15f);
		MeshMaterial->SetVectorParameterValue(TEXT("Color"), Color);
	}
}

void AMapForgePortal::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AMapForgePortal, WorldNode);
	DOREPLIFETIME(AMapForgePortal, PortalKey);
	DOREPLIFETIME(AMapForgePortal, DestinationNode);
	DOREPLIFETIME(AMapForgePortal, DestinationText);
	DOREPLIFETIME(AMapForgePortal, DestinationMapType);
	DOREPLIFETIME(AMapForgePortal, Policy);
	DOREPLIFETIME(AMapForgePortal, State);
	DOREPLIFETIME(AMapForgePortal, LockedReason);
	DOREPLIFETIME(AMapForgePortal, PortalMesh);
}

#undef LOCTEXT_NAMESPACE
