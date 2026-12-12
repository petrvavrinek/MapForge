#include "Rooms/MapForgeRoomEditorUtil.h"

#include "Editor.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "MapForgeRoomEditorUtil"

namespace UE::MapForge::Editor::RoomUtil
{
	FLinearColor SocketSizeColor(const FGameplayTag& SizeTag)
	{
		if (!SizeTag.IsValid())
		{
			return FLinearColor::White;
		}
		const uint32 Hash = GetTypeHash(SizeTag.GetTagName().ToString());
		const uint8 Hue = uint8((Hash * 2654435761u) >> 24);
		return FLinearColor::MakeFromHSV8(Hue, 170, 255);
	}

	void OpenAsset(UObject* Object)
	{
		if (Object && GEditor)
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Object);
		}
	}

	void CountIssues(TConstArrayView<FMapForgeRoomIssue> Issues, int32& OutErrors, int32& OutWarnings)
	{
		OutErrors = 0;
		OutWarnings = 0;
		for (const FMapForgeRoomIssue& Issue : Issues)
		{
			++(Issue.bError ? OutErrors : OutWarnings);
		}
	}
}

void SMapForgeRoomIssueList::Construct(const FArguments& InArgs)
{
	OnIssueClicked = InArgs._OnIssueClicked;
	ChildSlot
	[
		SAssignNew(List, SListView<FItem>)
		.ListItemsSource(&Items)
		.SelectionMode(ESelectionMode::Single)
		.OnGenerateRow(this, &SMapForgeRoomIssueList::MakeRow)
		.OnMouseButtonClick_Lambda([this](FItem Item)
		{
			if (Item)
			{
				OnIssueClicked.ExecuteIfBound(*Item);
			}
		})
	];
}

void SMapForgeRoomIssueList::SetIssues(TConstArrayView<FMapForgeRoomIssue> Issues)
{
	Items.Reset();
	// Errors first, then warnings; otherwise in the order found.
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		for (const FMapForgeRoomIssue& Issue : Issues)
		{
			if (Issue.bError == (Pass == 0))
			{
				Items.Add(MakeShared<FMapForgeRoomIssue>(Issue));
			}
		}
	}
	if (Items.IsEmpty())
	{
		FMapForgeRoomIssue Fine;
		Fine.bError = false;
		Fine.Subject = FMapForgeRoomIssue::ESubject::Kit;
		Fine.Index = -2; // Marks the "no problems" row.
		Fine.Text = LOCTEXT("NoIssues", "No problems found.");
		Items.Add(MakeShared<FMapForgeRoomIssue>(Fine));
	}
	if (List)
	{
		List->RequestListRefresh();
	}
}

TSharedRef<ITableRow> SMapForgeRoomIssueList::MakeRow(FItem Item, const TSharedRef<STableViewBase>& Owner) const
{
	const bool bNone = Item->Index == -2 && !Item->bError;
	const FSlateBrush* Icon = bNone ? FAppStyle::GetBrush("Icons.SuccessWithColor")
		: Item->bError ? FAppStyle::GetBrush("Icons.ErrorWithColor") : FAppStyle::GetBrush("Icons.WarningWithColor");
	return SNew(STableRow<FItem>, Owner)
	.Padding(FMargin(4.f, 2.f))
	[
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(SImage).Image(Icon)
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
		[
			SNew(STextBlock).Text(Item->Text).AutoWrapText(true)
		]
	];
}

void SMapForgeFootprintThumbnail::Construct(const FArguments& InArgs, const UMapForgeRoomModule* InModule)
{
	Module = InModule;
}

int32 SMapForgeFootprintThumbnail::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	const UMapForgeRoomModule* M = Module.Get();
	if (!M || M->Footprint.Num() < 2)
	{
		return LayerId;
	}
	FBox2D Bounds(ForceInit);
	for (const FVector2D& P : M->Footprint)
	{
		Bounds += P;
	}
	const FVector2D Size = AllottedGeometry.GetLocalSize();
	constexpr double Margin = 8.0;
	const FVector2D Extent = Bounds.GetSize();
	const double Scale = FMath::Min((Size.X - 2.0 * Margin) / FMath::Max(Extent.X, 1.0), (Size.Y - 2.0 * Margin) / FMath::Max(Extent.Y, 1.0));
	const FVector2D Center = Bounds.GetCenter();
	// Module +X to the right, +Y up (top-down view as in the level editor's Top viewport has +Y down; up reads better).
	auto ToLocal = [&](const FVector2D& P) { return FVector2f(float(Size.X * 0.5 + (P.X - Center.X) * Scale), float(Size.Y * 0.5 - (P.Y - Center.Y) * Scale)); };

	TArray<FVector2f> Outline;
	for (const FVector2D& P : M->Footprint)
	{
		Outline.Add(ToLocal(P));
	}
	const FVector2f First = Outline[0]; // Copy: Add may reallocate the array the reference points into.
	Outline.Add(First);
	FSlateDrawElement::MakeLines(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(), Outline, ESlateDrawEffect::None, FLinearColor(0.75f, 0.7f, 0.6f), true, 1.5f);

	for (const FMapForgeRoomMarker& Marker : M->Markers)
	{
		const FVector2f P = ToLocal(Marker.Location);
		const TArray<FVector2f> Cross = { P + FVector2f(-2.f, 0.f), P + FVector2f(2.f, 0.f) };
		const TArray<FVector2f> Cross2 = { P + FVector2f(0.f, -2.f), P + FVector2f(0.f, 2.f) };
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), Cross, ESlateDrawEffect::None, FLinearColor(0.9f, 0.8f, 0.2f), true, 1.f);
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), Cross2, ESlateDrawEffect::None, FLinearColor(0.9f, 0.8f, 0.2f), true, 1.f);
	}
	for (const FMapForgeRoomSocket& Socket : M->Sockets)
	{
		const FVector2D Dir = Socket.GetDirection();
		const FVector2D Side(-Dir.Y, Dir.X);
		const TArray<FVector2f> Door = { ToLocal(Socket.Location - Side * Socket.Width * 0.5), ToLocal(Socket.Location + Side * Socket.Width * 0.5) };
		const TArray<FVector2f> Out = { ToLocal(Socket.Location), ToLocal(Socket.Location) + FVector2f(float(Dir.X), float(-Dir.Y)) * 7.f };
		const FLinearColor Color = UE::MapForge::Editor::RoomUtil::SocketSizeColor(Socket.SizeTag);
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), Door, ESlateDrawEffect::None, Color, true, 3.f);
		FSlateDrawElement::MakeLines(OutDrawElements, LayerId + 1, AllottedGeometry.ToPaintGeometry(), Out, ESlateDrawEffect::None, Color, true, 1.5f);
	}
	return LayerId + 2;
}

#undef LOCTEXT_NAMESPACE
