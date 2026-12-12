#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "MapForgeEditorExampleLibrary.generated.h"

class UBlueprint;
class UMapForgeRoomModule;
class UMaterialInterface;
class UWorld;

/** The example POI prefabs of the forest Map Type (placeholder engine meshes). */
UENUM(BlueprintType)
enum class EMapForgeExamplePrefab : uint8
{
	/** Tents around a campfire; anchor marker MapForge.Anchor.Chest. */
	Camp,
	/** A pillar on a round plinth; anchor marker MapForge.Anchor.Shrine. */
	Shrine,
	/** Broken walls and pillars (a Level Instance level); anchor marker MapForge.Anchor.EnemyCamp. */
	Ruins
};

USTRUCT(BlueprintType)
struct FMapForgeExamplePrefabMaterials
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	TObjectPtr<UMaterialInterface> Stone;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	TObjectPtr<UMaterialInterface> Wood;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Examples")
	TObjectPtr<UMaterialInterface> Cloth;
};

/** Editor-only builders for the example prefab content (called by Scripts/create_example_content.py). */
UCLASS()
class MAPFORGEEDITOR_API UMapForgeEditorExampleLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Replaces the Blueprint's components with the example prefab (meshes + anchor marker) and compiles it. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildExamplePrefabBlueprint(UBlueprint* Blueprint, EMapForgeExamplePrefab Kind, const FMapForgeExamplePrefabMaterials& Materials);

	/**
	 * Replaces the example actors of a prefab level (static mesh actors + an anchor marker actor, all tagged MapForgeExample) with the prefab's content,
	 * centred on the origin.
	 * Used for the Ruins Level Instance.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildExamplePrefabLevel(UWorld* World, EMapForgeExamplePrefab Kind, const FMapForgeExamplePrefabMaterials& Materials);

	/**
	 * Replaces the Blueprint's components with a room built from the module's data (crypt kit): a floor slab under the footprint's bounding box (top at Z =
	 * 0) and walls of the module's WallThickness along the inside of every footprint edge, open where the sockets are.
	 * Meant for the rectangular example modules.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildExampleRoomPrefab(UBlueprint* Blueprint, const UMapForgeRoomModule* Module, UMaterialInterface* FloorMaterial,
		UMaterialInterface* WallMaterial, float WallHeight = 400.f);

	/**
	 * Replaces the Blueprint's components with a socket piece: a wall cap that fills a Width-wide doorway inside the room (bDoorFrame off), or a door frame
	 * (posts and lintel) around a connected doorway (bDoorFrame on).
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Examples")
	static bool BuildExampleRoomCap(UBlueprint* Blueprint, bool bDoorFrame, float Width, float WallThickness, UMaterialInterface* Material, float WallHeight = 400.f);
};
