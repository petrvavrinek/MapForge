#include "Variables/SMapForgeVariables.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Graph/MapForgeEdGraphSchema.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "Misc/MessageDialog.h"
#include "Nodes/MapForgeNodes_Values.h"
#include "PropertyHandle.h"
#include "SPositiveActionButton.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Variables/MapForgeVariableEditing.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "SMapForgeVariables"

namespace UE::MapForge::Editor::VariablesPanelPrivate
{
	const FName CategoryKey(TEXT("Category"));
	const FName ToolTipKey(TEXT("ToolTip"));
	const FName ClampMinKey(TEXT("ClampMin"));
	const FName ClampMaxKey(TEXT("ClampMax"));

	bool CheckName(const UMapForgeGraph* Graph, const FGuid& Id, const FText& Text, FText& OutError)
	{
		const FString Name = Text.ToString().TrimStartAndEnd();
		const FPropertyBagPropertyDesc* Taken = Graph ? Graph->FindVariable(FName(*Name)) : nullptr;
		if (Name.IsEmpty() || !FInstancedPropertyBag::IsPropertyNameValid(FName(*Name)))
		{
			OutError = LOCTEXT("BadName", "Use letters, digits and underscores.");
			return false;
		}
		if (Taken && Taken->ID != Id)
		{
			OutError = LOCTEXT("TakenName", "Another variable has this name.");
			return false;
		}
		return true;
	}

	void Rename(UMapForgeGraph* Graph, const FGuid& Id, const FText& Text)
	{
		const FName Name(*Text.ToString().TrimStartAndEnd());
		const FPropertyBagPropertyDesc* Variable = Graph ? Graph->FindVariable(Id) : nullptr;
		FText Error;
		if (Variable && Variable->Name != Name && CheckName(Graph, Id, Text, Error))
		{
			EditGraph(*Graph, LOCTEXT("RenameTransaction", "Rename Variable"), [&] { Graph->RenameVariable(Id, Name); });
		}
	}

	void SetMetaData(UMapForgeGraph* Graph, const FGuid& Id, FName Key, const FString& Value, const FText& Description)
	{
		if (Graph && Graph->FindVariable(Id) && Graph->GetVariableMetaData(Id, Key) != Value)
		{
			EditGraph(*Graph, Description, [&] { Graph->SetVariableMetaData(Id, Key, Value); });
		}
	}

	void SetExposed(UMapForgeGraph* Graph, const FGuid& Id, bool bExposed)
	{
		if (Graph && Graph->FindVariable(Id))
		{
			EditGraph(*Graph, LOCTEXT("ExposeTransaction", "Change Variable Exposed"), [&] { Graph->SetVariableExposed(Id, bExposed); });
		}
	}

	TSharedRef<STextBlock> MakeLabel(const FText& Text)
	{
		return SNew(STextBlock).Text(Text).Font(IDetailLayoutBuilder::GetDetailFont());
	}
}

// Details of one variable

