#include "World/MapForgeWorldEditor.h"

#include "Framework/Docking/TabManager.h"
#include "Framework/Notifications/NotificationManager.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "ScopedTransaction.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Styling/AppStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "World/MapForgeWorldAsset.h"
#include "World/MapForgeWorldDetails.h"
#include "World/MapForgeWorldSelection.h"
#include "World/SMapForgeWorldView.h"

#define LOCTEXT_NAMESPACE "MapForgeWorldEditor"

namespace UE::MapForge::Editor::WorldPrivate
{
	const FName NetworkTabId(TEXT("MapForgeWorldEditor_Network"));
	const FName SelectionTabId(TEXT("MapForgeWorldEditor_Selection"));
	const FName DetailsTabId(TEXT("MapForgeWorldEditor_Details"));
}

void FMapForgeWorldEditor::OpenEditor(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeWorldAsset* InAsset)
{
	const TSharedRef<FMapForgeWorldEditor> Editor = MakeShared<FMapForgeWorldEditor>();
	Editor->Init(Mode, Host, InAsset);
}

FMapForgeWorldEditor::~FMapForgeWorldEditor()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);
}

void FMapForgeWorldEditor::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(Selection);
}

void FMapForgeWorldEditor::Init(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeWorldAsset* InAsset)
{
	using namespace UE::MapForge::Editor::WorldPrivate;
	Asset = InAsset;
	Selection = NewObject<UMapForgeWorldSelection>(GetTransientPackage(), NAME_None, RF_Transient);

	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	FDetailsViewArgs Args;
	Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	Details = PropertyEditor.CreateDetailView(Args);
	const FName ParameterStruct = FMapForgeParameter::StaticStruct()->GetFName();
	auto MakeParameterCustomization = FOnGetPropertyTypeCustomizationInstance::CreateLambda([]
	{
		return MakeShared<UE::MapForge::Editor::FParameterOverrideCustomization>();
	});
	Details->RegisterInstancedCustomPropertyTypeLayout(ParameterStruct, MakeParameterCustomization);
	Details->SetObject(InAsset);

	FDetailsViewArgs SelectionArgs;
	SelectionArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	SelectionArgs.bAllowSearch = false;
	SelectionDetails = PropertyEditor.CreateDetailView(SelectionArgs);
	SelectionDetails->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateSP(this, &FMapForgeWorldEditor::IsSelectionPropertyVisible));
	const TWeakObjectPtr<UMapForgeWorldAsset> WeakAsset = InAsset;
	SelectionDetails->RegisterInstancedCustomPropertyLayout(UMapForgeWorldSelection::StaticClass(), FOnGetDetailCustomizationInstance::CreateLambda([WeakAsset]
	{
		return MakeShared<UE::MapForge::Editor::FWorldSelectionDetails>(WeakAsset);
	}));
	SelectionDetails->RegisterInstancedCustomPropertyTypeLayout(FMapForgeSideAreaRule::StaticStruct()->GetFName(), FOnGetPropertyTypeCustomizationInstance::CreateLambda([]
	{
		return MakeShared<UE::MapForge::Editor::FSideAreaRuleCustomization>();
	}));
	SelectionDetails->RegisterInstancedCustomPropertyTypeLayout(ParameterStruct, MakeParameterCustomization);
	SelectionDetails->SetObject(Selection);

	View = SNew(SMapForgeWorldView, InAsset)
		.OnSelectionChanged(SMapForgeWorldView::FOnSelectionChanged::CreateSP(this, &FMapForgeWorldEditor::OnSelectionChanged));
	PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &FMapForgeWorldEditor::OnObjectPropertyChanged);

	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("Standalone_MapForgeWorldEditor_Layout_v2")
		->AddArea
		(
			FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal)
			->Split(FTabManager::NewStack()->SetSizeCoefficient(0.68f)->AddTab(NetworkTabId, ETabState::OpenedTab))
			->Split
			(
				FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)->SetSizeCoefficient(0.32f)
				->Split(FTabManager::NewStack()->SetSizeCoefficient(0.6f)->AddTab(SelectionTabId, ETabState::OpenedTab))
				->Split(FTabManager::NewStack()->SetSizeCoefficient(0.4f)->AddTab(DetailsTabId, ETabState::OpenedTab))
			)
		);
	InitAssetEditor(Mode, Host, TEXT("MapForgeWorldEditorApp"), Layout, /*bCreateDefaultStandaloneMenu*/ true, /*bCreateDefaultToolbar*/ true, InAsset);
	ExtendToolbar();
	RegenerateMenusAndToolbars();
}

