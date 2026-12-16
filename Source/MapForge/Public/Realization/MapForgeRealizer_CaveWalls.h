#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "IndexTypes.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_CaveWalls.generated.h"

class UDynamicMeshComponent;
class UMapForgeCutawayComponent;
class UMaterialInterface;
namespace UE::Geometry { class FDynamicMesh3; }

/** What the Cave Walls realizer puts above the cave. */
UENUM(BlueprintType)
enum class EMapForgeCaveCeiling : uint8
{
	/** Open to the sky. */
	None,
	/** An invisible slab that only casts shadows: the sun does not light the cave, local lights do. */
	ShadowOnly,
	/** A visible slab with the wall material (the cut-away opens it around the player). */
	Visible
};

/**
 * The cave wall mesh of a layout before it is split into chunks (UMapForgeRealizer_CaveWalls::BuildWallMesh).
 * Instance-local.
 * The walls of each contour loop form a closed strip whose top edge is shared with the cap, so walls plus cap are watertight except for the buried bottom edge
 * of the walls and the outer edge of the cap at the mask border.
 */
struct MAPFORGE_API FMapForgeCaveWallMesh
{
	TArray<FVector3d> Positions;
	/** Per vertex, area-weighted over the wall triangles (zero for cap-only vertices). */
	TArray<FVector3f> WallNormals;
	/** Per vertex, area-weighted over the cap triangles (zero for wall-only vertices). */
	TArray<FVector3f> CapNormals;
	/** Per vertex: wall row (0 = the buried foot ... Rows = the top edge, shared with the cap); CapRow for cap corners. */
	TArray<uint8> VertexRows;
	static constexpr uint8 CapRow = 255;
	/** Front faces as Unreal renders them (walls face the open floor, the cap faces up). */
	TArray<UE::Geometry::FIndex3i> Triangles;
	/** Per triangle: part of the top cap (else a wall). */
	TArray<bool> bCap;
	/** Per triangle: index into the chunk grid (NumChunksX * NumChunksY). */
	TArray<int32> Chunks;
	int32 NumChunksX = 0;
	int32 NumChunksY = 0;
	/** Chunk (X, Y) covers ChunkOrigin + [X, X + 1) * ChunkSize (and the same in Y). */
	FVector2D ChunkOrigin = FVector2D::ZeroVector;
	double ChunkSize = 6400.0;
	/** Extent of the SDF mask: the cap's open outer edge lies on its border. */
	FBox2D MaskBounds = FBox2D(ForceInit);
	/** Highest vertex (the top of the walls), cm. */
	double MaxZ = 0.0;

	bool IsEmpty() const { return Triangles.IsEmpty(); }
	int32 CountTriangles(bool bCapTriangles) const;
};

/**
 * Cave Walls: extrudes the layout's WallSDF mask (Cave Chambers / Tunnels) into rock walls.
 * Marching squares on the SDF give the wall contour; every contour segment becomes a strip of quads from below the floor to WallHeight (with noisy height,
 * roughness and a flared base), and the solid side gets a top cap at the same height.
 * Split into heightfield-sized chunks: walls with complex collision (they block pawns and cut the navmesh), caps without collision.
 *
 * Readability with the steep game camera: the wall material is given to a UMapForgeCutawayComponent.
 * Every frame it traces from the camera to the local player's pawn against the wall chunks; only while a wall hides the pawn does the material hide the walls
 * and cap above CutawayHeight within a small CutawayRadius of the pawn (fading in and out over CutawayFadeTime; see M_MapForge_CaveWall).
 */
