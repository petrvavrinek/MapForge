#pragma once

#include "CoreMinimal.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Views/SListView.h"

class UMapForgeRoomModule;

/** Helpers shared by the Room Module and Room Kit editors. */
namespace UE::MapForge::Editor::RoomUtil
{
	/** A stable colour per socket size tag (white for no tag). */
	FLinearColor SocketSizeColor(const FGameplayTag& SizeTag);

	/** Opens the asset editor of an object (module editor for modules). */
	void OpenAsset(UObject* Object);

	/** Counts the errors and the warnings in a list of issues. */
	void CountIssues(TConstArrayView<FMapForgeRoomIssue> Issues, int32& OutErrors, int32& OutWarnings);
}

/** A list of validation issues: icon, text; clicking a row reports the issue. */
class SMapForgeRoomIssueList : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnIssueClicked, const FMapForgeRoomIssue&);

	SLATE_BEGIN_ARGS(SMapForgeRoomIssueList) {}
		SLATE_EVENT(FOnIssueClicked, OnIssueClicked)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void SetIssues(TConstArrayView<FMapForgeRoomIssue> Issues);

private:
	using FItem = TSharedPtr<FMapForgeRoomIssue>;
	TSharedRef<ITableRow> MakeRow(FItem Item, const TSharedRef<STableViewBase>& Owner) const;

	TArray<FItem> Items;
	TSharedPtr<SListView<FItem>> List;
	FOnIssueClicked OnIssueClicked;
};

/** Top-down drawing of a module's footprint, sockets (coloured by size) and markers, fitted to the widget. */
class SMapForgeFootprintThumbnail : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SMapForgeFootprintThumbnail) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const UMapForgeRoomModule* InModule);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(128.0, 128.0); }

private:
	TWeakObjectPtr<const UMapForgeRoomModule> Module;
};