void FMapForgeWorldEditor::ExtendToolbar()
{
	TSharedPtr<FExtender> Extender = MakeShared<FExtender>();
	Extender->AddToolBarExtension(TEXT("Asset"), EExtensionHook::After, GetToolkitCommands(),
		FToolBarExtensionDelegate::CreateLambda([this](FToolBarBuilder& Builder)
		{
			const FName Style = FAppStyle::GetAppStyleSetName();
			Builder.BeginSection(TEXT("MapForgeWorldSeed"));
			Builder.AddWidget(SNew(SBox).VAlign(VAlign_Center).Padding(FMargin(4.f, 0.f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
					[
						SNew(STextBlock).Text(LOCTEXT("WorldSeed", "World Seed"))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SBox).MinDesiredWidth(90.f)
						[
							SNew(SSpinBox<int32>)
							.ToolTipText(LOCTEXT("WorldSeedTip", "The seed a session would roll: side areas and every map's instance seed come from it."))
							.Value_Lambda([this] { return View ? View->GetWorldSeed() : 0; })
							// Rolling is cheap (no layout is generated): follow slider drags live.
							.OnValueChanged_Lambda([this](int32 Value) { if (View) { View->SetWorldSeed(Value); } })
							.OnValueCommitted_Lambda([this](int32 Value, ETextCommit::Type) { if (View) { View->SetWorldSeed(Value); } })
						]
					]
				]);
			Builder.AddToolBarButton(FUIAction(FExecuteAction::CreateLambda([this]
				{
					if (View)
					{
						View->SetWorldSeed(FMath::RandRange(1, 999999));
					}
				})),
				NAME_None, LOCTEXT("Reroll", "Reroll"), LOCTEXT("RerollTip", "Roll a random world seed."), FSlateIcon(Style, "Icons.Refresh"));
			Builder.AddToolBarButton(FUIAction(
					FExecuteAction::CreateLambda([this] { if (View) { View->SetShowRolled(!View->IsShowingRolled()); } }),
					FCanExecuteAction(),
					FGetActionCheckState::CreateLambda([this] { return View && View->IsShowingRolled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })),
				NAME_None, LOCTEXT("ShowRolled", "Side Areas"), LOCTEXT("ShowRolledTip", "Show the side areas this world seed rolls under their pools."),
				FSlateIcon(Style, "Icons.Visible"), EUserInterfaceActionType::ToggleButton);
			Builder.EndSection();

			Builder.BeginSection(TEXT("MapForgeWorldView"));
			Builder.AddToolBarButton(FUIAction(FExecuteAction::CreateLambda([this] { if (View) { View->ZoomToFit(); } })),
				NAME_None, LOCTEXT("ZoomToFit", "Zoom to Fit"), LOCTEXT("ZoomToFitTip", "Frame the selected maps, or every map (F)."), FSlateIcon(Style, "Icons.Fullscreen"));
			Builder.AddToolBarButton(FUIAction(FExecuteAction::CreateLambda([this] { if (View) { View->AutoArrange(); } })),
				NAME_None, LOCTEXT("AutoArrange", "Auto Arrange"), LOCTEXT("AutoArrangeTip", "Place the maps in columns by link distance from the start map (undoable)."),
				FSlateIcon(Style, "Icons.Layout"));
			Builder.AddToolBarButton(FUIAction(
					FExecuteAction::CreateLambda([this] { if (View) { View->SetSnapping(!View->IsSnapping()); } }),
					FCanExecuteAction(),
					FGetActionCheckState::CreateLambda([this] { return View && View->IsSnapping() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })),
				NAME_None, LOCTEXT("Snap", "Snap"), LOCTEXT("SnapTip", "Snap dragged maps to the grid."),
				FSlateIcon(Style, "EditorViewport.LocationGridSnap"), EUserInterfaceActionType::ToggleButton);
			Builder.EndSection();

			Builder.BeginSection(TEXT("MapForgeWorldProblems"));
			Builder.AddToolBarButton(FUIAction(
					FExecuteAction::CreateLambda([this] { if (View) { View->FocusNextProblem(); } }),
					FCanExecuteAction::CreateLambda([this] { return View && View->GetNumErrors() + View->GetNumWarnings() > 0; })),
				NAME_None,
				TAttribute<FText>::CreateLambda([this]
				{
					const int32 Errors = View ? View->GetNumErrors() : 0;
					const int32 Warnings = View ? View->GetNumWarnings() : 0;
					if (Errors + Warnings == 0)
					{
						return LOCTEXT("NoProblems", "No Problems");
					}
					return Errors > 0 && Warnings > 0 ? FText::Format(LOCTEXT("ErrorsWarnings", "{0} Errors, {1} Warnings"), Errors, Warnings)
						: Errors > 0 ? FText::Format(LOCTEXT("Errors", "{0} Errors"), Errors) : FText::Format(LOCTEXT("Warnings", "{0} Warnings"), Warnings);
				}),
				LOCTEXT("ProblemsTip", "Select and frame the next map with a validation error or warning."),
				TAttribute<FSlateIcon>::CreateLambda([this, Style]
				{
					const int32 Errors = View ? View->GetNumErrors() : 0;
					const int32 Warnings = View ? View->GetNumWarnings() : 0;
					return FSlateIcon(Style, Errors > 0 ? "Kismet.Status.Error" : Warnings > 0 ? "Kismet.Status.Warning" : "Kismet.Status.Good");
				}));
			Builder.AddWidget(SNew(SBox).VAlign(VAlign_Center).Padding(FMargin(6.f, 0.f))
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Help"))
					.ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.ToolTipText(LOCTEXT("ControlsTip",
						"Right-click: add maps (background), map and link actions.\n"
						"Drag a map to move it; drag between portal pins to link them.\n"
						"Click selects, Ctrl+click adds or removes, drag on the background box-selects; Ctrl+A selects all.\n"
						"Delete removes the selection. Double-click previews a map with its seed.\n"
						"Wheel zooms, right- or middle-drag pans, F frames the selection, Home frames everything."))
				]);
			Builder.EndSection();
		}));
	AddToolbarExtender(Extender);
}

