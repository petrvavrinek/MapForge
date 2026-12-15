#include "Realization/MapForgeCutawayComponent.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

const FName UMapForgeCutawayComponent::CenterParameter(TEXT("CutawayCenter"));
const FName UMapForgeCutawayComponent::RadiusParameter(TEXT("CutawayRadius"));
const FName UMapForgeCutawayComponent::HeightParameter(TEXT("CutawayHeight"));
const FName UMapForgeCutawayComponent::SoftnessParameter(TEXT("CutawaySoftness"));

UMapForgeCutawayComponent::UMapForgeCutawayComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	// After the camera moved this frame.
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	bAutoActivate = true;
}

bool UMapForgeCutawayComponent::IsViewBlocked(const FVector& Camera, const FVector& Target) const
{
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(MapForgeCutaway), /*bTraceComplex*/ true);
	FBox Segment(ForceInit);
	Segment += Camera;
	Segment += Target;
	for (UPrimitiveComponent* Occluder : Occluders)
	{
		// Cheap bounds test first: only the few wall chunks along the view line are traced.
		if (!IsValid(Occluder) || !Occluder->IsCollisionEnabled() || !Occluder->Bounds.GetBox().Intersect(Segment))
		{
			continue;
		}
		/**
		 * From the pawn to the camera: the pawn stands on the open side, so the trace meets the walls' front faces (triangle-mesh queries are one-sided; from
		 * the camera it would start inside the rock and miss them).
		 */
		FHitResult Hit;
		if (Occluder->LineTraceComponent(Hit, Target, Camera, Params))
		{
			return true;
		}
	}
	return false;
}

void UMapForgeCutawayComponent::WriteParameters(const FVector& FeetLocation, const FVector& CameraLocation, float CutRadius)
{
	FVector2D ToCamera(CameraLocation.X - FeetLocation.X, CameraLocation.Y - FeetLocation.Y);
	ToCamera = ToCamera.GetSafeNormal();
	const FVector Center(FeetLocation.X + ToCamera.X * CameraOffset, FeetLocation.Y + ToCamera.Y * CameraOffset, FeetLocation.Z);
	for (UMaterialInstanceDynamic* Material : Materials)
	{
		if (Material)
		{
			Material->SetVectorParameterValue(CenterParameter, FLinearColor(Center.X, Center.Y, Center.Z, 0.f));
			Material->SetScalarParameterValue(RadiusParameter, CutRadius);
			Material->SetScalarParameterValue(HeightParameter, float(FeetLocation.Z + Height));
			Material->SetScalarParameterValue(SoftnessParameter, Softness);
		}
	}
	bActive = CutRadius > 0.f;
}

void UMapForgeCutawayComponent::ApplyViewer(const FVector& FeetLocation, const FVector& CameraLocation)
{
	CurrentRadius = Radius;
	WriteParameters(FeetLocation, CameraLocation, CurrentRadius);
}

void UMapForgeCutawayComponent::ClearCut()
{
	CurrentRadius = 0.f;
	if (!bActive)
	{
		return;
	}
	for (UMaterialInstanceDynamic* Material : Materials)
	{
		if (Material)
		{
			Material->SetScalarParameterValue(RadiusParameter, 0.f);
		}
	}
	bActive = false;
}

bool UMapForgeCutawayComponent::AddPrimitive(UPrimitiveComponent* Primitive, bool bOccluder)
{
	if (!IsValid(Primitive))
	{
		return false;
	}
	bool bCut = false;
	for (int32 Slot = 0; Slot < Primitive->GetNumMaterials(); ++Slot)
	{
		UMaterialInterface* Material = Primitive->GetMaterial(Slot);
		if (!Material)
		{
			continue;
		}
		if (UMaterialInstanceDynamic* AlreadyDriven = Cast<UMaterialInstanceDynamic>(Material); AlreadyDriven && Materials.Contains(AlreadyDriven))
		{
			bCut = true;
			continue;
		}
		if (Material->IsA<UMaterialInstanceDynamic>())
		{
			continue; // Someone else's dynamic instance.
		}
		TObjectPtr<UMaterialInstanceDynamic>* Found = SourceMaterials.Find(Material);
		if (!Found)
		{
			float Unused = 0.f;
			UMaterialInstanceDynamic* Dynamic = nullptr;
			if (Material->GetScalarParameterValue(FHashedMaterialParameterInfo(RadiusParameter), Unused))
			{
				Dynamic = UMaterialInstanceDynamic::Create(Material, this);
				Dynamic->SetScalarParameterValue(RadiusParameter, 0.f);
				Materials.Add(Dynamic);
			}
			Found = &SourceMaterials.Add(Material, Dynamic);
		}
		if (*Found)
		{
			Primitive->SetMaterial(Slot, *Found);
			bCut = true;
		}
	}
	if (bCut && bOccluder && Primitive->IsCollisionEnabled())
	{
		Occluders.AddUnique(Primitive);
	}
	return bCut;
}

void UMapForgeCutawayComponent::BeginPlay()
{
	Super::BeginPlay();
	AActor* Owner = GetOwner();
	if (!bCollectOwner || !Owner)
	{
		return;
	}
	TInlineComponentArray<UPrimitiveComponent*> Primitives(Owner);
	FBox Box(ForceInit);
	for (UPrimitiveComponent* Primitive : Primitives)
	{
		if (AddPrimitive(Primitive))
		{
			Box += Primitive->Bounds.GetBox();
		}
	}
	if (!Bounds.bIsValid && Box.IsValid)
	{
		// The pawn can be hidden from anywhere the top of the owner can cover on the ground, and the cut must be able to close around it.
		const double Reach = Box.GetSize().Z + Radius;
		Bounds = FBox2D(FVector2D(Box.Min.X, Box.Min.Y), FVector2D(Box.Max.X, Box.Max.Y)).ExpandBy(Reach);
	}
	ClearCut();
}

void UMapForgeCutawayComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	const UWorld* World = GetWorld();
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	const APawn* Pawn = PC && PC->IsLocalController() ? PC->GetPawn() : nullptr;
	const FVector Location = Pawn ? Pawn->GetActorLocation() : FVector::ZeroVector;
	if (!Pawn || !Bounds.bIsValid || !Bounds.IsInside(FVector2D(Location.X, Location.Y)))
	{
		ClearCut();
		return;
	}
	const float HalfHeight = Pawn->GetSimpleCollisionHalfHeight();
	const FVector Feet = Location - FVector(0.0, 0.0, HalfHeight);
	const FVector Camera = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraLocation() : Location;

	// Cut only while a wall hides the pawn (its centre or the top of its head), fading in and out.
	const bool bBlocked = IsViewBlocked(Camera, Location) || IsViewBlocked(Camera, Location + FVector(0.0, 0.0, HalfHeight * 0.9));
	const float Target = bBlocked ? Radius : 0.f;
	const float Speed = FadeTime > UE_KINDA_SMALL_NUMBER ? Radius / FadeTime : UE_BIG_NUMBER;
	CurrentRadius = FMath::FInterpConstantTo(CurrentRadius, Target, DeltaTime, Speed);
	if (CurrentRadius > 1.f)
	{
		WriteParameters(Feet, Camera, CurrentRadius);
	}
	else
	{
		ClearCut();
	}
}
