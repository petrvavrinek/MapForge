#include "MapType/SMapForgeRealizerStack.h"

#include "DragAndDrop/DecoratedDragDropOp.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "MapForgeMapType.h"
#include "Realization/MapForgeRealizer.h"
#include "Realization/MapForgeRealizer_NavMesh.h"
#include "SPositiveActionButton.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SMapForgeRealizerStack"

namespace UE::MapForge::Editor::RealizerStackPrivate
{
	/** A realizer row dragged to another place. */
	class FRealizerDragDrop : public FDecoratedDragDropOp
	{
	public:
		DRAG_DROP_OPERATOR_TYPE(FRealizerDragDrop, FDecoratedDragDropOp)

		static TSharedRef<FRealizerDragDrop> New(const UMapForgeMapType* MapType, int32 Index, const FText& Text)
		{
			const TSharedRef<FRealizerDragDrop> Operation = MakeShared<FRealizerDragDrop>();
			Operation->MapType = MapType;
			Operation->Index = Index;
			Operation->DefaultHoverText = Text;
			Operation->CurrentHoverText = Text;
			Operation->Construct();
			return Operation;
		}

		TWeakObjectPtr<const UMapForgeMapType> MapType;
		int32 Index = INDEX_NONE;
	};

	FText FormatMilliseconds(double Milliseconds)
	{
		return FText::FromString(Milliseconds >= 1000.0 ? FString::Printf(TEXT("%.2f s"), Milliseconds / 1000.0)
			: Milliseconds >= 10.0 ? FString::Printf(TEXT("%.0f ms"), Milliseconds) : FString::Printf(TEXT("%.1f ms"), Milliseconds));
	}
}

void SMapForgeRealizerStack::Construct(const FArguments& Args, UMapForgeMapType* InMapType)
{
	MapType = InMapType;
	OnRealizerSelected = Args._OnRealizerSelected;

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(6.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SPositiveActionButton)
				.Text(LOCTEXT("Add", "Realizer"))
				.ToolTipText(LOCTEXT("AddTip", "Add a realization step."))
				.OnGetMenuContent(this, &SMapForgeRealizerStack::MakeAddMenu)
			]
			+ SHorizontalBox::Slot().FillWidth(1.f)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(LOCTEXT("ResetTip", "Replace the stack with the default outdoor stack (undoable). The settings of the current realizers are lost."))
				.OnClicked_Lambda([this] { ResetToDefault(); return FReply::Handled(); })
				[
					SNew(SImage).Image(FAppStyle::GetBrush("PropertyWindow.DiffersFromDefault")).ColorAndOpacity(FSlateColor::UseForeground())
				]
			]
		]
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SAssignNew(List, SListView<FItemPtr>)
			.ListItemsSource(&Items)
			.SelectionMode(ESelectionMode::Single)
			.OnGenerateRow(this, &SMapForgeRealizerStack::MakeRow)
			.OnContextMenuOpening(this, &SMapForgeRealizerStack::MakeContextMenu)
			.OnSelectionChanged_Lambda([this](FItemPtr Item, ESelectInfo::Type)
			{
				if (!bRefreshing)
				{
					OnRealizerSelected.ExecuteIfBound(Item ? Item->Realizer.Get() : nullptr);
				}
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8.f, 6.f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.AutoWrapText(true)
			.Text_Lambda([this] { return TotalTime; })
		]
	];
	Refresh();
}

void SMapForgeRealizerStack::Refresh()
{
	const UMapForgeRealizer* Selected = GetSelectedRealizer();
	const int32 SelectedIndex = GetSelectedIndex();
	Items.Reset();
	FItemPtr ToSelect;
	if (const UMapForgeMapType* Type = MapType.Get())
	{
		for (int32 I = 0; I < Type->Realizers.Num(); ++I)
		{
			const FItemPtr Item = Items.Add_GetRef(MakeShared<FItem>(FItem{ Type->Realizers[I].Get(), I }));
			ToSelect = Selected && Type->Realizers[I] == Selected ? Item : ToSelect;
		}
	}
	if (!ToSelect && SelectedIndex != INDEX_NONE && !Items.IsEmpty())
	{
		// The selected one was removed: its neighbour.
		ToSelect = Items[FMath::Min(SelectedIndex, Items.Num() - 1)];
	}
	{
		TGuardValue<bool> Guard(bRefreshing, true);
		List->ClearSelection();
		List->RequestListRefresh();
		if (ToSelect)
		{
			List->SetSelection(ToSelect, ESelectInfo::Direct);
		}
	}
	UMapForgeRealizer* Now = GetSelectedRealizer();
	if (Now != Selected || !Now)
	{
		OnRealizerSelected.ExecuteIfBound(Now);
	}
}

