#include "Rooms/MapForgeRoomModuleEditor.h"

#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GameFramework/Actor.h"
#include "IDetailsView.h"
#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"
#include "Rooms/MapForgeRoomEditorUtil.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Rooms/SMapForgeRoomModuleViewport.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MapForgeRoomModuleEditor"

using EKind = FMapForgeRoomModuleEditState::EKind;

namespace UE::MapForge::Editor::RoomModuleEditorPrivate
{
	const FName ViewportTabId(TEXT("MapForgeRoomModuleEditor_Viewport"));
	const FName DetailsTabId(TEXT("MapForgeRoomModuleEditor_Details"));
	const FName ValidationTabId(TEXT("MapForgeRoomModuleEditor_Validation"));

	void Notify(const FText& Text)
	{
		FNotificationInfo Info(Text);
		Info.ExpireDuration = 4.f;
		FSlateNotificationManager::Get().AddNotification(Info);
	}
}

void FMapForgeRoomModuleEditor::OpenEditor(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeRoomModule* InModule)
{
	const TSharedRef<FMapForgeRoomModuleEditor> Editor = MakeShared<FMapForgeRoomModuleEditor>();
	Editor->Init(Mode, Host, InModule);
}

FMapForgeRoomModuleEditor::~FMapForgeRoomModuleEditor()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);
	if (State)
	{
		State->SaveSettings();
	}
}

void FMapForgeRoomModuleEditor::Init(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeRoomModule* InModule)
{
	using namespace UE::MapForge::Editor::RoomModuleEditorPrivate;
	Module = InModule;
	State = MakeShared<FMapForgeRoomModuleEditState>();
	State->Module = InModule;
	State->LoadSettings();
	State->RefreshIssues();

	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	FDetailsViewArgs Args;
	Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	Details = PropertyEditor.CreateDetailView(Args);
	Details->SetObject(InModule);

	Viewport = SNew(SMapForgeRoomModuleViewport, State.ToSharedRef());
	IssueList = SNew(SMapForgeRoomIssueList).OnIssueClicked(SMapForgeRoomIssueList::FOnIssueClicked::CreateSP(this, &FMapForgeRoomModuleEditor::OnIssueClicked));
	IssueList->SetIssues(State->Issues);

	State->OnModuleEdited.AddSP(this, &FMapForgeRoomModuleEditor::OnModuleChanged, true);
	State->OnSelectionChanged.AddSPLambda(this, [this] { if (Viewport) { Viewport->Redraw(); } });
	PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &FMapForgeRoomModuleEditor::OnObjectPropertyChanged);

	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("Standalone_MapForgeRoomModuleEditor_Layout_v1")
		->AddArea
		(
			FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal)
			->Split
			(
				FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)->SetSizeCoefficient(0.7f)
				->Split(FTabManager::NewStack()->SetSizeCoefficient(0.78f)->AddTab(ViewportTabId, ETabState::OpenedTab)->SetHideTabWell(true))
				->Split(FTabManager::NewStack()->SetSizeCoefficient(0.22f)->AddTab(ValidationTabId, ETabState::OpenedTab))
			)
			->Split(FTabManager::NewStack()->SetSizeCoefficient(0.3f)->AddTab(DetailsTabId, ETabState::OpenedTab))
		);
	InitAssetEditor(Mode, Host, TEXT("MapForgeRoomModuleEditorApp"), Layout, /*bCreateDefaultStandaloneMenu*/ true, /*bCreateDefaultToolbar*/ true, InModule);
	ExtendToolbar();
	RegenerateMenusAndToolbars();
}

FText FMapForgeRoomModuleEditor::GetBaseToolkitName() const
{
	return LOCTEXT("ToolkitName", "Room Module");
}

void FMapForgeRoomModuleEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	using namespace UE::MapForge::Editor::RoomModuleEditorPrivate;
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu", "Room Module"));
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner(ViewportTabId, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs&)
	{
		return SNew(SDockTab).Label(LOCTEXT("ViewportTab", "Viewport"))[Viewport.ToSharedRef()];
	})).SetDisplayName(LOCTEXT("ViewportTab", "Viewport")).SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(DetailsTabId, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs&)
	{
		return SNew(SDockTab).Label(LOCTEXT("DetailsTab", "Details"))[Details.ToSharedRef()];
	})).SetDisplayName(LOCTEXT("DetailsTab", "Details")).SetGroup(WorkspaceMenuCategory.ToSharedRef());

	InTabManager->RegisterTabSpawner(ValidationTabId, FOnSpawnTab::CreateLambda([this](const FSpawnTabArgs&)
	{
		return SNew(SDockTab).Label(LOCTEXT("ValidationTab", "Validation"))[IssueList.ToSharedRef()];
	})).SetDisplayName(LOCTEXT("ValidationTab", "Validation")).SetGroup(WorkspaceMenuCategory.ToSharedRef());
}

void FMapForgeRoomModuleEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	using namespace UE::MapForge::Editor::RoomModuleEditorPrivate;
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
	InTabManager->UnregisterTabSpawner(ViewportTabId);
	InTabManager->UnregisterTabSpawner(DetailsTabId);
	InTabManager->UnregisterTabSpawner(ValidationTabId);
}

void FMapForgeRoomModuleEditor::ExtendToolbar()
{
	TSharedPtr<FExtender> Extender = MakeShared<FExtender>();
	Extender->AddToolBarExtension(TEXT("Asset"), EExtensionHook::After, GetToolkitCommands(),
		FToolBarExtensionDelegate::CreateLambda([this](FToolBarBuilder& Builder)
		{
			const FName Style = FAppStyle::GetAppStyleSetName();
			Builder.BeginSection(TEXT("RoomModule"));
			Builder.AddToolBarButton(FUIAction(FExecuteAction::CreateSP(this, &FMapForgeRoomModuleEditor::FitFootprintToPrefab)), NAME_None,
				LOCTEXT("FitFootprint", "Fit Footprint"),
				LOCTEXT("FitFootprintTip", "Set the footprint to the rectangle around the prefab's colliding components (snapped to the grid when snapping is on). Sockets move onto the new edges when they snap to edges."),
				FSlateIcon(Style, "LevelEditor.Tabs.Viewports"));
			Builder.AddToolBarButton(FUIAction(FExecuteAction::CreateSP(this, &FMapForgeRoomModuleEditor::AddSocket)), NAME_None,
				LOCTEXT("AddSocket", "Add Socket"),
				LOCTEXT("AddSocketTip", "Add a door socket in the middle of the selected footprint edge (or the first edge), facing out. It copies the size and width of the last socket."),
				FSlateIcon(Style, "Icons.Plus"));
			Builder.AddToolBarButton(FUIAction(FExecuteAction::CreateSP(this, &FMapForgeRoomModuleEditor::AddMarker)), NAME_None,
				LOCTEXT("AddMarker", "Add Marker"),
				LOCTEXT("AddMarkerTip", "Add an anchor marker in the middle of the footprint."),
				FSlateIcon(Style, "Icons.Plus"));
			Builder.AddToolBarButton(FUIAction(FExecuteAction::CreateSP(this, &FMapForgeRoomModuleEditor::RefreshMarkersFromPrefab)), NAME_None,
				LOCTEXT("MarkersFromPrefab", "Markers from Prefab"),
				LOCTEXT("MarkersFromPrefabTip", "Replace the markers with the prefab's MapForge Anchor Marker components (keeps the Chance of markers with the same name)."),
				FSlateIcon(Style, "Icons.Refresh"));
			Builder.EndSection();

			Builder.BeginSection(TEXT("RoomModuleSnapping"));
			Builder.AddToolBarButton(FUIAction(
					FExecuteAction::CreateLambda([this] { State->bGridSnap = !State->bGridSnap; State->SaveSettings(); }),
					FCanExecuteAction(),
					FGetActionCheckState::CreateLambda([this] { return State->bGridSnap ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })),
				NAME_None, LOCTEXT("GridSnap", "Grid Snap"),
				LOCTEXT("GridSnapTip", "Snap dragged points, sockets and markers to the grid, and rotations to steps."),
				FSlateIcon(Style, "EditorViewport.LocationGridSnap"), EUserInterfaceActionType::ToggleButton);
			Builder.AddWidget(SNew(SBox).VAlign(VAlign_Center).Padding(FMargin(2.f, 0.f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)
					[
						SNew(STextBlock).Text(LOCTEXT("GridSize", "Grid"))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SBox).MinDesiredWidth(60.f)
						[
							SNew(SSpinBox<float>)
							.MinValue(1.f)
							.MaxValue(1000.f)
							.Delta(5.f)
							.ToolTipText(LOCTEXT("GridSizeTip", "Grid size, cm."))
							.Value_Lambda([this] { return State->GridSize; })
							.OnValueChanged_Lambda([this](float Value) { State->GridSize = FMath::Max(Value, 1.f); })
							.OnValueCommitted_Lambda([this](float Value, ETextCommit::Type) { State->GridSize = FMath::Max(Value, 1.f); State->SaveSettings(); })
						]
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 4.f, 0.f)
					[
						SNew(STextBlock).Text(LOCTEXT("RotationSnap", "Angle"))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SBox).MinDesiredWidth(50.f)
						[
							SNew(SSpinBox<float>)
							.MinValue(1.f)
							.MaxValue(90.f)
							.Delta(1.f)
							.ToolTipText(LOCTEXT("RotationSnapTip", "Rotation step, degrees."))
							.Value_Lambda([this] { return State->RotationSnap; })
							.OnValueChanged_Lambda([this](float Value) { State->RotationSnap = FMath::Max(Value, 1.f); })
							.OnValueCommitted_Lambda([this](float Value, ETextCommit::Type) { State->RotationSnap = FMath::Max(Value, 1.f); State->SaveSettings(); })
						]
					]
				]);
			Builder.AddToolBarButton(FUIAction(
					FExecuteAction::CreateLambda([this] { State->bSnapSocketsToEdges = !State->bSnapSocketsToEdges; State->SaveSettings(); }),
					FCanExecuteAction(),
					FGetActionCheckState::CreateLambda([this] { return State->bSnapSocketsToEdges ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })),
				NAME_None, LOCTEXT("SnapSockets", "Sockets on Edges"),
				LOCTEXT("SnapSocketsTip", "Dragged sockets stay on the nearest footprint edge and face out of it; sockets follow when a footprint point moves."),
				FSlateIcon(Style, "EditorViewport.RotationGridSnap"), EUserInterfaceActionType::ToggleButton);
			Builder.EndSection();
		}));
	AddToolbarExtender(Extender);
}

