#include "Rooms/MapForgeRoomKitEditor.h"

#include "DragAndDrop/AssetDragDropOp.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Graph/MapForgeNode.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "Nodes/MapForgeNodes_Rooms.h"
#include "PropertyEditorModule.h"
#include "Rooms/MapForgeRoomEditorUtil.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Rooms/SMapForgeRoomKitPreview.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "MapForgeRoomKitEditor"

namespace UE::MapForge::Editor::RoomKitEditorPrivate
{
	const FName GalleryTabId(TEXT("MapForgeRoomKitEditor_Modules"));
	const FName SocketsTabId(TEXT("MapForgeRoomKitEditor_Sockets"));
	const FName ValidationTabId(TEXT("MapForgeRoomKitEditor_Validation"));
	const FName PreviewTabId(TEXT("MapForgeRoomKitEditor_TestAssembly"));
	const FName SettingsTabId(TEXT("MapForgeRoomKitEditor_AssemblySettings"));
	const FName DetailsTabId(TEXT("MapForgeRoomKitEditor_Details"));

	const FName ColumnSize(TEXT("Size"));
	const FName ColumnSockets(TEXT("Sockets"));
	const FName ColumnModules(TEXT("Modules"));
	const FName ColumnWidth(TEXT("Width"));
	const FName ColumnWallCap(TEXT("WallCap"));
	const FName ColumnDoor(TEXT("Door"));

	FText TagsText(const FGameplayTagContainer& Tags)
	{
		TArray<FString> Names;
		for (const FGameplayTag& Tag : Tags)
		{
			Names.Add(Tag.GetTagName().ToString().Replace(TEXT("MapForge.Room."), TEXT("")));
		}
		return Names.IsEmpty() ? LOCTEXT("NoTags", "(no tags)") : FText::FromString(FString::Join(Names, TEXT(", ")));
	}

	/** Accepts Room Modules dragged from the Content Browser. */
	class SModuleDropTarget : public SCompoundWidget
	{
	public:
		DECLARE_DELEGATE_OneParam(FOnModulesDropped, TConstArrayView<UMapForgeRoomModule*>);