bool SMapForgeRealizerStack::IsOutOfDate() const
{
	const UMapForgeMapType* Type = MapType.Get();
	if (!Type || Type->Realizers.Num() != Items.Num())
	{
		return Type != nullptr;
	}
	for (int32 I = 0; I < Items.Num(); ++I)
	{
		if (Items[I]->Realizer.Get() != Type->Realizers[I])
		{
			return true;
		}
	}
	return false;
}

void SMapForgeRealizerStack::SelectRealizer(const UMapForgeRealizer* Realizer)
{
	const FItemPtr* Item = Items.FindByPredicate([Realizer](const FItemPtr& I) { return I->Realizer.Get() == Realizer; });
	if (Item && Realizer)
	{
		List->SetSelection(*Item, ESelectInfo::Direct);
		List->RequestScrollIntoView(*Item);
	}
}

UMapForgeRealizer* SMapForgeRealizerStack::GetSelectedRealizer() const
{
	const TArray<FItemPtr> Selection = List->GetSelectedItems();
	return Selection.Num() == 1 && Selection[0] ? Selection[0]->Realizer.Get() : nullptr;
}

int32 SMapForgeRealizerStack::GetSelectedIndex() const
{
	const TArray<FItemPtr> Selection = List->GetSelectedItems();
	return Selection.Num() == 1 && Selection[0] ? Selection[0]->Index : INDEX_NONE;
}

void SMapForgeRealizerStack::SetTimings(const FMapForgeRealizationStats* Stats)
{
	using namespace UE::MapForge::Editor::RealizerStackPrivate;
	Timings.Reset();
	TotalTime = FText::GetEmpty();
	if (!Stats)
	{
		return;
	}
	for (const FMapForgeRealizerTiming& Timing : Stats->Realizers)
	{
		FTiming& Entry = Timings.Add(Timing.Template);
		Entry.Milliseconds = Timing.PrepareMilliseconds + Timing.ApplyMilliseconds + Timing.AsyncMilliseconds;
		Entry.Detail = FText::Format(LOCTEXT("TimingDetail", "Last run\nPrepare (worker thread): {0}\nApply (game thread): {1}\nAsync work: {2}"),
			FormatMilliseconds(Timing.PrepareMilliseconds), FormatMilliseconds(Timing.ApplyMilliseconds), FormatMilliseconds(Timing.AsyncMilliseconds));
	}
	TotalTime = FText::Format(LOCTEXT("Total", "Built in {0} ({1} assets loaded in {2})"), FormatMilliseconds(Stats->TotalMilliseconds), Stats->AssetCount,
		FormatMilliseconds(Stats->LoadMilliseconds));
}