void FMapForgeVariableDetails::CustomizeDetails(IDetailLayoutBuilder& Builder)
{
	using namespace UE::MapForge::Editor;
	using namespace UE::MapForge::Editor::VariablesPanelPrivate;

	TArray<TWeakObjectPtr<UObject>> Objects;
	Builder.GetObjectsBeingCustomized(Objects);
	const UMapForgeVariableProxy* Proxy = Objects.Num() == 1 ? Cast<UMapForgeVariableProxy>(Objects[0].Get()) : nullptr;
	UMapForgeGraph* Graph = Proxy ? Proxy->Graph.Get() : nullptr;
	const FPropertyBagPropertyDesc* Variable = Graph ? Graph->FindVariable(Proxy->Id) : nullptr;
	if (!Variable)
	{
		return;
	}
	const FGuid Id = Variable->ID;
	const TWeakObjectPtr<UMapForgeGraph> WeakGraph = Graph;
	const FMapForgeValueType Type = FMapForgeValueType::FromVariable(*Variable);
	const TWeakPtr<IPropertyUtilities> Utilities = Builder.GetPropertyUtilities();

	IDetailCategoryBuilder& Category = Builder.EditCategory(TEXT("Variable"), LOCTEXT("VariableCategory", "Variable"));

	Category.AddCustomRow(LOCTEXT("Name", "Name"))
		.NameContent()[MakeLabel(LOCTEXT("Name", "Name"))]
		.ValueContent().MinDesiredWidth(200.f)
		[
			SNew(SEditableTextBox)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text_Lambda([WeakGraph, Id]
			{
				const FPropertyBagPropertyDesc* Current = WeakGraph.IsValid() ? WeakGraph->FindVariable(Id) : nullptr;
				return Current ? FText::FromName(Current->Name) : FText::GetEmpty();
			})
			.OnVerifyTextChanged_Lambda([WeakGraph, Id](const FText& Text, FText& OutError) { return CheckName(WeakGraph.Get(), Id, Text, OutError); })
			.OnTextCommitted_Lambda([WeakGraph, Id](const FText& Text, ETextCommit::Type) { Rename(WeakGraph.Get(), Id, Text); })
		];

	Category.AddCustomRow(LOCTEXT("Type", "Type"))
		.NameContent()[MakeLabel(LOCTEXT("Type", "Type"))]
		.ValueContent().MinDesiredWidth(200.f)
		[
			SNew(SComboButton)
			.ToolTipText(LOCTEXT("TypeTip", "The default value is kept if it converts. Bindings to settings of another type stop compiling."))
			.OnGetMenuContent_Lambda([WeakGraph, Id, Utilities]
			{
				FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
				BuildVariableTypeMenu(Menu, [WeakGraph, Id, Utilities](const FMapForgeValueType& NewType)
				{
					UMapForgeGraph* Target = WeakGraph.Get();
					const FPropertyBagPropertyDesc* Current = Target ? Target->FindVariable(Id) : nullptr;
					if (Current && FMapForgeValueType::FromVariable(*Current) != NewType)
					{
						EditGraph(*Target, LOCTEXT("TypeTransaction", "Change Variable Type"), [&] { Target->SetVariableType(Id, NewType); });
						if (const TSharedPtr<IPropertyUtilities> Pinned = Utilities.Pin())
						{
							Pinned->RequestForceRefresh();
						}
					}
				});
				return Menu.MakeWidget();
			})
			.ButtonContent()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(SImage).Image(FAppStyle::GetBrush("Kismet.AllClasses.VariableIcon")).ColorAndOpacity(GetValueTypeColor(Type))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[MakeLabel(FText::FromString(Type.ToString()))]
			]
		];

	// The default value, with the editor widget of its type.
	const TSharedRef<FVariableBag> Bag = MakeShared<FVariableBag>();
	Bag->Values = Graph->GetVariableBag();
	const FPropertyBagPropertyDesc* Copy = Bag->Values.FindPropertyDescByID(Id);
	IDetailPropertyRow* DefaultRow = Copy && Copy->CachedProperty
		? Category.AddExternalStructureProperty(StaticCastSharedRef<IStructureDataProvider>(Bag).ToSharedPtr(), Copy->CachedProperty->GetFName(), EPropertyLocation::Default,
			FAddPropertyParams().ForceShowProperty()) : nullptr;
	if (DefaultRow)
	{
		DefaultRow->DisplayName(LOCTEXT("Default", "Default Value"));
		DefaultRow->ToolTip(LOCTEXT("DefaultTip", "Used wherever the variable is not overridden."));
		DefaultRow->OverrideResetToDefault(FResetToDefaultOverride::Hide());
		if (const TSharedPtr<IPropertyHandle> ValueHandle = DefaultRow->GetPropertyHandle())
		{
			const auto OnChanged = TDelegate<void(const FPropertyChangedEvent&)>::CreateLambda([WeakGraph, Id, Bag](const FPropertyChangedEvent& Event)
			{
				UMapForgeGraph* Target = WeakGraph.Get();
				if (!Target || Event.ChangeType == EPropertyChangeType::Interactive)
				{
					return;
				}
				const FMapForgeValueRef Value = UE::MapForge::GetBagValue(Bag->Values, Id);
				const FMapForgeValueRef Current = Target->GetVariableDefault(Id);
				if (Value.Property && Current.Property && Value.DiffersFrom(Current.Property, Current.Memory))
				{
					EditGraph(*Target, LOCTEXT("DefaultTransaction", "Change Variable Default"), [&] { Target->SetVariableDefault(Id, Value); });
				}
			});
			ValueHandle->SetOnPropertyValueChangedWithData(OnChanged);
			ValueHandle->SetOnChildPropertyValueChangedWithData(OnChanged);
		}
	}

	Category.AddCustomRow(LOCTEXT("Exposed", "Exposed"))
		.NameContent()[MakeLabel(LOCTEXT("Exposed", "Exposed"))]
		.ValueContent()
		[
			SNew(SCheckBox)
			.ToolTipText(LOCTEXT("ExposedTip", "Map Types, world maps, side areas, Subgraph nodes and the preview can override the value."))
			.IsChecked_Lambda([WeakGraph, Id] { return WeakGraph.IsValid() && WeakGraph->IsVariableExposed(Id) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([WeakGraph, Id](ECheckBoxState State) { SetExposed(WeakGraph.Get(), Id, State == ECheckBoxState::Checked); })
		];

	auto AddTextRow = [&](const FText& Label, const FText& ToolTip, FName Key, bool bNumber)
	{
		Category.AddCustomRow(Label)
			.NameContent()[MakeLabel(Label)]
			.ValueContent().MinDesiredWidth(200.f)
			[
				SNew(SEditableTextBox)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.ToolTipText(ToolTip)
				.Text_Lambda([WeakGraph, Id, Key] { return WeakGraph.IsValid() ? FText::FromString(WeakGraph->GetVariableMetaData(Id, Key)) : FText::GetEmpty(); })
				.OnVerifyTextChanged_Lambda([bNumber](const FText& Text, FText& OutError)
				{
					const bool bValid = !bNumber || Text.IsEmpty() || Text.ToString().TrimStartAndEnd().IsNumeric();
					OutError = bValid ? FText::GetEmpty() : LOCTEXT("NotANumber", "Type a number, or nothing for no limit.");
					return bValid;
				})
				.OnTextCommitted_Lambda([WeakGraph, Id, Key, Label, bNumber, Utilities](const FText& Text, ETextCommit::Type)
				{
					const FString Value = Text.ToString().TrimStartAndEnd();
					UMapForgeGraph* Target = WeakGraph.Get();
					if (!Target || (bNumber && !Value.IsEmpty() && !Value.IsNumeric()) || Target->GetVariableMetaData(Id, Key) == Value)
					{
						return;
					}
					SetMetaData(Target, Id, Key, Value, FText::Format(LOCTEXT("MetaTransaction", "Change Variable {0}"), Label));
					if (const TSharedPtr<IPropertyUtilities> Pinned = bNumber ? Utilities.Pin() : nullptr)
					{
						Pinned->RequestForceRefresh(); // The default value's widget has the limits.
					}
				})
			];
	};
	AddTextRow(LOCTEXT("CategoryRow", "Category"), LOCTEXT("CategoryTip", "Groups variables here and wherever they can be overridden."), CategoryKey, false);
	AddTextRow(LOCTEXT("ToolTipRow", "Tooltip"), LOCTEXT("ToolTipTip", "Shown wherever the variable can be overridden."), ToolTipKey, false);
	if (Type.Type == EPropertyBagPropertyType::Int32 || Type.Type == EPropertyBagPropertyType::Double)
	{
		AddTextRow(LOCTEXT("MinRow", "Minimum"), LOCTEXT("MinTip", "Lowest value that can be typed. Empty for no limit."), ClampMinKey, true);
		AddTextRow(LOCTEXT("MaxRow", "Maximum"), LOCTEXT("MaxTip", "Highest value that can be typed. Empty for no limit."), ClampMaxKey, true);
	}

	TArray<FMapForgeVariableUse> Uses;
	Graph->FindVariableUses(Id, Uses);
	TArray<FString> Lines;
	for (const FMapForgeVariableUse& Use : Uses)
	{
		Lines.Add(Use.Setting.IsValid() ? FString::Printf(TEXT("%s: %s"), *Use.Node->GetNodeTitle(), *UE::MapForge::DescribeSetting(*Use.Node, Use.Setting))
			: FString(TEXT("Get node in the graph")));
	}
	Category.AddCustomRow(LOCTEXT("UsedBy", "Used By"))
		.NameContent()[MakeLabel(LOCTEXT("UsedBy", "Used By"))]
		.ValueContent().MinDesiredWidth(200.f).MaxDesiredWidth(400.f)
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.AutoWrapText(true)
			.Text(Lines.IsEmpty() ? LOCTEXT("NotUsed", "Nothing yet") : FText::FromString(FString::Join(Lines, TEXT("\n"))))
		];
}

