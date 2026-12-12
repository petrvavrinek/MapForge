#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "World/MapForgeWorldAsset.h"

class SMapForgeWorldCanvas;
class UMapForgeMapType;

/**
 * Map network view of a UMapForgeWorldAsset.
 * Editable:
 * - drag maps to move them (snapped to the grid when snapping is on); drag from one portal pin to another to link them (a portal has one link);
 * - click selects, Ctrl+click adds or removes, drag a box on the background to select several; Delete removes them;
 * - right-click for Add Map, Delete, Set As Start, Add Side-Area Rule; right- or middle-drag pans, the wheel zooms, F frames the selection (or everything),
 *   Ctrl+A selects every map;
 * - side-area rules show as dashed pool boxes under their map; the primary selected map or link is edited in the Selection panel (the editor's tab), validation
 *   errors and warnings mark maps and pins.
 * The world seed (editor toolbar) rolls the instance graph (side areas with their seeds).
 * Double-clicking a map opens the level's preview with that Map Type, seed and parameters.
 */
class SMapForgeWorldView : public SCompoundWidget
{
public:
	/** Selection changed: the primary node id, a link index (into the asset's Links), or neither. */
	DECLARE_DELEGATE_TwoParams(FOnSelectionChanged, FName /*Node*/, int32 /*LinkIndex*/);

	SLATE_BEGIN_ARGS(SMapForgeWorldView) {}
		SLATE_EVENT(FOnSelectionChanged, OnSelectionChanged)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMapForgeWorldAsset* InAsset);

	/** Re-rolls with the current seed and refreshes validation (after asset edits). */
	void Refresh();

	// View settings (editor toolbar).
	int32 GetWorldSeed() const { return WorldSeed; }
	void SetWorldSeed(int32 Seed);
	bool IsShowingRolled() const { return bShowRolled; }
	void SetShowRolled(bool bShow);
	bool IsSnapping() const { return bSnapToGrid; }
	void SetSnapping(bool bSnap) { bSnapToGrid = bSnap; }
	/** Frames the selected maps, or every map when nothing is selected. */
	void ZoomToFit();
	/** Places the maps in columns by link distance from the start map (one transaction). */
	void AutoArrange();
	int32 GetNumErrors() const { return NumErrors; }
	int32 GetNumWarnings() const { return NumWarnings; }
	/** Selects and frames the next map or link with a problem (cycles). */
	void FocusNextProblem();

	/** Primary selected node (the one the Selection panel edits). */
	FName GetSelectedNode() const { return SelectedNode; }
	const TArray<FName>& GetSelectedNodes() const { return SelectedNodes; }
	bool IsNodeSelected(FName Node) const { return SelectedNodes.Contains(Node); }
	int32 GetSelectedLink() const { return SelectedLink; }
	/** Selects only this node (None clears). */
	void SelectNode(FName Node);
	/** Ctrl+click: adds or removes a node. */
	void ToggleNodeSelection(FName Node);
	/** Marquee: selects these nodes, added to the current ones when bAdd. */
	void SelectNodes(const TArray<FName>& Nodes, bool bAdd);
	void SelectLink(int32 LinkIndex);
	void ClearSelection();

	// Edits (each one transaction). Used by the canvas and the context menu.
	void AddMap(UMapForgeMapType* MapType, const FVector2D& GraphPosition);
	void DeleteSelection();
	void DeleteNodes(const TArray<FName>& Nodes);
	void DeleteLink(int32 LinkIndex);
	void SetStartNode(FName Node);
	void AddSideAreaRule(FName Node);
	void Connect(FName FromNode, FName FromPortal, FName ToNode, FName ToPortal);
	void Disconnect(FName Node, FName Portal);
	/** Commits node positions after a drag (writes every node's position, so auto-placed maps keep theirs). */
	void MoveNodes(const TMap<FName, FVector2D>& Positions);

	void OpenPreview(const FMapForgeRolledNode& Node) const;
	/** Preview of an authored node with the seed it gets from the current world seed. */
	void OpenPreview(FName AuthoredNode) const;

	/** Right-click menu: for a map, a link, or the background (Add Map at GraphPosition). */
	TSharedPtr<SWidget> MakeContextMenu(FName Node, int32 LinkIndex, const FVector2D& GraphPosition);

private:
	void NotifySelection();

	TWeakObjectPtr<UMapForgeWorldAsset> Asset;
	int32 WorldSeed = 1;
	bool bShowRolled = true;
	bool bSnapToGrid = true;
	FName SelectedNode;
	TArray<FName> SelectedNodes;
	int32 SelectedLink = INDEX_NONE;
	FOnSelectionChanged OnSelectionChanged;
	TSharedPtr<SMapForgeWorldCanvas> Canvas;
	TSharedPtr<class STextBlock> Messages;
	FMapForgeRolledWorld Rolled;
	TArray<FMapForgeWorldIssue> Issues;
	int32 NumErrors = 0;
	int32 NumWarnings = 0;
	int32 NextProblem = 0;
};