TSharedRef<ITableRow> SMapForgeRealizerStack::MakeRow(FItemPtr Item, const TSharedRef<STableViewBase>& Owner)
{
	using namespace UE::MapForge::Editor::RealizerStackPrivate;
	const TWeakObjectPtr<UMapForgeRealizer> Realizer = Item->Realizer;
	const FText Title = Realizer.IsValid() ? Realizer->GetClass()->GetDisplayNameText() : LOCTEXT("Empty", "(empty)");
	const FText ClassTip = Realizer.IsValid() ? Realizer->GetClass()->GetToolTipText() : LOCTEXT("EmptyTip", "This entry holds no realizer. Remove it.");

	return SNew(STableRow<FItemPtr>, Owner)
		.Padding(FMargin(4.f, 3.f))
		.OnCanAcceptDrop(this, &SMapForgeRealizerStack::CanDrop)
		.OnAcceptDrop(this, &SMapForgeRealizerStack::Drop)
		.OnDragDetected_Lambda([this, Item, Title](const FGeometry&, const FPointerEvent&)
		{
			return FReply::Handled().BeginDragDrop(FRealizerDragDrop::New(MapType.Get(), Item->Index, Title));
		})
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
			[
				SNew(SImage).Image(FAppStyle::GetBrush("Icons.DragHandle")).ColorAndOpacity(FSlateColor::UseSubduedForeground())
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
			[
				SNew(SCheckBox)
				.IsEnabled(Realizer.IsValid())
				.ToolTipText(LOCTEXT("EnabledTip", "Run this realizer. Switched off, it keeps its settings."))
				.IsChecked_Lambda([Realizer] { return Realizer.IsValid() && Realizer->bEnabled ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([Realizer](ECheckBoxState State) { SetEnabled(Realizer.Get(), State == ECheckBoxState::Checked); })
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(Title)
				.ToolTipText(ClassTip)
				.OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.ColorAndOpacity_Lambda([Realizer] { return Realizer.IsValid() && Realizer->bEnabled ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f)
			[
				SNew(SImage)
				.Visibility_Lambda([this, Realizer]
				{
					const FNote* Note = Notes.Find(Realizer.Get());
					return Realizer.IsValid() && Note && Note->Severity != EMapForgeSeverity::Info ? EVisibility::Visible : EVisibility::Collapsed;
				})
				.Image_Lambda([this, Realizer]
				{
					const FNote* Note = Notes.Find(Realizer.Get());
					return FAppStyle::GetBrush(Note && Note->Severity == EMapForgeSeverity::Error ? "Icons.ErrorWithColor" : "Icons.WarningWithColor");
				})
				.ToolTipText_Lambda([this, Realizer]
				{
					const FNote* Note = Notes.Find(Realizer.Get());
					return Note ? FText::FromString(Note->Text) : FText::GetEmpty();
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).MinDesiredWidth(52.f).HAlign(HAlign_Right)
				[
					SNew(STextBlock)
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text_Lambda([this, Realizer]
					{
						const FTiming* Timing = Realizer.IsValid() && Realizer->bEnabled ? Timings.Find(Realizer.Get()) : nullptr;
						return Timing ? FormatMilliseconds(Timing->Milliseconds) : FText::GetEmpty();
					})
					.ToolTipText_Lambda([this, Realizer]
					{
						const FTiming* Timing = Timings.Find(Realizer.Get());
						return Timing ? Timing->Detail : FText::GetEmpty();
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ContentPadding(0.f)
				.ToolTipText(LOCTEXT("RemoveTip", "Remove this realizer and its settings."))
				.OnClicked_Lambda([this, Item] { RemoveAt(Item->Index); return FReply::Handled(); })
				[
					SNew(SImage).Image(FAppStyle::GetBrush("Icons.Delete")).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
			]
		];
}

TSharedRef<SWidget> SMapForgeRealizerStack::MakeAddMenu()
{
	TArray<UClass*> Classes;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		if (It->IsChildOf<UMapForgeRealizer>() && !It->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists | CLASS_HideDropDown)
			&& It->GetOutermost() != GetTransientPackage() && !It->GetName().StartsWith(TEXT("SKEL_")) && !It->GetName().StartsWith(TEXT("REINST_")))
		{
			Classes.Add(*It);
		}
	}
	Classes.Sort([](const UClass& A, const UClass& B) { return A.GetDisplayNameText().CompareTo(B.GetDisplayNameText()) < 0; });

	// Those the stack does not have yet are the likely choice.
	TArray<UClass*> Present;
	TArray<UClass*> Missing;
	for (UClass* Class : Classes)
	{
		const bool bPresent = Items.ContainsByPredicate([Class](const FItemPtr& I) { return I->Realizer.IsValid() && I->Realizer->GetClass() == Class; });
		(bPresent ? Present : Missing).Add(Class);
	}

	FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	auto AddSection = [&Menu, this](const FText& Heading, const TArray<UClass*>& Section)
	{
		if (Section.IsEmpty())
		{
			return;
		}
		Menu.BeginSection(NAME_None, Heading);
		for (UClass* Class : Section)
		{
			Menu.AddMenuEntry(Class->GetDisplayNameText(), Class->GetToolTipText(), FSlateIcon(),
				FUIAction(FExecuteAction::CreateSP(this, &SMapForgeRealizerStack::AddRealizer, Class)));
		}
		Menu.EndSection();
	};
	AddSection(LOCTEXT("NotInStack", "Not in the Stack"), Missing);
	AddSection(LOCTEXT("InStack", "Add Another"), Present);
	return Menu.MakeWidget();
}

TSharedPtr<SWidget> SMapForgeRealizerStack::MakeContextMenu()
{
	const int32 Index = GetSelectedIndex();
	if (Index == INDEX_NONE)
	{
		return nullptr;
	}
	const FName Style = FAppStyle::GetAppStyleSetName();
	FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	Menu.AddMenuEntry(LOCTEXT("MoveUp", "Move Up"), FText::GetEmpty(), FSlateIcon(Style, "Icons.ArrowUp"),
		FUIAction(FExecuteAction::CreateSP(this, &SMapForgeRealizerStack::Move, Index, Index - 1), FCanExecuteAction::CreateLambda([Index] { return Index > 0; })));
	Menu.AddMenuEntry(LOCTEXT("MoveDown", "Move Down"), FText::GetEmpty(), FSlateIcon(Style, "Icons.ArrowDown"),
		FUIAction(FExecuteAction::CreateSP(this, &SMapForgeRealizerStack::Move, Index, Index + 1),
			FCanExecuteAction::CreateLambda([this, Index] { return Index + 1 < Items.Num(); })));
	Menu.AddMenuEntry(LOCTEXT("Duplicate", "Duplicate"), FText::GetEmpty(), FSlateIcon(Style, "GenericCommands.Duplicate"),
		FUIAction(FExecuteAction::CreateSP(this, &SMapForgeRealizerStack::DuplicateSelected)));
	Menu.AddMenuEntry(LOCTEXT("Remove", "Remove"), FText::GetEmpty(), FSlateIcon(Style, "GenericCommands.Delete"),
		FUIAction(FExecuteAction::CreateSP(this, &SMapForgeRealizerStack::RemoveAt, Index)));
	return Menu.MakeWidget();
}

FReply SMapForgeRealizerStack::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	if (Event.GetKey() == EKeys::Delete && GetSelectedIndex() != INDEX_NONE)
	{
		RemoveAt(GetSelectedIndex());
		return FReply::Handled();
	}
	if (Event.GetKey() == EKeys::D && Event.IsControlDown() && GetSelectedRealizer())
	{
		DuplicateSelected();
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(Geometry, Event);
}

TOptional<EItemDropZone> SMapForgeRealizerStack::CanDrop(const FDragDropEvent& Event, EItemDropZone Zone, FItemPtr Target) const
{
	using namespace UE::MapForge::Editor::RealizerStackPrivate;
	const TSharedPtr<FRealizerDragDrop> Operation = Event.GetOperationAs<FRealizerDragDrop>();
	if (!Operation || Operation->MapType != MapType || Operation->Index == Target->Index)
	{
		return TOptional<EItemDropZone>();
	}
	return Zone == EItemDropZone::AboveItem ? EItemDropZone::AboveItem : EItemDropZone::BelowItem;
}

FReply SMapForgeRealizerStack::Drop(const FDragDropEvent& Event, EItemDropZone Zone, FItemPtr Target)
{
	using namespace UE::MapForge::Editor::RealizerStackPrivate;
	const TSharedPtr<FRealizerDragDrop> Operation = Event.GetOperationAs<FRealizerDragDrop>();
	if (!Operation || Operation->MapType != MapType)
	{
		return FReply::Unhandled();
	}
	int32 To = Target->Index + (Zone == EItemDropZone::AboveItem ? 0 : 1);
	To -= Operation->Index < To ? 1 : 0; // The place after the dragged row left its own.
	Move(Operation->Index, To);
	return FReply::Handled();
}

void SMapForgeRealizerStack::EditStack(const FText& Description, TFunctionRef<void(TArray<TObjectPtr<UMapForgeRealizer>>&)> Edit)
{
	UMapForgeMapType* Type = MapType.Get();
	if (!Type)
	{
		return;
	}
	{
		const FScopedTransaction Transaction(Description);
		FProperty* Property = FindFProperty<FProperty>(UMapForgeMapType::StaticClass(), GET_MEMBER_NAME_CHECKED(UMapForgeMapType, Realizers));
		Type->Modify();
		Type->PreEditChange(Property);
		Edit(Type->Realizers);
		FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
		Type->PostEditChangeProperty(Event);
	}
	Refresh();
}

void SMapForgeRealizerStack::AddRealizer(UClass* Class)
{
	UMapForgeMapType* Type = MapType.Get();
	const UMapForgeRealizer* Defaults = Class ? Class->GetDefaultObject<UMapForgeRealizer>() : nullptr;
	if (!Type || !Defaults)
	{
		return;
	}
	// Where the default stack has it, else before the navigation is built if it can have collision, else last.
	int32 Place = Type->Realizers.Num();
	const int32 Order = Defaults->GetDefaultStackOrder();
	if (Order != INDEX_NONE)
	{
		while (Place > 0 && Type->Realizers[Place - 1] && Type->Realizers[Place - 1]->GetDefaultStackOrder() > Order)
		{
			--Place;
		}
	}
	else if (!Defaults->IsCosmetic())
	{
		const int32 Nav = Type->Realizers.IndexOfByPredicate([](const UMapForgeRealizer* R) { return R && R->IsA<UMapForgeRealizer_NavMesh>(); });
		Place = Nav != INDEX_NONE ? Nav : Place;
	}
	UMapForgeRealizer* Added = nullptr;
	EditStack(LOCTEXT("AddTransaction", "Add Realizer"), [&](TArray<TObjectPtr<UMapForgeRealizer>>& Realizers)
	{
		Added = NewObject<UMapForgeRealizer>(Type, Class, NAME_None, Type->GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional);
		Realizers.Insert(Added, Place);
	});
	SelectRealizer(Added);
}

void SMapForgeRealizerStack::DuplicateSelected()
{
	UMapForgeMapType* Type = MapType.Get();
	const UMapForgeRealizer* Source = GetSelectedRealizer();
	const int32 Index = GetSelectedIndex();
	if (!Type || !Source)
	{
		return;
	}
	UMapForgeRealizer* Copy = nullptr;
	EditStack(LOCTEXT("DuplicateTransaction", "Duplicate Realizer"), [&](TArray<TObjectPtr<UMapForgeRealizer>>& Realizers)
	{
		Copy = DuplicateObject<UMapForgeRealizer>(Source, Type);
		Copy->SetFlags(RF_Transactional);
		Realizers.Insert(Copy, Index + 1);
	});
	SelectRealizer(Copy);
}

void SMapForgeRealizerStack::RemoveAt(int32 Index)
{
	EditStack(LOCTEXT("RemoveTransaction", "Remove Realizer"), [Index](TArray<TObjectPtr<UMapForgeRealizer>>& Realizers)
	{
		if (Realizers.IsValidIndex(Index))
		{
			Realizers.RemoveAt(Index);
		}
	});
}

void SMapForgeRealizerStack::Move(int32 From, int32 To)
{
	if (From == To || !Items.IsValidIndex(From) || !Items.IsValidIndex(To))
	{
		return;
	}
	EditStack(LOCTEXT("MoveTransaction", "Reorder Realizers"), [From, To](TArray<TObjectPtr<UMapForgeRealizer>>& Realizers)
	{
		const TObjectPtr<UMapForgeRealizer> Moved = Realizers[From];
		Realizers.RemoveAt(From);
		Realizers.Insert(Moved, To);
	});
}

void SMapForgeRealizerStack::ResetToDefault()
{
	if (UMapForgeMapType* Type = MapType.Get())
	{
		EditStack(LOCTEXT("ResetTransaction", "Reset Realizers To Default"), [Type](TArray<TObjectPtr<UMapForgeRealizer>>&) { Type->ResetToDefaultRealizers(); });
	}
}

void SMapForgeRealizerStack::SetEnabled(UMapForgeRealizer* Realizer, bool bEnabled)
{
	if (Realizer && Realizer->bEnabled != bEnabled)
	{
		const FScopedTransaction Transaction(bEnabled ? LOCTEXT("EnableTransaction", "Enable Realizer") : LOCTEXT("DisableTransaction", "Disable Realizer"));
		FProperty* Property = FindFProperty<FProperty>(UMapForgeRealizer::StaticClass(), GET_MEMBER_NAME_CHECKED(UMapForgeRealizer, bEnabled));
		Realizer->Modify();
		Realizer->PreEditChange(Property);
		Realizer->bEnabled = bEnabled;
		FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
		Realizer->PostEditChangeProperty(Event);
	}
}

#undef LOCTEXT_NAMESPACE