		SLATE_BEGIN_ARGS(SModuleDropTarget) {}
			SLATE_DEFAULT_SLOT(FArguments, Content)
			SLATE_EVENT(FOnModulesDropped, OnModulesDropped)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			OnModulesDropped = InArgs._OnModulesDropped;
			ChildSlot
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("NoBorder"))
				.BorderBackgroundColor_Lambda([this] { return bDragOver ? FLinearColor(0.2f, 0.4f, 0.8f, 0.4f) : FLinearColor::Transparent; })
				.Padding(0.f)
				[
					InArgs._Content.Widget
				]
			];
		}

		virtual void OnDragEnter(const FGeometry& Geometry, const FDragDropEvent& Event) override
		{
			bDragOver = !GetModules(Event).IsEmpty();
		}

		virtual void OnDragLeave(const FDragDropEvent& Event) override
		{
			bDragOver = false;
		}

		virtual FReply OnDragOver(const FGeometry& Geometry, const FDragDropEvent& Event) override
		{
			return GetModules(Event).IsEmpty() ? FReply::Unhandled() : FReply::Handled();
		}

		virtual FReply OnDrop(const FGeometry& Geometry, const FDragDropEvent& Event) override
		{
			bDragOver = false;
			const TArray<UMapForgeRoomModule*> Modules = GetModules(Event);
			if (Modules.IsEmpty())
			{
				return FReply::Unhandled();
			}
			OnModulesDropped.ExecuteIfBound(Modules);
			return FReply::Handled();
		}

	private:
		static TArray<UMapForgeRoomModule*> GetModules(const FDragDropEvent& Event)
		{
			TArray<UMapForgeRoomModule*> Modules;
			if (const TSharedPtr<FAssetDragDropOp> Op = Event.GetOperationAs<FAssetDragDropOp>())
			{
				for (const FAssetData& Asset : Op->GetAssets())
				{
					if (Asset.IsInstanceOf(UMapForgeRoomModule::StaticClass()))
					{
						if (UMapForgeRoomModule* Module = Cast<UMapForgeRoomModule>(Asset.GetAsset()))
						{
							Modules.Add(Module);
						}
					}
				}
			}
			return Modules;
		}

		FOnModulesDropped OnModulesDropped;
		bool bDragOver = false;
	};

	/** A row of the socket summary. */
	class SSizeRow : public SMultiColumnTableRow<TSharedPtr<FMapForgeRoomKitEditor::FSizeRow>>
	{
	public:
		DECLARE_DELEGATE_OneParam(FOnAddCap, const FGameplayTag&);

		SLATE_BEGIN_ARGS(SSizeRow) {}
			SLATE_EVENT(FOnAddCap, OnAddCap)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, const TSharedRef<STableViewBase>& Owner, TSharedPtr<FMapForgeRoomKitEditor::FSizeRow> InRow)
		{
			Row = InRow;
			OnAddCap = InArgs._OnAddCap;
			SMultiColumnTableRow::Construct(FSuperRowType::FArguments().Padding(FMargin(4.f, 2.f)), Owner);
		}

		virtual TSharedRef<SWidget> GenerateWidgetForColumn(const FName& Column) override
		{
			const FMapForgeRoomKitEditor::FSizeRow& R = *Row;
			const FLinearColor Missing(1.f, 0.35f, 0.25f);
			if (Column == ColumnSize)
			{
				return SNew(STextBlock)
					.Text(R.Size.IsValid() ? FText::FromName(R.Size.GetTagName()) : LOCTEXT("NoSize", "(no size tag)"))
					.ColorAndOpacity(UE::MapForge::Editor::RoomUtil::SocketSizeColor(R.Size));
			}
			if (Column == ColumnSockets)
			{
				return SNew(STextBlock).Text(FText::AsNumber(R.Sockets));
			}
			if (Column == ColumnModules)
			{
				return SNew(STextBlock).Text(FText::AsNumber(R.Modules));
			}
			if (Column == ColumnWidth)
			{
				if (R.Sockets == 0)
				{
					return SNew(STextBlock).Text(LOCTEXT("Unused", "unused"));
				}
				const FText Text = FMath::IsNearlyEqual(R.MinWidth, R.MaxWidth)
					? FText::Format(LOCTEXT("WidthOne", "{0} cm"), FText::AsNumber(FMath::RoundToInt(R.MinWidth)))
					: FText::Format(LOCTEXT("WidthRange", "{0} - {1} cm (mixed)"), FText::AsNumber(FMath::RoundToInt(R.MinWidth)), FText::AsNumber(FMath::RoundToInt(R.MaxWidth)));
				return SNew(STextBlock).Text(Text)
					.ToolTipText(LOCTEXT("MixedTip", "Sockets of one size should share a width: connected doorways meet, and one cap fills them all."));
			}
			if (Column == ColumnWallCap)
			{
				if (R.CapIndex == INDEX_NONE && R.Size.IsValid())
				{
					const FGameplayTag Size = R.Size;
					return SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(STextBlock).Text(LOCTEXT("NoCapEntry", "missing")).ColorAndOpacity(Missing)
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f, 0.f, 0.f)
						[
							SNew(SButton)
							.Text(LOCTEXT("AddCap", "Add Cap Entry"))
							.ToolTipText(LOCTEXT("AddCapTip", "Add a Caps entry for this size; then set its Wall Cap (and Door) in the details."))
							.OnClicked_Lambda([this, Size] { OnAddCap.ExecuteIfBound(Size); return FReply::Handled(); })
						];
				}
				return SNew(STextBlock)
					.Text(R.bWallCap ? LOCTEXT("Set", "set") : LOCTEXT("NotSet", "not set"))
					.ColorAndOpacity(R.bWallCap ? FSlateColor::UseForeground() : FSlateColor(Missing));
			}
			if (Column == ColumnDoor)
			{
				return SNew(STextBlock).Text(R.bDoor ? LOCTEXT("Set", "set") : LOCTEXT("None", "none"));
			}
			return SNullWidget::NullWidget;
		}

	private:
		TSharedPtr<FMapForgeRoomKitEditor::FSizeRow> Row;
		FOnAddCap OnAddCap;
	};
}

