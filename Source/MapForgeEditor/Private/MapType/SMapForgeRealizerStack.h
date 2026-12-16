#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeDiagnostics.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class UMapForgeMapType;
class UMapForgeRealizer;
struct FMapForgeRealizationStats;

/**
 * The realizer stack of a Map Type: switch on and off, drag to reorder, add, duplicate, remove.
 * Every edit is undoable and goes through PostEditChangeProperty of the Map Type or the realizer.
 */
class SMapForgeRealizerStack : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnRealizerSelected, UMapForgeRealizer* /*Realizer, or null*/);

	SLATE_BEGIN_ARGS(SMapForgeRealizerStack) {}
		SLATE_EVENT(FOnRealizerSelected, OnRealizerSelected)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args, UMapForgeMapType* InMapType);

	/** Rebuilds the rows from the Map Type, keeping the selection. */
	void Refresh();
	/** The Map Type's stack differs from the rows (it was edited elsewhere). */
	bool IsOutOfDate() const;

	void SelectRealizer(const UMapForgeRealizer* Realizer);
	UMapForgeRealizer* GetSelectedRealizer() const;

	/** Times of the last run. Null while there are none. */
	void SetTimings(const FMapForgeRealizationStats* Stats);

	struct FNote
	{
		EMapForgeSeverity Severity = EMapForgeSeverity::Info;
		FString Text;
	};
	/** What the row icons show. */
	void SetNotes(TMap<TWeakObjectPtr<const UObject>, FNote>&& InNotes) { Notes = MoveTemp(InNotes); }

	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
	virtual bool SupportsKeyboardFocus() const override { return true; }

private:
	struct FItem
	{
		TWeakObjectPtr<UMapForgeRealizer> Realizer;
		int32 Index = INDEX_NONE;
	};
	using FItemPtr = TSharedPtr<FItem>;

	struct FTiming
	{
		double Milliseconds = 0.0;
		FText Detail;
	};

	TSharedRef<ITableRow> MakeRow(FItemPtr Item, const TSharedRef<STableViewBase>& Owner);
	TSharedRef<SWidget> MakeAddMenu();
	TSharedPtr<SWidget> MakeContextMenu();
	TOptional<EItemDropZone> CanDrop(const FDragDropEvent& Event, EItemDropZone Zone, FItemPtr Target) const;
	FReply Drop(const FDragDropEvent& Event, EItemDropZone Zone, FItemPtr Target);

	/** Runs Edit on the stack in a transaction and notifies about the change. */
	void EditStack(const FText& Description, TFunctionRef<void(TArray<TObjectPtr<UMapForgeRealizer>>&)> Edit);
	void AddRealizer(UClass* Class);
	void DuplicateSelected();
	void RemoveAt(int32 Index);
	void Move(int32 From, int32 To);
	void ResetToDefault();
	static void SetEnabled(UMapForgeRealizer* Realizer, bool bEnabled);
	int32 GetSelectedIndex() const;

	TWeakObjectPtr<UMapForgeMapType> MapType;
	TArray<FItemPtr> Items;
	TSharedPtr<SListView<FItemPtr>> List;
	TMap<TWeakObjectPtr<const UMapForgeRealizer>, FTiming> Timings;
	TMap<TWeakObjectPtr<const UObject>, FNote> Notes;
	FText TotalTime;
	FOnRealizerSelected OnRealizerSelected;
	bool bRefreshing = false;
};
