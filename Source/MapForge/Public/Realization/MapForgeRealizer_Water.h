#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_Water.generated.h"

class UMaterialInterface;
namespace UE::Geometry { class FDynamicMesh3; }

/**
 * Water: a ribbon mesh along every river path and a flat polygon for every lake (closed water path).
 * The layout stores no water level, so it is recovered from the carved heightfield: Carve Paths leaves the bank edge (half width from the centreline) at the
 * water line, and a lake's shore at its surface height.
 * River levels never rise along the flow or above either bank.
 * The surface ends at the highest ground next to the water, so its edge stays buried in the bank.
 * Water has no collision.
 *
 * Ribbon UV0: U across (0..1), V along the flow in metres / ribbon width (scrolling flow textures).
 */
UCLASS(meta = (DisplayName = "Water"))
class MAPFORGE_API UMapForgeRealizer_Water : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	/** Water surfaces have no collision. */
	virtual bool IsCosmetic() const override { return true; }

	UMapForgeRealizer_Water();

	UPROPERTY(EditAnywhere, Category = "MapForge|Water", meta = (Categories = "MapForge.Path"))
	FGameplayTagContainer RiverTypes;

	/** Closed paths of these types become lakes. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Water", meta = (Categories = "MapForge.Path"))
	FGameplayTagContainer LakeTypes;

	UPROPERTY(EditAnywhere, Category = "MapForge|Water", meta = (Categories = "MapForge.Theme"))
	FGameplayTag RiverMaterialTag;

	UPROPERTY(EditAnywhere, Category = "MapForge|Water", meta = (Categories = "MapForge.Theme"))
	FGameplayTag LakeMaterialTag;

	/** Used when the theme has no water material. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Water")
	TSoftObjectPtr<UMaterialInterface> FallbackMaterial;

	/** Surface sits this far below the recovered water line, cm (hides the exact shoreline). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Water", meta = (ClampMin = "0"))
	float SurfaceOffset = 30.f;

	/** The surface extends up to this far past the water edge into the bank, cm, so it meets the ground. It stops at the highest ground within this distance. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Water", meta = (ClampMin = "0"))
	float ShoreOverlap = 200.f;

	/** River ribbon sample spacing, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Water", meta = (ClampMin = "25"))
	float RiverStep = 200.f;

	/** Moving average of the river level along the flow, cm. Only ever lowers the level. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Water", meta = (ClampMin = "0"))
	float LevelSmoothing = 1500.f;

	virtual void GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const override;
	virtual int32 GetDefaultStackOrder() const override { return 10; }
	virtual void GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const override;
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;

	/**
	 * Water level of a lake before SurfaceOffset: its lowest shore point, ignoring the mouths of rivers (paths of RiverTypes).
	 * For anything that has to sit on the lake's surface.
	 */
	static double FindLakeLevel(const FMapLayout& Layout, TConstArrayView<FVector2D> Outline, const FGameplayTagContainer& RiverTypes);

	int32 GetPreparedBodyCount() const { return Bodies.Num(); }

	/** Surface mesh of one water body in map space; null once applied. */
	const UE::Geometry::FDynamicMesh3* GetPreparedBodyMesh(int32 Index) const { return Bodies.IsValidIndex(Index) ? Bodies[Index].Mesh.Get() : nullptr; }

protected:
	virtual void ResetPreparedData() override;

private:
	struct FBody
	{
		TSharedPtr<UE::Geometry::FDynamicMesh3> Mesh;
		FSoftObjectPath Material;
	};
	TArray<FBody> Bodies;
	int32 NextBody = 0;
};