void FMapForgeRoomKitEditor::OpenEditor(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeRoomKit* InKit)
{
	const TSharedRef<FMapForgeRoomKitEditor> Editor = MakeShared<FMapForgeRoomKitEditor>();
	Editor->Init(Mode, Host, InKit);
}

FMapForgeRoomKitEditor::~FMapForgeRoomKitEditor()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);
}

void FMapForgeRoomKitEditor::Init(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeRoomKit* InKit)
{
	using namespace UE::MapForge::Editor::RoomKitEditorPrivate;
	Kit = InKit;

	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	FDetailsViewArgs Args;
	Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	Details = PropertyEditor.CreateDetailView(Args);
	Details->SetObject(InKit);

	Preview = SNew(SMapForgeRoomKitPreview, InKit);
	IssueList = SNew(SMapForgeRoomIssueList).OnIssueClicked(SMapForgeRoomIssueList::FOnIssueClicked::CreateSP(this, &FMapForgeRoomKitEditor::OnIssueClicked));

	// Assembly settings: the test graph's nodes, without the node bookkeeping and the kit (always this one).
	const FIsPropertyVisible NodeSettingsOnly = FIsPropertyVisible::CreateLambda([](const FPropertyAndParent& PropertyAndParent)
	{
		const FProperty* Top = PropertyAndParent.ParentProperties.IsEmpty() ? &PropertyAndParent.Property : PropertyAndParent.ParentProperties.Last();
		return Top->GetOwnerClass() != UMapForgeNode::StaticClass() && Top->GetFName() != GET_MEMBER_NAME_CHECKED(UMapForgeNode_PlaceRoomModules, Kit);
	});
	FDetailsViewArgs SettingsArgs;
	SettingsArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	SettingsArgs.bAllowSearch = false;
	GrammarDetails = PropertyEditor.CreateDetailView(SettingsArgs);
	GrammarDetails->SetIsPropertyVisibleDelegate(NodeSettingsOnly);
	GrammarDetails->SetObject(Preview->GetGrammar());
	PlacementDetails = PropertyEditor.CreateDetailView(SettingsArgs);
	PlacementDetails->SetIsPropertyVisibleDelegate(NodeSettingsOnly);
	PlacementDetails->SetObject(Preview->GetPlacement());

	PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &FMapForgeRoomKitEditor::OnObjectPropertyChanged);
	Refresh(/*bAssemble*/ false); // The preview assembled when it was made.

	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("Standalone_MapForgeRoomKitEditor_Layout_v1")
		->AddArea
		(
			FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)->SetSizeCoefficient(0.7f)
				->Split
				(
					FTabManager::NewStack()->SetSizeCoefficient(0.65f)
					->AddTab(GalleryTabId, ETabState::OpenedTab)
					->AddTab(PreviewTabId, ETabState::OpenedTab)
					->SetForegroundTab(GalleryTabId)
				)
				->Split
				(
					FTabManager::NewStack()->SetSizeCoefficient(0.35f)
					->AddTab(ValidationTabId, ETabState::OpenedTab)
					->AddTab(SocketsTabId, ETabState::OpenedTab)
					->SetForegroundTab(ValidationTabId)
				)
			)
			->Split
			(
				FTabManager::NewStack()->SetSizeCoefficient(0.3f)
				->AddTab(DetailsTabId, ETabState::OpenedTab)
				->AddTab(SettingsTabId, ETabState::OpenedTab)
				->SetForegroundTab(DetailsTabId)
			)
		);
	InitAssetEditor(Mode, Host, TEXT("MapForgeRoomKitEditorApp"), Layout, /*bCreateDefaultStandaloneMenu*/ true, /*bCreateDefaultToolbar*/ true, InKit);
}

FText FMapForgeRoomKitEditor::GetBaseToolkitName() const
{
	return LOCTEXT("ToolkitName", "Room Kit");
}

void FMapForgeRoomKitEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	using namespace UE::MapForge::Editor::RoomKitEditorPrivate;
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu", "Room Kit"));
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	auto Register = [&](const FName& Id, const FText& Label, TFunction<TSharedRef<SWidget>()> Make)
	{
		InTabManager->RegisterTabSpawner(Id, FOnSpawnTab::CreateLambda([Label, Make](const FSpawnTabArgs&)
		{
			return SNew(SDockTab).Label(Label)[Make()];
		})).SetDisplayName(Label).SetGroup(WorkspaceMenuCategory.ToSharedRef());
	};
	Register(GalleryTabId, LOCTEXT("GalleryTab", "Modules"), [this] { return MakeGalleryTab(); });
	Register(PreviewTabId, LOCTEXT("PreviewTab", "Test Assembly"), [this] { return StaticCastSharedRef<SWidget>(Preview.ToSharedRef()); });
	Register(ValidationTabId, LOCTEXT("ValidationTab", "Validation"), [this] { return StaticCastSharedRef<SWidget>(IssueList.ToSharedRef()); });
	Register(SocketsTabId, LOCTEXT("SocketsTab", "Sockets and Caps"), [this] { return MakeSocketsTab(); });
	Register(DetailsTabId, LOCTEXT("DetailsTab", "Details"), [this] { return StaticCastSharedRef<SWidget>(Details.ToSharedRef()); });
	Register(SettingsTabId, LOCTEXT("SettingsTab", "Assembly Settings"), [this] { return MakeSettingsTab(); });
}

void FMapForgeRoomKitEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	using namespace UE::MapForge::Editor::RoomKitEditorPrivate;
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
	for (const FName& Id : { GalleryTabId, PreviewTabId, ValidationTabId, SocketsTabId, DetailsTabId, SettingsTabId })
	{
		InTabManager->UnregisterTabSpawner(Id);
	}
}

bool FMapForgeRoomKitEditor::IsKitModule(const UObject* Object) const
{
	const UMapForgeRoomKit* K = Kit.Get();
	return K && Object && Object->IsA<UMapForgeRoomModule>() && K->Modules.Contains(static_cast<const UMapForgeRoomModule*>(Object));
}

void FMapForgeRoomKitEditor::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	if (!Object || bEditing)
	{
		return;
	}
	const bool bInteractive = Event.ChangeType == EPropertyChangeType::Interactive;
	if (Object == Kit.Get() || IsKitModule(Object))
	{
		Refresh(/*bAssemble*/ !bInteractive);
	}
	else if (Preview && (Object == Preview->GetGrammar() || Object == Preview->GetPlacement()) && !bInteractive && Preview->bAutoAssemble)
	{
		Preview->Assemble();
	}
}

void FMapForgeRoomKitEditor::PostUndo(bool bSuccess)
{
	Refresh(/*bAssemble*/ true);
	if (Details)
	{
		Details->ForceRefresh();
	}
}

