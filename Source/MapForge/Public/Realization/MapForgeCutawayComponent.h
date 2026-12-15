#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"

#include "MapForgeCutawayComponent.generated.h"

class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPrimitiveComponent;

/**
 * Cut-away for walls, trees and anything else that can hide the player from the steep camera.
 * Created on a map instance by the Cave Walls, Room Kit and PCG Scatter realizers on machines with a local player.
 * It can also be added to any actor (e.g. a hand-placed tree Blueprint): with Collect Owner it takes the owner's primitives on BeginPlay.
 * Every frame, while the local player's pawn is inside the instance, it traces from the camera to the pawn against the cave walls (Occluders).
 * Only when a wall hides the pawn does the cut fade in: a small circle around the pawn (moved a little towards the camera) in which everything above the pawn's
 * feet + Height is hidden.
 * When the view is clear again the cut fades out.
 *
 * Material parameters (see M_MapForge_CaveWall): CutawayCenter (vector, world space), CutawayRadius, CutawayHeight (world Z of the cut plane), CutawaySoftness.
 * A material without them simply is not cut.
 * The cut is a world-space circle, so one dynamic instance can serve every primitive (and every ISM instance) that uses the same source material.
 */
UCLASS(ClassGroup = (MapForge), meta = (BlueprintSpawnableComponent))
class MAPFORGE_API UMapForgeCutawayComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UMapForgeCutawayComponent();

	static const FName CenterParameter;
	static const FName RadiusParameter;
	static const FName HeightParameter;
	static const FName SoftnessParameter;

	/** Materials whose parameters are driven. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "MapForge|Cutaway")
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;

	/** Components that can hide the pawn (the wall chunks). Only these are traced. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "MapForge|Cutaway")
	TArray<TObjectPtr<UPrimitiveComponent>> Occluders;

	/** World-space XY area of the instance: the cut is considered while the pawn is inside. */
	UPROPERTY(Transient, BlueprintReadOnly, Category = "MapForge|Cutaway")
	FBox2D Bounds = FBox2D(ForceInit);

	/** Radius of the cut while the view is blocked, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cutaway", meta = (ClampMin = "0"))
	float Radius = 350.f;

	/** Walls are cut above the pawn's feet + Height, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cutaway", meta = (ClampMin = "0"))
	float Height = 150.f;

	/** Width of the dithered fade at the edge of the cut, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cutaway", meta = (ClampMin = "0"))
	float Softness = 120.f;

	/** The cut's centre moves this far from the pawn towards the camera, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cutaway", meta = (ClampMin = "0"))
	float CameraOffset = 120.f;

	/** Seconds for the cut to open fully or close. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cutaway", meta = (ClampMin = "0"))
	float FadeTime = 0.2f;

	/**
	 * On BeginPlay, add every primitive of the owner (AddPrimitive) and, if Bounds is not set, use the owner's bounds grown by its height + Radius.
	 * For cut-away content placed by hand; realizers fill the component themselves.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Cutaway")
	bool bCollectOwner = false;

	/**
	 * Swaps the primitive's cut-away materials (those with the CutawayRadius parameter) for dynamic instances this component drives, one per source material.
	 * With bOccluder, a primitive that got such a material and has collision is also traced (trees and walls need collision to open the cut).
	 * Returns true if any slot was swapped.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Cutaway")
	bool AddPrimitive(UPrimitiveComponent* Primitive, bool bOccluder = true);

	/** True if an occluder lies between Camera and Target (world space). Public for tests. */
	bool IsViewBlocked(const FVector& Camera, const FVector& Target) const;

	/** Writes a full cut for a viewer (pawn feet location, camera location) immediately. Public for tests. */
	void ApplyViewer(const FVector& FeetLocation, const FVector& CameraLocation);

	/** Turns the cut off (radius 0) immediately. */
	void ClearCut();

	/** True while the cut is (partly) open. */
	bool IsCutActive() const { return bActive; }

	float GetCurrentRadius() const { return CurrentRadius; }

	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	void WriteParameters(const FVector& FeetLocation, const FVector& CameraLocation, float CutRadius);

	/** Source material -> its dynamic instance (null: the material has no cut-away parameters). */
	UPROPERTY(Transient)
	TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInstanceDynamic>> SourceMaterials;

	float CurrentRadius = 0.f;
	bool bActive = true; // Forces the first ClearCut to write.
};
