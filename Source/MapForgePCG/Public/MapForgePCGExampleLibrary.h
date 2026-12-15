#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "MapForgePCGExampleLibrary.generated.h"

class UMaterialInterface;
class UPCGGraph;
class UStaticMesh;

UENUM(BlueprintType)
enum class EMapForgePCGExampleGraph : uint8
{
	/** Trees by ForestDensity, rocks on slopes, grass in the open; nothing on roads, rivers or POIs (Exclusion). */
	Forest,
	/** Clearing regions: grass and a few rocks, no trees. */
	Meadow,
	/** POI clearings: a ring of grass and rocks around the prefab (FootprintDistance). */
	Clearing,
	/** Caves: stalagmites (tall rocks) along the walls (WallSDF), small debris on the open floor; never on the exclusion. */
	Cave
};

/** Placeholder meshes of the example scatter graphs. */
USTRUCT(BlueprintType)
struct MAPFORGEPCG_API FMapForgePCGExampleMeshes
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	TObjectPtr<UStaticMesh> Tree;

	/** Overrides the tree mesh's material; none keeps the mesh's own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	TObjectPtr<UMaterialInterface> TreeMaterial;

	/** Smallest random scale of a tree. The defaults suit the 1 m engine cone; use about 1 for a real-sized tree mesh. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	FVector TreeScaleMin = FVector(2.6, 2.6, 6.0);

	/** Largest random scale of a tree (uniform if both scales are uniform). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	FVector TreeScaleMax = FVector(3.6, 3.6, 9.0);

	/**
	 * Raises every tree above the ground, cm.
	 * The default lifts the centre-pivoted engine cone onto the ground; use 0 for a mesh whose pivot is at the base of the trunk.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	float TreeOffsetZ = 380.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	TObjectPtr<UStaticMesh> Rock;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	TObjectPtr<UMaterialInterface> RockMaterial;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	TObjectPtr<UStaticMesh> Grass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	TObjectPtr<UMaterialInterface> GrassMaterial;
};

/** Builds the example PCG scatter graphs in code, so the example assets and the automation tests share one definition. */
UCLASS()
class MAPFORGEPCG_API UMapForgePCGExampleLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Replaces the graph's nodes with the example. Returns false if a node or edge could not be created. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildExampleScatterGraph(UPCGGraph* Graph, EMapForgePCGExampleGraph Kind, const FMapForgePCGExampleMeshes& Meshes);
};