void FMapForgeRoomKitEditor::Refresh(bool bAssemble)
{
	const UMapForgeRoomKit* K = Kit.Get();
	if (!K)
	{
		return;
	}
	TArray<FMapForgeRoomIssue> Issues;
	K->CollectIssues(Issues);
	if (IssueList)
	{
		IssueList->SetIssues(Issues);
	}

	// Gallery.
	ModuleItems.Reset();
	for (int32 I = 0; I < K->Modules.Num(); ++I)
	{
		TSharedPtr<FModuleItem> Item = MakeShared<FModuleItem>();
		Item->Index = I;
		Item->Module = K->Modules[I].Get();
		for (const FMapForgeRoomIssue& Issue : Issues)
		{
			if (Issue.Module == I)
			{
				++(Issue.bError ? Item->Errors : Item->Warnings);
			}
		}
		ModuleItems.Add(Item);
	}
	if (Gallery)
	{
		Gallery->RebuildList();
	}

	// Socket sizes: used by the modules, then those only the caps name.
	SizeRows.Reset();
	auto FindRow = [this](const FGameplayTag& Size) -> FSizeRow&
	{
		for (const TSharedPtr<FSizeRow>& Row : SizeRows)
		{
			if (Row->Size == Size)
			{
				return *Row;
			}
		}
		TSharedPtr<FSizeRow> Row = MakeShared<FSizeRow>();
		Row->Size = Size;
		SizeRows.Add(Row);
		return *Row;
	};
	for (const UMapForgeRoomModule* Module : K->Modules)
	{
		if (!Module)
		{
			continue;
		}
		TSet<FGameplayTag> Counted;
		for (const FMapForgeRoomSocket& Socket : Module->Sockets)
		{
			FSizeRow& Row = FindRow(Socket.SizeTag);
			Row.MinWidth = Row.Sockets == 0 ? Socket.Width : FMath::Min(Row.MinWidth, Socket.Width);
			Row.MaxWidth = Row.Sockets == 0 ? Socket.Width : FMath::Max(Row.MaxWidth, Socket.Width);
			++Row.Sockets;
			if (!Counted.Contains(Socket.SizeTag))
			{
				Counted.Add(Socket.SizeTag);
				++Row.Modules;
			}
		}
	}
	for (int32 C = 0; C < K->Caps.Num(); ++C)
	{
		FSizeRow& Row = FindRow(K->Caps[C].SizeTag);
		if (Row.CapIndex == INDEX_NONE)
		{
			Row.CapIndex = C;
			Row.bWallCap = !K->Caps[C].WallCap.IsNull();
			Row.bDoor = !K->Caps[C].Door.IsNull();
		}
	}
	if (SizeList)
	{
		SizeList->RebuildList();
	}

	if (bAssemble && Preview && Preview->bAutoAssemble)
	{
		Preview->Assemble();
	}
}

// Gallery

TSharedRef<SWidget> FMapForgeRoomKitEditor::MakeGalleryTab()
{
	using namespace UE::MapForge::Editor::RoomKitEditorPrivate;
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(6.f, 4.f)
		[
			SNew(STextBlock)
			.Text_Lambda([this]
			{
				const UMapForgeRoomKit* K = Kit.Get();
				return FText::Format(LOCTEXT("GalleryHeader", "{0} modules. Drop Room Modules here from the Content Browser to add them; double-click one to edit it."),
					K ? K->Modules.Num() : 0);
			})
		]
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SNew(SModuleDropTarget)
			.OnModulesDropped_Lambda([this](TConstArrayView<UMapForgeRoomModule*> Modules) { AddModules(Modules); })
			[
				SAssignNew(Gallery, STileView<TSharedPtr<FModuleItem>>)
				.ListItemsSource(&ModuleItems)
				.ItemWidth(184.f)
				.ItemHeight(236.f)
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateTile(this, &FMapForgeRoomKitEditor::MakeModuleTile)
				.OnContextMenuOpening(this, &FMapForgeRoomKitEditor::MakeGalleryContextMenu)
				.OnMouseButtonDoubleClick_Lambda([](TSharedPtr<FModuleItem> Item)
				{
					if (Item && Item->Module.IsValid())
					{
						UE::MapForge::Editor::RoomUtil::OpenAsset(Item->Module.Get());
					}
				})
			]
		];
}

