#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "World/MapForgeWorldAsset.h"

#include "MapForgeWorldSelection.generated.h"

UENUM()
enum class EMapForgeWorldSelectionKind : uint8
{
	None,
	Node,
	Link
};

/**
 * What the map network editor's Selection panel edits: a copy of the selected node (with its side-area rules) or link.
 * Transient and editor-only.
 * FMapForgeWorldEditor writes every committed change back to the World asset in a transaction, and reloads the copy after undo or edits elsewhere.
 */
UCLASS(Transient)
class UMapForgeWorldSelection : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	EMapForgeWorldSelectionKind Kind = EMapForgeWorldSelectionKind::None;

	/** Index into the asset's Links (Kind = Link). */
	UPROPERTY()
	int32 LinkIndex = INDEX_NONE;

	/** Renaming the id changes this map's seed (and its side areas' ids) for every world seed. */
	UPROPERTY(EditAnywhere, Category = "Map", meta = (ShowOnlyInnerProperties))
	FMapForgeWorldNode Node;

	/** Read-only: the portal slots the Map Type's graph places and where (side-area rules choose one of these). */
	UPROPERTY(VisibleAnywhere, Category = "Map")
	TArray<FString> PortalSlots;

	/**
	 * Optional side areas rolled per world seed, e.g. "0-2 caves or ruins".
	 * Each rule fills one portal slot of this map; that slot decides where on the map the side portals appear.
	 */
	UPROPERTY(EditAnywhere, Category = "Side Areas", meta = (TitleProperty = "PortalSlot"))
	TArray<FMapForgeSideAreaRule> SideAreaRules;

	/** Laid out row by row by FWorldSelectionDetails (node ids and portal keys get dropdowns). */
	UPROPERTY(EditAnywhere, Category = "Link")
	FMapForgeWorldLink Link;

	/** Validation errors and warnings about the selection. */
	UPROPERTY(VisibleAnywhere, Category = "Problems")
	TArray<FString> Problems;

	/** Fills the copy from the asset. */
	void LoadNode(const UMapForgeWorldAsset& Asset, FName NodeId);
	void LoadLink(const UMapForgeWorldAsset& Asset, int32 InLinkIndex);
	void Clear();

	/** Refreshes PortalSlots and Problems from the asset (after any edit). */
	void RefreshInfo(const UMapForgeWorldAsset& Asset);

	/**
	 * Writes the copy into the asset (caller opens the transaction and calls Modify).
	 * Returns false and sets OutError if the node could not be renamed (id taken or empty); the rest is still written.
	 */
	bool Apply(UMapForgeWorldAsset& Asset, FString& OutError);

	/** Id the selected node had when loaded (the asset may rename it on Apply). */
	FName GetLoadedNodeId() const { return LoadedNodeId; }

private:
	FName LoadedNodeId;
};