UCLASS(meta = (DisplayName = "Cave Walls"))
class MAPFORGE_API UMapForgeRealizer_CaveWalls : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	UMapForgeRealizer_CaveWalls();

	/** Mask with the signed distance to the walls (cm, > 0 = rock). */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls")
	FName MaskName = TEXT("WallSDF");

	/** Theme key of the wall material (walls, cap, visible ceiling). */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls", meta = (Categories = "MapForge.Theme"))
	FGameplayTag MaterialTag;

	/** Used when the theme has no material for MaterialTag. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls")
	TSoftObjectPtr<UMaterialInterface> FallbackMaterial;

	/** Wall height above the floor, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Shape", meta = (ClampMin = "50"))
	float WallHeight = 550.f;

	/** +- variation of the wall top, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Shape", meta = (ClampMin = "0"))
	float HeightNoise = 150.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Shape", meta = (ClampMin = "100"))
	float HeightNoiseWavelength = 900.f;

	/** Walls start this far below the floor, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Shape", meta = (ClampMin = "0"))
	float BuryDepth = 100.f;

	/** Vertical subdivisions of the walls (more = rougher faces). */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Shape", meta = (ClampMin = "1", ClampMax = "12"))
	int32 Rows = 4;

	/** +- sideways bulges of the wall face, cm (the top edge stays on the contour). */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Shape", meta = (ClampMin = "0"))
	float Roughness = 45.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Shape", meta = (ClampMin = "50"))
	float RoughnessWavelength = 350.f;

	/** The wall foot leans this far into the cave (sloped walls read better from above), cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Shape", meta = (ClampMin = "0"))
	float BaseFlare = 60.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls")
	bool bCollision = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls")
	bool bAsyncCooking = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls")
	bool bCastShadows = true;

	/** Off by default. ShadowOnly keeps the sun out without hiding anything. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Ceiling")
	EMapForgeCaveCeiling Ceiling = EMapForgeCaveCeiling::None;

	/** Above the highest wall top, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Ceiling", meta = (ClampMin = "0"))
	float CeilingOffset = 200.f;

	/** Cut the walls near the player while they hide the player from the camera (local players only, game worlds). */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Cutaway")
	bool bCutaway = true;

	/** Radius of the cut around the player, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Cutaway", meta = (ClampMin = "0"))
	float CutawayRadius = 350.f;

	/** Walls are cut above this height over the player's feet, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Cutaway", meta = (ClampMin = "0"))
	float CutawayHeight = 150.f;

	/** Width of the dithered fade at the edge of the cut, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Cutaway", meta = (ClampMin = "0"))
	float CutawaySoftness = 120.f;

	/** The cut's centre moves this far from the player towards the camera (walls between them matter most), cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Cutaway", meta = (ClampMin = "0"))
	float CutawayCameraOffset = 120.f;

	/** Seconds for the cut to open or close when the view gets blocked or clear. */
	UPROPERTY(EditAnywhere, Category = "MapForge|CaveWalls|Cutaway", meta = (ClampMin = "0"))
	float CutawayFadeTime = 0.2f;

	virtual void GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const override;
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;
	virtual bool IsAsyncWorkPending() const override;

	/** The full wall mesh for a layout (pure, any thread). Empty if the layout has no MaskName mask. */
	FMapForgeCaveWallMesh BuildWallMesh(const FMapLayout& Layout) const;

	/** Wall / cap chunk components created by Apply. For tests. */
	int32 GetWallComponentCount() const { return WallComponents.Num(); }
	int32 GetCapComponentCount() const { return CapComponents.Num(); }
	int32 GetPreparedTriangleCount() const { return NumPreparedTriangles; }

protected:
	virtual void ResetPreparedData() override;

private:
	struct FChunkMesh
	{
		FVector Origin = FVector::ZeroVector;
		TSharedPtr<UE::Geometry::FDynamicMesh3> Walls;
		TSharedPtr<UE::Geometry::FDynamicMesh3> Cap;
	};
	TArray<FChunkMesh> ChunkMeshes;
	int32 NextChunk = 0;
	bool bCeilingDone = false;
	FBox CeilingBox = FBox(ForceInit);
	FBox2D CutawayBounds = FBox2D(ForceInit);
	FSoftObjectPath MaterialPath;
	int32 NumPreparedTriangles = 0;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UDynamicMeshComponent>> WallComponents;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UDynamicMeshComponent>> CapComponents;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> WallMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UMapForgeCutawayComponent> Cutaway;
};
