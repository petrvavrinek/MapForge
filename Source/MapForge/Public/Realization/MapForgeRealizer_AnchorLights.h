#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_AnchorLights.generated.h"

class UPointLightComponent;
class UStaticMesh;
class UStaticMeshComponent;

/**
 * Anchor Lights: a point light (and optionally a theme mesh, e.g. a torch or a glowing crystal) at every layout anchor with Tag (MapForge.Anchor.Light, from
 * the Cave Light Anchors node).
 * Cosmetic: built on every machine, unlike the server-only anchor handlers, because lights are not replicated gameplay.
 * The mesh comes from the theme's MapForge.Theme.Light mesh set; without one only the light is placed.
 */
UCLASS(meta = (DisplayName = "Anchor Lights"))
class MAPFORGE_API UMapForgeRealizer_AnchorLights : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	UMapForgeRealizer_AnchorLights();

	UPROPERTY(EditAnywhere, Category = "MapForge|AnchorLights", meta = (Categories = "MapForge.Anchor"))
	FGameplayTag AnchorTag;

	/** Theme mesh set placed at each light (optional). */
	UPROPERTY(EditAnywhere, Category = "MapForge|AnchorLights", meta = (Categories = "MapForge.Theme"))
	FGameplayTag MeshTag;

	/** Light height above the floor, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|AnchorLights")
	float LightHeight = 220.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|AnchorLights")
	FLinearColor Color = FLinearColor(1.f, 0.62f, 0.32f);

	/** Candela. */
	UPROPERTY(EditAnywhere, Category = "MapForge|AnchorLights", meta = (ClampMin = "0"))
	float Intensity = 60.f;

	/** Used when the anchor has no radius, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|AnchorLights", meta = (ClampMin = "0"))
	float DefaultRadius = 1400.f;

	/** +- random intensity variation per light (0..1). */
	UPROPERTY(EditAnywhere, Category = "MapForge|AnchorLights", meta = (ClampMin = "0", ClampMax = "1"))
	float IntensityVariation = 0.25f;

	/** Dynamic shadows are expensive with many lights. */
	UPROPERTY(EditAnywhere, Category = "MapForge|AnchorLights")
	bool bCastShadows = false;

	virtual bool IsCosmetic() const override { return true; }
	virtual void GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const override;
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;
	virtual void SetContentHidden(bool bHide) override;

	int32 GetLightCount() const { return Lights.Num(); }

protected:
	virtual void ResetPreparedData() override;

private:
	struct FPlannedLight
	{
		FTransform Transform;
		float Radius = 0.f;
		float Intensity = 0.f;
		int32 Mesh = INDEX_NONE;
	};
	TArray<FPlannedLight> Planned;
	TArray<FSoftObjectPath> MeshPaths;
	int32 Next = 0;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UPointLightComponent>> Lights;
};
