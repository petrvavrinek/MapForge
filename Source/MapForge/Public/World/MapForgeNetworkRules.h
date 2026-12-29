#pragma once

#include "CoreMinimal.h"
#include "World/MapForgeWorldAsset.h"

#include "MapForgeNetworkRules.generated.h"

/**
 * Rolls maps and links of a world from its seed, in addition to those the world asset holds.
 * What it adds is treated like authored maps: portals, travel, side areas, session options and saving work the same.
 */
UCLASS(Abstract, EditInlineNew, DefaultToInstanced, CollapseCategories)
class MAPFORGE_API UMapForgeNetworkRules : public UObject
{
	GENERATED_BODY()

public:
	/** Adds to Network, which holds the authored maps. Must give the same result for the same seed and options, on every machine. */
	virtual void AddToNetwork(int32 WorldSeed, const FMapForgeSessionOptions& Options, FMapForgeWorldNetwork& Network) const
		PURE_VIRTUAL(UMapForgeNetworkRules::AddToNetwork, );

	/** Problems of the settings. The networks they make are checked separately. */
	virtual void Validate(const UMapForgeWorldAsset& World, TArray<FMapForgeWorldIssue>& OutIssues) const {}
};

/**
 * Layers of maps between two authored ones: From Node -> layer 1 -> layer 2 -> ... -> To Node.
 * Every map leads to at least one map of the next layer and is reached from at least one of the layer before, so there are no dead ends.
 * The number of layers grows with the Complexity of the session, so the same world can be short or long.
 *
 * The first link of a map uses Exit Portal and Entry Portal.
 * More of them use the slots Extra Exit Slot and Extra Entry Slot, whose counts must be bound to exposed graph variables, like those of side areas.
 * That includes the two authored maps.
 */
UCLASS(meta = (DisplayName = "Layered"))
class MAPFORGE_API UMapForgeNetworkRules_Layered : public UMapForgeNetworkRules
{
	GENERATED_BODY()

public:
	/** Authored map the layers start from. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network")
	FName FromNode;

	/** Authored map the last layer leads to. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network")
	FName ToNode;

	/** Layers at complexity 0. With none, From Node leads straight to To Node. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network", meta = (ClampMin = "0", ClampMax = "32"))
	int32 MinLayers = 1;

	/** Layers at complexity 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network", meta = (ClampMin = "0", ClampMax = "32"))
	int32 MaxLayers = 3;

	/** Maps side by side in a layer, rolled for each layer. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network", meta = (ClampMin = "1", ClampMax = "8"))
	int32 MinWidth = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network", meta = (ClampMin = "1", ClampMax = "8"))
	int32 MaxWidth = 2;

	/** Chance of a link from one way to the one beside it, for each place between two layers where there is room for one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network", meta = (ClampMin = "0", ClampMax = "1"))
	float CrossLinkChance = 0.5f;

	/** Maps to pick from. A layer has none twice as long as there are others. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network", meta = (TitleProperty = "Name"))
	TArray<FMapForgeSideAreaChoice> Pool;

	/** Rolled maps that get Side Areas at complexity 0. Rounded down in between. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network|Side Areas", meta = (ClampMin = "0"))
	int32 MinSideAreaMaps = 0;

	/** Rolled maps that get Side Areas at complexity 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network|Side Areas", meta = (ClampMin = "0"))
	int32 MaxSideAreaMaps = 0;

	/** The rules for those maps. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network|Side Areas", meta = (TitleProperty = "PortalSlot"))
	TArray<FMapForgeSideAreaRule> SideAreas;

	/** Rolled maps that get Special Changes at complexity 0. Rounded down in between. There can be fewer: see Special Changes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network|Special Maps", meta = (ClampMin = "0"))
	int32 MinSpecialMaps = 0;

	/** Rolled maps that get Special Changes at complexity 1. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network|Special Maps", meta = (ClampMin = "0"))
	int32 MaxSpecialMaps = 0;

	/**
	 * What makes those maps stand out, such as a higher area level and more treasure. Added to the Final Changes of the map.
	 * Only maps that nobody has to enter get them: from every map with a way there, another way leads to a map without them.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network|Special Maps", meta = (TitleProperty = "Name"))
	TArray<FMapForgeSessionVariable> SpecialChanges;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network|Portals")
	FName EntryPortal = TEXT("Entry");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network|Portals")
	FName ExtraEntrySlot = TEXT("ExtraEntry");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network|Portals")
	FName ExitPortal = TEXT("MainExit");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Network|Portals")
	FName ExtraExitSlot = TEXT("ExtraExit");

	/** Layers at a complexity between 0 and 1. */
	UFUNCTION(BlueprintPure, Category = "MapForge|Network")
	int32 GetNumLayers(float Complexity) const;

	virtual void AddToNetwork(int32 WorldSeed, const FMapForgeSessionOptions& Options, FMapForgeWorldNetwork& Network) const override;
	virtual void Validate(const UMapForgeWorldAsset& World, TArray<FMapForgeWorldIssue>& OutIssues) const override;
};