// Drag

TSharedRef<FMapForgeVariableDragDrop> FMapForgeVariableDragDrop::New(const UMapForgeGraph& Graph, const FGuid& Id)
{
	TSharedRef<FMapForgeVariableDragDrop> Operation = MakeShared<FMapForgeVariableDragDrop>();
	Operation->Variable = Id;
	Operation->SourceAction = UMapForgeEdGraphSchema::MakeGetVariableAction(Graph, Id);
	Operation->Construct();
	return Operation;
}

// Panel

void SMapForgeVariables::Construct(const FArguments& Args, UMapForgeGraph* InGraph)
{
	Graph = InGraph;
	OnVariableSelected = Args._OnVariableSelected;
	OnFindUses = Args._OnFindUses;

	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(6.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SPositiveActionButton)
				.Text(LOCTEXT("AddVariable", "Variable"))
				.ToolTipText(LOCTEXT("AddVariableTip", "Add a variable. Bind node settings to it in the node details, or drag it into the graph."))
				.OnGetMenuContent(this, &SMapForgeVariables::MakeAddMenu)
			]
		]
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SAssignNew(List, SListView<FItemPtr>)
			.ListItemsSource(&Items)
			.SelectionMode(ESelectionMode::Single)
			.OnGenerateRow(this, &SMapForgeVariables::MakeRow)
			.OnSelectionChanged(this, &SMapForgeVariables::OnSelectionChanged)
			.OnContextMenuOpening(this, &SMapForgeVariables::MakeContextMenu)
		]
	];
	Refresh();
}