void FMapForgeRoomModuleEditor::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	if (Object && Object == Module.Get())
	{
		// Array adds and removes in the details panel need no refresh of the panel itself.
		OnModuleChanged(/*bRefreshDetails*/ false);
	}
}

void FMapForgeRoomModuleEditor::OnModuleChanged(bool bRefreshDetails)
{
	if (!State)
	{
		return;
	}
	State->RefreshIssues();
	if (!State->HasValidSelection())
	{
		State->Select(EKind::None, INDEX_NONE);
	}
	if (IssueList)
	{
		IssueList->SetIssues(State->Issues);
	}
	if (Viewport)
	{
		Viewport->RefreshPrefab();
		Viewport->Redraw();
	}
	if (bRefreshDetails && Details)
	{
		Details->ForceRefresh();
	}
}

void FMapForgeRoomModuleEditor::PostUndo(bool bSuccess)
{
	OnModuleChanged(/*bRefreshDetails*/ true);
}

void FMapForgeRoomModuleEditor::OnIssueClicked(const FMapForgeRoomIssue& Issue)
{
	using ESubject = FMapForgeRoomIssue::ESubject;
	const EKind Kind = Issue.Subject == ESubject::Footprint ? EKind::Point : Issue.Subject == ESubject::Socket ? EKind::Socket
		: Issue.Subject == ESubject::Marker ? EKind::Marker : EKind::None;
	if (Kind == EKind::None || Issue.Index == INDEX_NONE)
	{
		return;
	}
	State->Select(Kind, Issue.Index);
	if (Viewport && State->HasValidSelection())
	{
		Viewport->FrameSelection();
	}
}

void FMapForgeRoomModuleEditor::FitFootprintToPrefab()
{
	using namespace UE::MapForge::Editor::RoomModuleEditorPrivate;
	UMapForgeRoomModule* M = Module.Get();
	const AActor* Actor = Viewport ? Viewport->GetPrefabActor() : nullptr;
	if (!M || !Actor)
	{
		Notify(LOCTEXT("NoPrefab", "Set a Prefab first: the footprint is fitted to it."));
		return;
	}
	FBox Box = Actor->GetComponentsBoundingBox(/*bNonColliding*/ false);
	if (!Box.IsValid)
	{
		Box = Actor->GetComponentsBoundingBox(/*bNonColliding*/ true);
	}
	if (!Box.IsValid || Box.GetSize().X < 1.0 || Box.GetSize().Y < 1.0)
	{
		Notify(LOCTEXT("EmptyPrefab", "The prefab has no components with bounds."));
		return;
	}
	const FVector2D Min = State->Snap(FVector2D(Box.Min.X, Box.Min.Y));
	const FVector2D Max = State->Snap(FVector2D(Box.Max.X, Box.Max.Y));
	{
		const FScopedTransaction Transaction(LOCTEXT("FitFootprintTransaction", "Fit Footprint to Prefab"));
		M->Modify();
		M->Footprint = { FVector2D(Min.X, Min.Y), FVector2D(Max.X, Min.Y), FVector2D(Max.X, Max.Y), FVector2D(Min.X, Max.Y) };
		if (State->bSnapSocketsToEdges)
		{
			for (FMapForgeRoomSocket& Socket : M->Sockets)
			{
				FMapForgeRoomModuleEditState::SnapSocketToEdge(*M, Socket);
			}
		}
		M->PostEditChange();
	}
	State->Select(EKind::None, INDEX_NONE);
	OnModuleChanged(/*bRefreshDetails*/ true);
	if (Viewport)
	{
		Viewport->FrameModule();
	}
}

