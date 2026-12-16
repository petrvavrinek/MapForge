#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeVariables.h"
#include "GraphEditorDragDropAction.h"
#include "IDetailCustomization.h"
#include "UObject/Object.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

#include "SMapForgeVariables.generated.h"

class UMapForgeGraph;

/** Stands for one graph variable in the details panel, which can only show objects. The rows edit the graph directly. */
UCLASS(Transient)
class UMapForgeVariableProxy : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TWeakObjectPtr<UMapForgeGraph> Graph;

	FGuid Id;
};

/** Details of a variable: name, type, default, exposed, category, tooltip, limits, and where it is used. */
class FMapForgeVariableDetails : public IDetailCustomization
{
public:
	virtual void CustomizeDetails(IDetailLayoutBuilder& Builder) override;
};

/** A variable dragged from the Variables panel: onto the graph to add a Get node, or within the panel to reorder. */
class FMapForgeVariableDragDrop : public FGraphSchemaActionDragDropAction
{
public:
	DRAG_DROP_OPERATOR_TYPE(FMapForgeVariableDragDrop, FGraphSchemaActionDragDropAction)

	static TSharedRef<FMapForgeVariableDragDrop> New(const UMapForgeGraph& Graph, const FGuid& Id);

	FGuid Variable;
};

/** The variables of a generation graph by category: add, rename, reorder, expose, delete, find uses, drag into the graph. */
class SMapForgeVariables : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnVariable, const FGuid& /*Id*/);

	SLATE_BEGIN_ARGS(SMapForgeVariables) {}
		/** Invalid id: nothing selected. */
		SLATE_EVENT(FOnVariable, OnVariableSelected)
		SLATE_EVENT(FOnVariable, OnFindUses)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args, UMapForgeGraph* InGraph);

	/** Rebuilds the rows from the graph, keeping the selection. */
	void Refresh();
	void ClearSelection();

	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual bool SupportsKeyboardFocus() const override { return true; }

private:
	/** A category header if Id is invalid, else a variable. */
	struct FItem
	{
		FGuid Id;
		FString Category;
		bool bStartRename = false;
	};
	using FItemPtr = TSharedPtr<FItem>;

	TSharedRef<ITableRow> MakeRow(FItemPtr Item, const TSharedRef<STableViewBase>& Owner);
	TSharedRef<SWidget> MakeAddMenu();
	TSharedPtr<SWidget> MakeContextMenu();
	void OnSelectionChanged(FItemPtr Item, ESelectInfo::Type Info);
	TOptional<EItemDropZone> CanDrop(const FDragDropEvent& Event, EItemDropZone Zone, FItemPtr Target) const;
	FReply Drop(const FDragDropEvent& Event, EItemDropZone Zone, FItemPtr Target);

	void AddVariable(const FMapForgeValueType& Type);
	void DuplicateVariable(FGuid Id);
	void DeleteVariable(FGuid Id);
	void StartRename(FGuid Id);
	FGuid GetSelectedId() const;

	TWeakObjectPtr<UMapForgeGraph> Graph;
	TArray<FItemPtr> Items;
	TSharedPtr<SListView<FItemPtr>> List;
	FOnVariable OnVariableSelected;
	FOnVariable OnFindUses;
	FGuid PendingRename;
	bool bRefreshing = false;
};
