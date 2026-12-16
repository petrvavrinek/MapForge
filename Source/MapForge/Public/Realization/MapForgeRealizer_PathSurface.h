#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_PathSurface.generated.h"

/** Edge pieces for one path type. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgePathEdgeRule
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|PathSurface", meta = (Categories = "MapForge.Path"))
	FGameplayTag PathType;

	/** Theme mesh set of the edge pieces. No meshes in the theme = no edges for this type. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|PathSurface", meta = (Categories = "MapForge.Theme"))
	FGameplayTag ThemeTag;

	/** Distance of the piece centreline outside the path edge, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|PathSurface")
	float EdgeOffset = 40.f;

	/** Length of one spline-mesh piece, cm. The mesh is stretched along its X axis to fit. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|PathSurface", meta = (ClampMin = "25"))
	float SegmentLength = 400.f;

	/** Raises (or sinks) the pieces relative to the ground, cm. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|PathSurface")
	float HeightOffset = 0.f;

	/** Fraction of pieces left out at random (0..1), for broken edges. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|PathSurface", meta = (ClampMin = "0", ClampMax = "1"))
	float GapChance = 0.f;
};

/**
 * Path surface: roads and trails get their look from the terrain material weights (painted by the Terrain realizer).
 * This realizer adds optional spline-mesh edge pieces (curbs, stones, logs) from the theme along both edges.
 * Pieces are left out over water (bridges) and next to portals.
 */
UCLASS(meta = (DisplayName = "Path Surface"))
class MAPFORGE_API UMapForgeRealizer_PathSurface : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	UMapForgeRealizer_PathSurface();

	UPROPERTY(EditAnywhere, Category = "MapForge|PathSurface", meta = (TitleProperty = "PathType"))
	TArray<FMapForgePathEdgeRule> Edges;

	/** No edge pieces within this distance of water paths (rivers, lakes), cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|PathSurface", meta = (ClampMin = "0"))
	float WaterClearance = 300.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|PathSurface", meta = (Categories = "MapForge.Path"))
	FGameplayTagContainer WaterTypes;

	UPROPERTY(EditAnywhere, Category = "MapForge|PathSurface")
	bool bCollision = false;

	virtual bool IsCosmetic() const override { return !bCollision; }

	virtual void GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const override;
	virtual int32 GetDefaultStackOrder() const override { return 20; }
	virtual void GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const override;
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;

	int32 GetPreparedPieceCount() const { return Pieces.Num(); }

protected:
	virtual void ResetPreparedData() override;

private:
	struct FPiece
	{
		FVector Start;
		FVector StartTangent;
		FVector End;
		FVector EndTangent;
		FSoftObjectPath Mesh;
		TArray<FSoftObjectPath> Materials;
	};
	TArray<FPiece> Pieces;
	int32 NextPiece = 0;
};