bool FMapForgeWorldEditor::IsSelectionPropertyVisible(const FPropertyAndParent& PropertyAndParent) const
{
	if (!Selection)
	{
		return false;
	}
	// The top-level property decides (nested properties follow their parent).
	const FProperty* Top = PropertyAndParent.ParentProperties.IsEmpty() ? &PropertyAndParent.Property : PropertyAndParent.ParentProperties.Last();
	const FName Name = Top->GetFName();
	switch (Selection->Kind)
	{
	case EMapForgeWorldSelectionKind::Node:
		return Name == GET_MEMBER_NAME_CHECKED(UMapForgeWorldSelection, Node) || Name == GET_MEMBER_NAME_CHECKED(UMapForgeWorldSelection, PortalSlots)
			|| Name == GET_MEMBER_NAME_CHECKED(UMapForgeWorldSelection, SideAreaRules) || Name == GET_MEMBER_NAME_CHECKED(UMapForgeWorldSelection, Problems);
	case EMapForgeWorldSelectionKind::Link:
		return Name == GET_MEMBER_NAME_CHECKED(UMapForgeWorldSelection, Link) || Name == GET_MEMBER_NAME_CHECKED(UMapForgeWorldSelection, Problems);
	default:
		return false;
	}
}

void FMapForgeWorldEditor::OnSelectionChanged(FName Node, int32 LinkIndex)
{
	ReloadSelection();
}

