#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_Cliffs.generated.h"

class UInstancedStaticMeshComponent;

/**
 * Cliffs / Rim: instanced cliff kit pieces (theme mesh sets) along plateau risers and around the map boundary.
 * Pieces are scaled from their mesh bounds to the riser they cover, so any rock mesh works.
 *
 * Risers: samples on a jittered grid where the final ground is steeper than MinSlopeDegrees and the Cliff mask (from Plateaus / Cliffs) is set; Exclusion keeps
 * them off paths, POIs and portals.
 * Rim: rows of taller pieces just outside the playable boundary, with gaps at portals and water.
 * Instances are grouped per mesh variant and heightfield chunk (one ISM each) for later chunk streaming.
 */
UCLASS(meta = (DisplayName = "Cliffs / Rim"))
class MAPFORGE_API UMapForgeRealizer_Cliffs : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	UMapForgeRealizer_Cliffs();

	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs", meta = (Categories = "MapForge.Theme"))
	FGameplayTag PlateauTag;

	/** Falls back to the PlateauTag set when the theme has no rim pieces. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs", meta = (Categories = "MapForge.Theme"))
	FGameplayTag RimTag;

	/** Riser pieces only where this mask is >= 0.4 (None or missing mask = slope only). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs")
	FName CliffMaskName = TEXT("Cliff");

	/** No pieces where this mask is >= 0.5 (paths, POIs, portals). None or missing = no exclusion. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs")
	FName ExclusionMaskName = TEXT("Exclusion");

	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Risers", meta = (ClampMin = "5", ClampMax = "85"))
	float MinSlopeDegrees = 33.f;

	/** Risers lower than this get no pieces, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Risers", meta = (ClampMin = "0"))
	float MinRiserHeight = 150.f;

	/** Sample grid spacing along risers, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Risers", meta = (ClampMin = "50"))
	float PieceSpacing = 300.f;

	/** Piece width as a multiple of PieceSpacing (> 1 overlaps neighbours). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Risers", meta = (ClampMin = "0.1"))
	float WidthFactor = 1.6f;

	/** Pieces reach this far above the riser top, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Risers")
	float TopOffset = 30.f;

	/** Pieces start this far below the ground, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs", meta = (ClampMin = "0"))
	float BuryDepth = 100.f;

	/** Random yaw (degrees, +-) and tilt (pitch/roll, +-). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs", meta = (ClampMin = "0", ClampMax = "90"))
	float YawJitter = 12.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs", meta = (ClampMin = "0", ClampMax = "45"))
	float TiltJitter = 6.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Rim")
	bool bRim = true;

	/** Spacing of rim pieces along the boundary, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Rim", meta = (ClampMin = "100"))
	float RimSpacing = 700.f;

	/** Distance of the first row outside the boundary, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Rim")
	float RimOffset = 300.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Rim", meta = (ClampMin = "1", ClampMax = "4"))
	int32 RimRows = 2;

	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Rim", meta = (ClampMin = "50"))
	float RimRowSpacing = 450.f;

	/** Height of the first row above the ground, cm (later rows are taller). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Rim", meta = (ClampMin = "50"))
	float RimHeight = 1200.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Rim", meta = (ClampMin = "50"))
	float RimDepth = 500.f;

	/** Gap around portals, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs|Rim", meta = (ClampMin = "0"))
	float PortalClearance = 2500.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs")
	bool bCollision = true;

	virtual bool IsCosmetic() const override { return !bCollision; }

	/** Safety cap on the number of pieces. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cliffs", meta = (ClampMin = "0"))
	int32 MaxPieces = 30000;

	virtual void GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const override;
	virtual int32 GetDefaultStackOrder() const override { return 30; }
	virtual void GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const override;
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;

	int32 GetPreparedPieceCount(bool bRimPieces) const { return bRimPieces ? NumRimPieces : Pieces.Num() - NumRimPieces; }

protected:
	virtual void ResetPreparedData() override;

private:
	struct FVariant
	{
		FSoftObjectPath Mesh;
		TArray<FSoftObjectPath> Materials;
	};
	struct FPiece
	{
		int32 Variant = 0;
		int32 Chunk = 0;
		/** Where the bottom centre of the piece goes (instance-local). */
		FVector Base = FVector::ZeroVector;
		FRotator Rotation = FRotator::ZeroRotator;
		/** Wanted size, cm: X = depth (faces out of the cliff), Y = width, Z = height. */
		FVector Size = FVector::OneVector;
	};
	TArray<FVariant> Variants;
	/** Sorted by (Variant, Chunk); each run of equal keys is one ISM. */
	TArray<FPiece> Pieces;
	int32 NumRimPieces = 0;
	int32 NextPiece = 0;
};