TSharedRef<ITableRow> FMapForgeRoomKitEditor::MakeModuleTile(TSharedPtr<FModuleItem> Item, const TSharedRef<STableViewBase>& Owner)
{
	using namespace UE::MapForge::Editor::RoomKitEditorPrivate;
	const UMapForgeRoomModule* Module = Item->Module.Get();
	TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
	if (!Module)
	{
		Box->AddSlot().FillHeight(1.f).HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(STextBlock).Text(FText::Format(LOCTEXT("EmptyEntry", "Entry {0} is empty"), Item->Index)).ColorAndOpacity(FLinearColor(1.f, 0.35f, 0.25f))
		];
	}
	else
	{
		Box->AddSlot().AutoHeight().HAlign(HAlign_Center)
		[
			SNew(SBox).WidthOverride(164.f).HeightOverride(128.f)
			[
				SNew(SBorder)
				.BorderImage(FAppStyle::GetBrush("ToolPanel.DarkGroupBorder"))
				.Padding(0.f)
				[
					SNew(SMapForgeFootprintThumbnail, Module)
				]
			]
		];
		Box->AddSlot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
		[
			SNew(STextBlock).Text(FText::FromString(Module->GetName())).Font(FAppStyle::GetFontStyle("BoldFont"))
		];
		Box->AddSlot().AutoHeight()
		[
			SNew(STextBlock).Text(TagsText(Module->Tags)).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())
		];
		Box->AddSlot().AutoHeight()
		[
			SNew(STextBlock).Text(FText::Format(LOCTEXT("TileStats", "{0} sockets, {1} markers, weight {2}{3}"),
				Module->Sockets.Num(), Module->Markers.Num(), FText::AsNumber(Module->Weight),
				Module->MaxCount > 0 ? FText::Format(LOCTEXT("TileMax", ", max {0}"), Module->MaxCount) : FText::GetEmpty()))
		];
	}
	if (Item->Errors > 0 || Item->Warnings > 0)
	{
		Box->AddSlot().AutoHeight()
		[
			SNew(STextBlock)
			.Text(FText::Format(LOCTEXT("TileIssues", "{0} errors, {1} warnings"), Item->Errors, Item->Warnings))
			.ColorAndOpacity(Item->Errors > 0 ? FLinearColor(1.f, 0.3f, 0.2f) : FLinearColor(1.f, 0.65f, 0.2f))
		];
	}
	return SNew(STableRow<TSharedPtr<FModuleItem>>, Owner)
	.Padding(4.f)
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder"))
		.Padding(6.f)
		[
			Box
		]
	];
}

TSharedPtr<SWidget> FMapForgeRoomKitEditor::MakeGalleryContextMenu()
{
	const TArray<TSharedPtr<FModuleItem>> Selected = Gallery ? Gallery->GetSelectedItems() : TArray<TSharedPtr<FModuleItem>>();
	if (Selected.IsEmpty() || !Selected[0])
	{
		return nullptr;
	}
	const TSharedPtr<FModuleItem> Item = Selected[0];
	FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	Menu.AddMenuEntry(LOCTEXT("OpenModule", "Open"), LOCTEXT("OpenModuleTip", "Open the module's editor."), FSlateIcon(),
		FUIAction(FExecuteAction::CreateLambda([Item] { UE::MapForge::Editor::RoomUtil::OpenAsset(Item->Module.Get()); }),
			FCanExecuteAction::CreateLambda([Item] { return Item->Module.IsValid(); })));
	Menu.AddMenuEntry(LOCTEXT("RemoveModule", "Remove from Kit"), LOCTEXT("RemoveModuleTip", "Remove this entry from the kit (the module asset stays)."),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.Delete"),
		FUIAction(FExecuteAction::CreateLambda([this, Index = Item->Index] { RemoveModuleEntry(Index); })));
	return Menu.MakeWidget();
}

void FMapForgeRoomKitEditor::AddModules(TConstArrayView<UMapForgeRoomModule*> NewModules)
{
	UMapForgeRoomKit* K = Kit.Get();
	if (!K)
	{
		return;
	}
	{
		TGuardValue<bool> Guard(bEditing, true);
		const FScopedTransaction Transaction(LOCTEXT("AddModules", "Add Modules to Kit"));
		K->Modify();
		for (UMapForgeRoomModule* Module : NewModules)
		{
			if (Module && !K->Modules.Contains(Module))
			{
				K->Modules.Add(Module);
			}
		}
		K->PostEditChange();
	}
	Refresh(/*bAssemble*/ true);
	Details->ForceRefresh();
}

void FMapForgeRoomKitEditor::RemoveModuleEntry(int32 Index)
{
	UMapForgeRoomKit* K = Kit.Get();
	if (!K || !K->Modules.IsValidIndex(Index))
	{
		return;
	}
	{
		TGuardValue<bool> Guard(bEditing, true);
		const FScopedTransaction Transaction(LOCTEXT("RemoveModule", "Remove Module from Kit"));
		K->Modify();
		K->Modules.RemoveAt(Index);
		K->PostEditChange();
	}
	Refresh(/*bAssemble*/ true);
	Details->ForceRefresh();
}

// Sockets and caps