void SMapForgeVariables::Refresh()
{
	using namespace UE::MapForge::Editor::VariablesPanelPrivate;
	const UMapForgeGraph* Source = Graph.Get();
	const FGuid Selected = GetSelectedId();

	// Variables without a category first, then each category where its first variable is.
	TArray<TPair<FString, TArray<FGuid>>> Categories;
	Categories.Emplace();
	for (const FPropertyBagPropertyDesc& Variable : Source ? Source->GetVariables() : TConstArrayView<FPropertyBagPropertyDesc>())
	{
		const FString Category = Source->GetVariableMetaData(Variable.ID, CategoryKey);
		TPair<FString, TArray<FGuid>>* Entry = Categories.FindByPredicate([&Category](const TPair<FString, TArray<FGuid>>& C) { return C.Key == Category; });
		if (!Entry)
		{
			Entry = &Categories.Emplace_GetRef(Category, TArray<FGuid>());
		}
		Entry->Value.Add(Variable.ID);
	}

	Items.Reset();
	FItemPtr ToSelect;
	FItemPtr ToRename;
	for (const TPair<FString, TArray<FGuid>>& Category : Categories)
	{
		if (!Category.Key.IsEmpty())
		{
			Items.Add(MakeShared<FItem>(FItem{ FGuid(), Category.Key }));
		}
		for (const FGuid& Id : Category.Value)
		{
			const FItemPtr Item = Items.Add_GetRef(MakeShared<FItem>(FItem{ Id, Category.Key, Id == PendingRename }));
			ToSelect = Id == Selected ? Item : ToSelect;
			ToRename = Item->bStartRename ? Item : ToRename;
		}
	}
	PendingRename.Invalidate();

	{
		TGuardValue<bool> Guard(bRefreshing, true);
		List->RequestListRefresh();
		List->ClearSelection();
		if (ToSelect)
		{
			List->SetSelection(ToSelect, ESelectInfo::Direct);
		}
	}
	if (Selected.IsValid() && !ToSelect)
	{
		OnVariableSelected.ExecuteIfBound(FGuid()); // The selected variable was deleted.
	}
	if (ToRename)
	{
		List->SetSelection(ToRename, ESelectInfo::Direct);
		List->RequestScrollIntoView(ToRename);
	}
}