void FMapForgeWorldEditor::ReloadSelection()
{
	const UMapForgeWorldAsset* World = Asset.Get();
	if (!World || !Selection || !View)
	{
		return;
	}
	if (!View->GetSelectedNode().IsNone())
	{
		Selection->LoadNode(*World, View->GetSelectedNode());
	}
	else if (View->GetSelectedLink() != INDEX_NONE)
	{
		Selection->LoadLink(*World, View->GetSelectedLink());
	}
	else
	{
		Selection->Clear();
	}
	if (SelectionDetails)
	{
		SelectionDetails->ForceRefresh();
	}
}

void FMapForgeWorldEditor::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	UMapForgeWorldAsset* World = Asset.Get();
	if (!Object || !World || !View)
	{
		return;
	}
	if (Object == Selection)
	{
		// Slider drags send interactive changes: write once the value is committed.
		if (Event.ChangeType == EPropertyChangeType::Interactive || bApplyingSelection)
		{
			return;
		}
		TGuardValue<bool> Guard(bApplyingSelection, true);
		FString Error;
		{
			const FScopedTransaction Transaction(LOCTEXT("EditSelection", "Edit Map Network"));
			World->Modify();
			if (!Selection->Apply(*World, Error))
			{
				FNotificationInfo Info(FText::FromString(Error));
				Info.ExpireDuration = 5.f;
				FSlateNotificationManager::Get().AddNotification(Info);
			}
			World->PostEditChange();
		}
		// A rename keeps the map selected under its new id.
		if (Selection->Kind == EMapForgeWorldSelectionKind::Node && View->GetSelectedNode() != Selection->GetLoadedNodeId())
		{
			View->SelectNode(Selection->GetLoadedNodeId());
		}
		View->Refresh();
		Selection->RefreshInfo(*World);
		return;
	}
	if (Object == World && !bApplyingSelection)
	{
		View->Refresh();
		ReloadSelection();
	}
}

void FMapForgeWorldEditor::PostUndo(bool bSuccess)
{
	if (View)
	{
		View->Refresh();
		ReloadSelection();
	}
}

FText FMapForgeWorldEditor::GetBaseToolkitName() const
{
	return LOCTEXT("ToolkitName", "MapForge World");
}

void FMapForgeWorldEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	using namespace UE::MapForge::Editor::WorldPrivate;
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu", "MapForge World"));
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner(NetworkTabId, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs&)
	{
		return SNew(SDockTab).Label(LOCTEXT("NetworkTab", "Map Network"))[View.ToSharedRef()];
	})).SetDisplayName(LOCTEXT("NetworkTab", "Map Network")).SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(SelectionTabId, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs&)
	{
		return SNew(SDockTab).Label(LOCTEXT("SelectionTab", "Selection"))[SelectionDetails.ToSharedRef()];
	})).SetDisplayName(LOCTEXT("SelectionTab", "Selection")).SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(DetailsTabId, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs&)
	{
		return SNew(SDockTab).Label(LOCTEXT("DetailsTab", "World Asset"))[Details.ToSharedRef()];
	})).SetDisplayName(LOCTEXT("DetailsTab", "World Asset")).SetGroup(WorkspaceMenuCategory.ToSharedRef());
}

void FMapForgeWorldEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	using namespace UE::MapForge::Editor::WorldPrivate;
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
	InTabManager->UnregisterTabSpawner(NetworkTabId);
	InTabManager->UnregisterTabSpawner(SelectionTabId);
	InTabManager->UnregisterTabSpawner(DetailsTabId);
}

#undef LOCTEXT_NAMESPACE