TSharedRef<SWidget> FMapForgeRoomKitEditor::MakeSocketsTab()
{
	using namespace UE::MapForge::Editor::RoomKitEditorPrivate;
	return SAssignNew(SizeList, SListView<TSharedPtr<FSizeRow>>)
		.ListItemsSource(&SizeRows)
		.SelectionMode(ESelectionMode::None)
		.OnGenerateRow_Lambda([this](TSharedPtr<FSizeRow> Row, const TSharedRef<STableViewBase>& Owner) -> TSharedRef<ITableRow>
		{
			return SNew(SSizeRow, Owner, Row).OnAddCap(SSizeRow::FOnAddCap::CreateSP(this, &FMapForgeRoomKitEditor::AddCapEntry));
		})
		.HeaderRow
		(
			SNew(SHeaderRow)
			+ SHeaderRow::Column(ColumnSize).DefaultLabel(LOCTEXT("ColSize", "Socket Size")).FillWidth(0.3f)
			+ SHeaderRow::Column(ColumnSockets).DefaultLabel(LOCTEXT("ColSockets", "Sockets")).FillWidth(0.1f)
			+ SHeaderRow::Column(ColumnModules).DefaultLabel(LOCTEXT("ColModules", "Modules")).FillWidth(0.1f)
			+ SHeaderRow::Column(ColumnWidth).DefaultLabel(LOCTEXT("ColWidth", "Width")).FillWidth(0.18f)
			+ SHeaderRow::Column(ColumnWallCap).DefaultLabel(LOCTEXT("ColWallCap", "Wall Cap")).FillWidth(0.22f)
			+ SHeaderRow::Column(ColumnDoor).DefaultLabel(LOCTEXT("ColDoor", "Door")).FillWidth(0.1f)
		);
}

void FMapForgeRoomKitEditor::AddCapEntry(const FGameplayTag& Size)
{
	UMapForgeRoomKit* K = Kit.Get();
	if (!K || K->FindCap(Size))
	{
		return;
	}
	{
		TGuardValue<bool> Guard(bEditing, true);
		const FScopedTransaction Transaction(LOCTEXT("AddCapEntry", "Add Cap Entry"));
		K->Modify();
		K->Caps.AddDefaulted_GetRef().SizeTag = Size;
		K->PostEditChange();
	}
	Refresh(/*bAssemble*/ false);
	Details->ForceRefresh();
}

// Settings and validation

TSharedRef<SWidget> FMapForgeRoomKitEditor::MakeSettingsTab()
{
	auto Header = [](const FText& Text)
	{
		return SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("DetailsView.CategoryTop"))
			.Padding(FMargin(6.f, 4.f))
			[
				SNew(STextBlock).Text(Text).Font(FAppStyle::GetFontStyle("BoldFont"))
			];
	};
	return SNew(SScrollBox)
		+ SScrollBox::Slot().Padding(4.f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text(LOCTEXT("SettingsHelp", "The Test Assembly runs these Room Grammar and Place Room Modules settings on this kit. They are not saved."))
		]
		+ SScrollBox::Slot()[Header(LOCTEXT("GrammarHeader", "Room Grammar"))]
		+ SScrollBox::Slot()[GrammarDetails.ToSharedRef()]
		+ SScrollBox::Slot()[Header(LOCTEXT("PlacementHeader", "Place Room Modules"))]
		+ SScrollBox::Slot()[PlacementDetails.ToSharedRef()];
}

void FMapForgeRoomKitEditor::OnIssueClicked(const FMapForgeRoomIssue& Issue)
{
	const UMapForgeRoomKit* K = Kit.Get();
	if (!K)
	{
		return;
	}
	if (K->Modules.IsValidIndex(Issue.Module))
	{
		if (UMapForgeRoomModule* Module = K->Modules[Issue.Module])
		{
			UE::MapForge::Editor::RoomUtil::OpenAsset(Module);
			return;
		}
	}
	if (Issue.Subject == FMapForgeRoomIssue::ESubject::Cap)
	{
		// Bring the summary forward: it adds missing cap entries.
		GetTabManager()->TryInvokeTab(UE::MapForge::Editor::RoomKitEditorPrivate::SocketsTabId);
	}
}

#undef LOCTEXT_NAMESPACE