void SMapForgeVariables::ClearSelection()
{
	TGuardValue<bool> Guard(bRefreshing, true);
	List->ClearSelection();
}

FGuid SMapForgeVariables::GetSelectedId() const
{
	const TArray<FItemPtr> Selection = List->GetSelectedItems();
	return Selection.Num() == 1 && Selection[0] ? Selection[0]->Id : FGuid();
}

void SMapForgeVariables::OnSelectionChanged(FItemPtr Item, ESelectInfo::Type Info)
{
	if (!bRefreshing)
	{
		OnVariableSelected.ExecuteIfBound(Item ? Item->Id : FGuid());
	}
}

TSharedRef<ITableRow> SMapForgeVariables::MakeRow(FItemPtr Item, const TSharedRef<STableViewBase>& Owner)
{
	using namespace UE::MapForge::Editor;
	using namespace UE::MapForge::Editor::VariablesPanelPrivate;
	const FGuid Id = Item->Id;
	const TWeakObjectPtr<UMapForgeGraph> WeakGraph = Graph;

	if (!Id.IsValid())
	{
		return SNew(STableRow<FItemPtr>, Owner)
			.ShowSelection(false)
			.OnCanAcceptDrop(this, &SMapForgeVariables::CanDrop)
			.OnAcceptDrop(this, &SMapForgeVariables::Drop)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("Brushes.Header"))
				.Padding(FMargin(8.f, 4.f))
				[
					SNew(STextBlock).Text(FText::FromString(Item->Category)).TextStyle(FAppStyle::Get(), "SmallText.Subdued")
				]
			];
	}

	const FPropertyBagPropertyDesc* Variable = Graph.IsValid() ? Graph->FindVariable(Id) : nullptr;
	const FMapForgeValueType Type = Variable ? FMapForgeValueType::FromVariable(*Variable) : FMapForgeValueType();
	TSharedPtr<SInlineEditableTextBlock> NameText;
	const TSharedRef<STableRow<FItemPtr>> Row = SNew(STableRow<FItemPtr>, Owner)
		.Padding(FMargin(8.f, 2.f))
		.ToolTipText_Lambda([WeakGraph, Id, Type]
		{
			const FString ToolTip = WeakGraph.IsValid() ? WeakGraph->GetVariableMetaData(Id, ToolTipKey) : FString();
			return FText::FromString(ToolTip.IsEmpty() ? Type.ToString() : Type.ToString() + TEXT("\n") + ToolTip);
		})
		.OnCanAcceptDrop(this, &SMapForgeVariables::CanDrop)
		.OnAcceptDrop(this, &SMapForgeVariables::Drop)
		.OnDragDetected_Lambda([WeakGraph, Id](const FGeometry&, const FPointerEvent&)
		{
			return WeakGraph.IsValid() ? FReply::Handled().BeginDragDrop(FMapForgeVariableDragDrop::New(*WeakGraph, Id)) : FReply::Unhandled();
		});
	Row->SetContent(
		SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
		[
			SNew(SImage).Image(FAppStyle::GetBrush("Kismet.AllClasses.VariableIcon")).ColorAndOpacity(GetValueTypeColor(Type))
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
		[
			SAssignNew(NameText, SInlineEditableTextBlock)
			.Text_Lambda([WeakGraph, Id]
			{
				const FPropertyBagPropertyDesc* Current = WeakGraph.IsValid() ? WeakGraph->FindVariable(Id) : nullptr;
				return Current ? FText::FromName(Current->Name) : FText::GetEmpty();
			})
			.IsSelected(FIsSelected::CreateSP(Row, &STableRow<FItemPtr>::IsSelectedExclusively))
			.OnVerifyTextChanged_Lambda([WeakGraph, Id](const FText& Text, FText& OutError) { return CheckName(WeakGraph.Get(), Id, Text, OutError); })
			.OnTextCommitted_Lambda([WeakGraph, Id](const FText& Text, ETextCommit::Type CommitType)
			{
				if (CommitType != ETextCommit::OnCleared)
				{
					Rename(WeakGraph.Get(), Id, Text);
				}
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f)
		[
			SNew(STextBlock)
			.ColorAndOpacity(FSlateColor::UseSubduedForeground())
			.Text_Lambda([WeakGraph, Id]
			{
				const FString Value = WeakGraph.IsValid() ? WeakGraph->GetVariableDefault(Id).ToString() : FString();
				return FText::FromString(Value.Len() > 24 ? Value.Left(24) + TEXT("...") : Value);
			})
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SButton)
			.ButtonStyle(FAppStyle::Get(), "SimpleButton")
			.ContentPadding(0.f)
			.ToolTipText_Lambda([WeakGraph, Id]
			{
				return WeakGraph.IsValid() && WeakGraph->IsVariableExposed(Id) ? LOCTEXT("ExposedIcon", "Exposed: Map Types, world maps and Subgraph nodes can override it.")
					: LOCTEXT("PrivateIcon", "Private: only this graph uses it.");
			})
			.OnClicked_Lambda([WeakGraph, Id]
			{
				SetExposed(WeakGraph.Get(), Id, WeakGraph.IsValid() && !WeakGraph->IsVariableExposed(Id));
				return FReply::Handled();
			})
			[
				SNew(SImage)
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image_Lambda([WeakGraph, Id]
				{
					return FAppStyle::GetBrush(WeakGraph.IsValid() && WeakGraph->IsVariableExposed(Id) ? "Kismet.VariableList.ExposeForInstance" : "Kismet.VariableList.HideForInstance");
				})
			]
		]);

	if (Item->bStartRename)
	{
		Item->bStartRename = false;
		RegisterActiveTimer(0.f, FWidgetActiveTimerDelegate::CreateLambda([WeakText = TWeakPtr<SInlineEditableTextBlock>(NameText)](double, float)
		{
			if (const TSharedPtr<SInlineEditableTextBlock> Text = WeakText.Pin())
			{
				Text->EnterEditingMode();
			}
			return EActiveTimerReturnType::Stop;
		}));
	}
	return Row;
}

TSharedRef<SWidget> SMapForgeVariables::MakeAddMenu()
{
	FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	Menu.BeginSection(NAME_None, LOCTEXT("TypeSection", "Variable Type"));
	UE::MapForge::Editor::BuildVariableTypeMenu(Menu, [WeakThis = SharedThis(this).ToWeakPtr()](const FMapForgeValueType& Type)
	{
		if (const TSharedPtr<SMapForgeVariables> This = WeakThis.Pin())
		{
			This->AddVariable(Type);
		}
	});
	Menu.EndSection();
	return Menu.MakeWidget();
}

TSharedPtr<SWidget> SMapForgeVariables::MakeContextMenu()
{
	const FGuid Id = GetSelectedId();
	if (!Id.IsValid())
	{
		return nullptr;
	}
	FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	Menu.AddMenuEntry(LOCTEXT("FindUses", "Find Uses"), LOCTEXT("FindUsesTip", "Selects the nodes that use the variable."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Search"), FUIAction(FExecuteAction::CreateLambda([this, Id] { OnFindUses.ExecuteIfBound(Id); })));
	Menu.AddMenuEntry(LOCTEXT("Rename", "Rename"), FText::GetEmpty(), FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Rename"),
		FUIAction(FExecuteAction::CreateSP(this, &SMapForgeVariables::StartRename, Id)));
	Menu.AddMenuEntry(LOCTEXT("Duplicate", "Duplicate"), FText::GetEmpty(), FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Duplicate"),
		FUIAction(FExecuteAction::CreateSP(this, &SMapForgeVariables::DuplicateVariable, Id)));
	Menu.AddMenuEntry(LOCTEXT("Delete", "Delete"), FText::GetEmpty(), FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Delete"),
		FUIAction(FExecuteAction::CreateSP(this, &SMapForgeVariables::DeleteVariable, Id)));
	return Menu.MakeWidget();
}

FReply SMapForgeVariables::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	const FGuid Id = GetSelectedId();
	if (Id.IsValid() && Event.GetKey() == EKeys::Delete)
	{
		DeleteVariable(Id);
		return FReply::Handled();
	}
	if (Id.IsValid() && Event.GetKey() == EKeys::F2)
	{
		StartRename(Id);
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(Geometry, Event);
}

void SMapForgeVariables::AddVariable(const FMapForgeValueType& Type)
{
	using namespace UE::MapForge::Editor;
	if (UMapForgeGraph* Target = Graph.Get())
	{
		EditGraph(*Target, LOCTEXT("AddTransaction", "Add Variable"), [&] { PendingRename = Target->AddVariable(TEXT("NewVariable"), Type); });
		// The graph editor refreshed the panel for the edit. A panel on its own has to do it here.
		if (PendingRename.IsValid())
		{
			Refresh();
		}
	}
}

void SMapForgeVariables::StartRename(FGuid Id)
{
	PendingRename = Id;
	Refresh();
}

void SMapForgeVariables::DuplicateVariable(FGuid Id)
{
	using namespace UE::MapForge::Editor;
	using namespace UE::MapForge::Editor::VariablesPanelPrivate;
	UMapForgeGraph* Target = Graph.Get();
	const FPropertyBagPropertyDesc* Found = Target ? Target->FindVariable(Id) : nullptr;
	if (!Found)
	{
		return;
	}
	const FPropertyBagPropertyDesc Source = *Found;
	EditGraph(*Target, LOCTEXT("DuplicateTransaction", "Duplicate Variable"), [&]
	{
		const FGuid Copy = Target->AddVariable(Source.Name, FMapForgeValueType::FromVariable(Source));
		Target->SetVariableDefault(Copy, Target->GetVariableDefault(Id));
		for (const FName Key : { CategoryKey, ToolTipKey, ClampMinKey, ClampMaxKey })
		{
			Target->SetVariableMetaData(Copy, Key, Target->GetVariableMetaData(Id, Key));
		}
		Target->SetVariableExposed(Copy, Target->IsVariableExposed(Id));
		const int32 Index = Target->GetVariables().IndexOfByPredicate([&Id](const FPropertyBagPropertyDesc& D) { return D.ID == Id; });
		Target->MoveVariable(Copy, Index + 1);
		PendingRename = Copy;
	});
	if (PendingRename.IsValid())
	{
		Refresh();
	}
}

void SMapForgeVariables::DeleteVariable(FGuid Id)
{
	using namespace UE::MapForge::Editor;
	UMapForgeGraph* Target = Graph.Get();
	const FPropertyBagPropertyDesc* Variable = Target ? Target->FindVariable(Id) : nullptr;
	if (!Variable)
	{
		return;
	}
	TArray<FMapForgeVariableUse> Uses;
	Target->FindVariableUses(Id, Uses);
	if (!Uses.IsEmpty() && FMessageDialog::Open(EAppMsgType::YesNo, FText::Format(
		LOCTEXT("DeleteUsed", "{0} is used in {1} {1}|plural(one=place,other=places). Bound settings go back to their own values, and its Get nodes stop compiling.\n\nDelete it?"),
		FText::FromName(Variable->Name), Uses.Num())) != EAppReturnType::Yes)
	{
		return;
	}
	EditGraph(*Target, LOCTEXT("DeleteTransaction", "Delete Variable"), [&] { Target->RemoveVariable(Id); });
	Refresh();
}

TOptional<EItemDropZone> SMapForgeVariables::CanDrop(const FDragDropEvent& Event, EItemDropZone Zone, FItemPtr Target) const
{
	const TSharedPtr<FMapForgeVariableDragDrop> Operation = Event.GetOperationAs<FMapForgeVariableDragDrop>();
	if (!Operation || !Graph.IsValid() || !Graph->FindVariable(Operation->Variable) || Operation->Variable == Target->Id)
	{
		return TOptional<EItemDropZone>();
	}
	if (!Target->Id.IsValid())
	{
		return EItemDropZone::BelowItem; // A category: becomes its first variable.
	}
	return Zone == EItemDropZone::AboveItem ? EItemDropZone::AboveItem : EItemDropZone::BelowItem;
}

FReply SMapForgeVariables::Drop(const FDragDropEvent& Event, EItemDropZone Zone, FItemPtr Target)
{
	using namespace UE::MapForge::Editor;
	using namespace UE::MapForge::Editor::VariablesPanelPrivate;
	const TSharedPtr<FMapForgeVariableDragDrop> Operation = Event.GetOperationAs<FMapForgeVariableDragDrop>();
	UMapForgeGraph* Edited = Graph.Get();
	if (!Operation || !Edited || !Edited->FindVariable(Operation->Variable))
	{
		return FReply::Unhandled();
	}

	// Dropping on a category is dropping above its first variable.
	FGuid Anchor = Target->Id;
	bool bAbove = Zone == EItemDropZone::AboveItem;
	if (!Anchor.IsValid())
	{
		const int32 Header = Items.IndexOfByKey(Target);
		Anchor = Items.IsValidIndex(Header + 1) ? Items[Header + 1]->Id : FGuid();
		bAbove = true;
	}
	auto IndexOf = [Edited](const FGuid& Id) { return Edited->GetVariables().IndexOfByPredicate([&Id](const FPropertyBagPropertyDesc& D) { return D.ID == Id; }); };
	const int32 From = IndexOf(Operation->Variable);
	int32 To = IndexOf(Anchor);
	if (To == INDEX_NONE)
	{
		return FReply::Unhandled();
	}
	To += bAbove ? 0 : 1;
	To -= From < To ? 1 : 0; // The variable leaves its old place first.
	EditGraph(*Edited, LOCTEXT("MoveTransaction", "Move Variable"), [&]
	{
		Edited->MoveVariable(Operation->Variable, To);
		Edited->SetVariableMetaData(Operation->Variable, CategoryKey, Target->Category);
	});
	Refresh();
	return FReply::Handled();
}

#undef LOCTEXT_NAMESPACE