void FMapForgeRoomModuleEditor::AddSocket()
{
	using namespace UE::MapForge::Editor::RoomModuleEditorPrivate;
	UMapForgeRoomModule* M = Module.Get();
	if (!M)
	{
		return;
	}
	const int32 N = M->Footprint.Num();
	if (N < 3)
	{
		Notify(LOCTEXT("NoFootprint", "The module needs a footprint first (Fit Footprint, or add points in the details)."));
		return;
	}
	const int32 Edge = State->SelectedKind == EKind::Point && M->Footprint.IsValidIndex(State->SelectedIndex) ? State->SelectedIndex : 0;
	FMapForgeRoomSocket Socket;
	if (!M->Sockets.IsEmpty())
	{
		Socket.SizeTag = M->Sockets.Last().SizeTag;
		Socket.Width = M->Sockets.Last().Width;
	}
	int32 Number = M->Sockets.Num();
	while (M->Sockets.ContainsByPredicate([&](const FMapForgeRoomSocket& S) { return S.Name == FName(*FString::Printf(TEXT("Socket%d"), Number)); }))
	{
		++Number;
	}
	Socket.Name = FName(*FString::Printf(TEXT("Socket%d"), Number));
	Socket.Location = (M->Footprint[Edge] + M->Footprint[(Edge + 1) % N]) * 0.5;
	FMapForgeRoomModuleEditState::SnapSocketToEdge(*M, Socket);
	{
		const FScopedTransaction Transaction(LOCTEXT("AddSocketTransaction", "Add Socket"));
		M->Modify();
		M->Sockets.Add(Socket);
		M->PostEditChange();
	}
	State->Select(EKind::Socket, M->Sockets.Num() - 1);
	OnModuleChanged(/*bRefreshDetails*/ true);
}

void FMapForgeRoomModuleEditor::AddMarker()
{
	UMapForgeRoomModule* M = Module.Get();
	if (!M)
	{
		return;
	}
	FBox2D Bounds(ForceInit);
	for (const FVector2D& P : M->Footprint)
	{
		Bounds += P;
	}
	FMapForgeRoomMarker Marker;
	int32 Number = M->Markers.Num();
	while (M->Markers.ContainsByPredicate([&](const FMapForgeRoomMarker& Existing) { return Existing.Name == FName(*FString::Printf(TEXT("Marker%d"), Number)); }))
	{
		++Number;
	}
	Marker.Name = FName(*FString::Printf(TEXT("Marker%d"), Number));
	Marker.Location = Bounds.bIsValid ? State->Snap(Bounds.GetCenter()) : FVector2D::ZeroVector;
	{
		const FScopedTransaction Transaction(LOCTEXT("AddMarkerTransaction", "Add Marker"));
		M->Modify();
		M->Markers.Add(Marker);
		M->PostEditChange();
	}
	State->Select(EKind::Marker, M->Markers.Num() - 1);
	OnModuleChanged(/*bRefreshDetails*/ true);
}

void FMapForgeRoomModuleEditor::RefreshMarkersFromPrefab()
{
	using namespace UE::MapForge::Editor::RoomModuleEditorPrivate;
	UMapForgeRoomModule* M = Module.Get();
	if (!M)
	{
		return;
	}
	if (M->Prefab.IsNull())
	{
		Notify(LOCTEXT("NoPrefabMarkers", "Set a Prefab first: its anchor marker components become the markers."));
		return;
	}
	{
		const FScopedTransaction Transaction(LOCTEXT("MarkersFromPrefabTransaction", "Markers from Prefab"));
		M->RefreshMarkersFromPrefab(); // Calls Modify.
		M->PostEditChange();
	}
	State->Select(EKind::None, INDEX_NONE);
	OnModuleChanged(/*bRefreshDetails*/ true);
	Notify(FText::Format(LOCTEXT("MarkersRead", "{0} markers read from the prefab."), M->Markers.Num()));
}

#undef LOCTEXT_NAMESPACE
