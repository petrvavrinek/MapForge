#include "MapType/MapForgeMapTypeEditor.h"

#include "Anchors/MapForgeAnchorHandler.h"
#include "Editor.h"
#include "Editor/SMapForgePreviewViewport.h"
#include "Framework/Docking/TabManager.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "IDetailsView.h"
#include "MapForgeMapType.h"
#include "MapType/SMapForgeRealizerStack.h"
#include "Misc/ConfigCacheIni.h"
#include "Modules/ModuleManager.h"
#include "Preview/MapForgePreviewActor.h"
#include "Preview/MapForgePreviewTools.h"
#include "PropertyEditorModule.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer.h"
#include "Realization/MapForgeRealizer_CaveWalls.h"
#include "Realization/MapForgeTheme.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Views/STableRow.h"

#define LOCTEXT_NAMESPACE "MapForgeMapTypeEditor"

namespace UE::MapForge::Editor::MapTypePrivate
{
	const FName StackTabId(TEXT("MapForgeMapTypeEditor_Stack"));
	const FName PreviewTabId(TEXT("MapForgeMapTypeEditor_Preview"));
	const FName ProblemsTabId(TEXT("MapForgeMapTypeEditor_Problems"));
	const FName RealizerTabId(TEXT("MapForgeMapTypeEditor_Realizer"));
	const FName DetailsTabId(TEXT("MapForgeMapTypeEditor_Details"));

	const TCHAR* ConfigSection = TEXT("MapForge.MapTypeEditor");
	const TCHAR* AutoUpdateKey = TEXT("AutoUpdate");
	const TCHAR* StageKey = TEXT("Stage");

	/** Edits often come in groups: the preview waits for this long without one. */
	constexpr double UpdateDelaySeconds = 0.35;
	constexpr float TickSeconds = 0.1f;

	/** An overlay of the preview actor the toolbar can switch. */
	struct FOverlaySwitch
	{
		const TCHAR* Key;
		FText Label;
		FText ToolTip;
		bool AMapForgePreviewActor::* Flag;
		/** The built map is the subject here, so only what it does not show itself starts switched on. */
		bool bDefault;
	};

	const TArray<FOverlaySwitch>& GetOverlays()
	{
		static const TArray<FOverlaySwitch> Overlays = {
			{ TEXT("Paths"), LOCTEXT("Paths", "Paths"), LOCTEXT("PathsTip", "Roads, trails and rivers with their width, coloured by type."), &AMapForgePreviewActor::bDrawPaths, false },
			{ TEXT("Regions"), LOCTEXT("Regions", "Regions"), LOCTEXT("RegionsTip", "Outlines of the regions."), &AMapForgePreviewActor::bDrawRegions, false },
			{ TEXT("POIs"), LOCTEXT("POIs", "Points of Interest"), LOCTEXT("POIsTip", "Their footprints."), &AMapForgePreviewActor::bDrawPOIs, false },
			{ TEXT("Anchors"), LOCTEXT("Anchors", "Anchors"), LOCTEXT("AnchorsTip", "Where enemies, chests, lights and players go, with their radius."), &AMapForgePreviewActor::bDrawAnchors, true },
			{ TEXT("Portals"), LOCTEXT("Portals", "Portals"), LOCTEXT("PortalsTip", "Entries and exits, with an arrow into the map."), &AMapForgePreviewActor::bDrawPortals, true },
			{ TEXT("Labels"), LOCTEXT("Labels", "Labels"), LOCTEXT("LabelsTip", "Names of the portals, points of interest and anchors."), &AMapForgePreviewActor::bDrawLabels, false },
			{ TEXT("Bounds"), LOCTEXT("Bounds", "Map Bounds"), LOCTEXT("BoundsTip", "Edge of the generated area."), &AMapForgePreviewActor::bDrawBounds, true },
			{ TEXT("Heights"), LOCTEXT("Heights", "Height Grid"), LOCTEXT("HeightsTip", "The heightfield as a grid. Only while the ground is not built (Layout Only)."), &AMapForgePreviewActor::bDrawHeightField, true },
			{ TEXT("NodePoints"), LOCTEXT("NodePoints", "Node Points"), LOCTEXT("NodePointsTip", "Points the graph's nodes placed on the way."), &AMapForgePreviewActor::bDrawPoints, false },
		};
		return Overlays;
	}

	struct FStageInfo
	{
		EMapForgePreviewStage Stage;
		FText Label;
		FText ToolTip;
	};

	const TArray<FStageInfo>& GetStages()
	{
		static const TArray<FStageInfo> Stages = {
			{ EMapForgePreviewStage::LayoutOnly, LOCTEXT("LayoutOnly", "Layout Only"), LOCTEXT("LayoutOnlyTip", "Only what the graph generates, as overlays. Fastest.") },
			{ EMapForgePreviewStage::Terrain, LOCTEXT("Terrain", "Ground Only"), LOCTEXT("TerrainTip", "Build the ground: Terrain or Room Kit.") },
			{ EMapForgePreviewStage::Full, LOCTEXT("Full", "Full Map"), LOCTEXT("FullTip", "Run every enabled realizer. NavMesh and Anchors only do something in Play.") },
		};
		return Stages;
	}

	const FSlateBrush* GetSeverityBrush(EMapForgeSeverity Severity)
	{
		return FAppStyle::GetBrush(Severity == EMapForgeSeverity::Error ? "Icons.ErrorWithColor"
			: Severity == EMapForgeSeverity::Warning ? "Icons.WarningWithColor" : "Icons.InfoWithColor");
	}
}

void FMapForgeMapTypeEditor::OpenEditor(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeMapType* InMapType)
{
	const TSharedRef<FMapForgeMapTypeEditor> Editor = MakeShared<FMapForgeMapTypeEditor>();
	Editor->Init(Mode, Host, InMapType);
}

FMapForgeMapTypeEditor::~FMapForgeMapTypeEditor()
{
	FTSTicker::RemoveTicker(TickerHandle);
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);
	FCoreUObjectDelegates::OnObjectModified.Remove(ModifiedHandle);
	AMapForgePreviewActor::OnPreviewGenerated.Remove(GeneratedHandle);
	AMapForgePreviewActor::OnPreviewRealized.Remove(RealizedHandle);
}

void FMapForgeMapTypeEditor::Init(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeMapType* InMapType)
{
	using namespace UE::MapForge::Editor::MapTypePrivate;
	MapType = InMapType;

	FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
	FDetailsViewArgs Args;
	Args.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	RealizerDetails = PropertyEditor.CreateDetailView(Args);
	MapTypeDetails = PropertyEditor.CreateDetailView(Args);
	// The stack has its own panel.
	MapTypeDetails->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda([](const FPropertyAndParent& PropertyAndParent)
	{
		const FProperty* Top = PropertyAndParent.ParentProperties.IsEmpty() ? &PropertyAndParent.Property : PropertyAndParent.ParentProperties.Last();
		return Top->GetOwnerClass() != UMapForgeMapType::StaticClass() || Top->GetFName() != GET_MEMBER_NAME_CHECKED(UMapForgeMapType, Realizers);
	}));
	MapTypeDetails->SetObject(InMapType);

	Preview = SNew(SMapForgePreviewViewport, nullptr, InMapType);
	LoadSettings();
	ProblemsPanel = MakeProblemsPanel();
	Stack = SNew(SMapForgeRealizerStack, InMapType)
		.OnRealizerSelected_Lambda([this](UMapForgeRealizer* Realizer) { RealizerDetails->SetObject(Realizer); });
	if (const TObjectPtr<UMapForgeRealizer>* First = InMapType->Realizers.FindByPredicate([](const UMapForgeRealizer* R) { return R != nullptr; }))
	{
		Stack->SelectRealizer(*First);
	}

	PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &FMapForgeMapTypeEditor::OnObjectPropertyChanged);
	ModifiedHandle = FCoreUObjectDelegates::OnObjectModified.AddSP(this, &FMapForgeMapTypeEditor::OnObjectModified);
	GeneratedHandle = AMapForgePreviewActor::OnPreviewGenerated.AddSP(this, &FMapForgeMapTypeEditor::OnPreviewGenerated);
	RealizedHandle = AMapForgePreviewActor::OnPreviewRealized.AddSP(this, &FMapForgeMapTypeEditor::OnPreviewRealized);
	TickerHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FMapForgeMapTypeEditor::Tick), TickSeconds);

	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("Standalone_MapForgeMapTypeEditor_Layout_v1")
		->AddArea
		(
			FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal)
			->Split(FTabManager::NewStack()->SetSizeCoefficient(0.18f)->AddTab(StackTabId, ETabState::OpenedTab))
			->Split
			(
				FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)->SetSizeCoefficient(0.57f)
				->Split(FTabManager::NewStack()->SetSizeCoefficient(0.78f)->AddTab(PreviewTabId, ETabState::OpenedTab))
				->Split(FTabManager::NewStack()->SetSizeCoefficient(0.22f)->AddTab(ProblemsTabId, ETabState::OpenedTab))
			)
			->Split
			(
				FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)->SetSizeCoefficient(0.25f)
				->Split(FTabManager::NewStack()->SetSizeCoefficient(0.55f)->AddTab(RealizerTabId, ETabState::OpenedTab))
				->Split(FTabManager::NewStack()->SetSizeCoefficient(0.45f)->AddTab(DetailsTabId, ETabState::OpenedTab))
			)
		);
	InitAssetEditor(Mode, Host, TEXT("MapForgeMapTypeEditorApp"), Layout, /*bCreateDefaultStandaloneMenu*/ true, /*bCreateDefaultToolbar*/ true, InMapType);
	ExtendToolbar();
	RegenerateMenusAndToolbars();

	MarkStale(/*bGraph*/ false, /*bLayout*/ true, /*bContent*/ false);
}

// Toolbar

void FMapForgeMapTypeEditor::ExtendToolbar()
{
	TSharedPtr<FExtender> Extender = MakeShared<FExtender>();
	Extender->AddToolBarExtension(TEXT("Asset"), EExtensionHook::After, GetToolkitCommands(), FToolBarExtensionDelegate::CreateLambda([this](FToolBarBuilder& Builder)
	{
		using namespace UE::MapForge::Editor::MapTypePrivate;
		const FName Style = FAppStyle::GetAppStyleSetName();

		Builder.BeginSection(TEXT("MapForgeMapTypeGenerate"));
		Builder.AddToolBarButton(FUIAction(FExecuteAction::CreateSP(this, &FMapForgeMapTypeEditor::Generate)), NAME_None,
			TAttribute<FText>::CreateLambda([this] { return Stale.IsSet() && !bAutoUpdate ? LOCTEXT("GenerateStale", "Generate (out of date)") : LOCTEXT("Generate", "Generate"); }),
			LOCTEXT("GenerateTip", "Generate and build the preview again with the same seed."), FSlateIcon(Style, "Icons.Refresh"));
		Builder.AddToolBarButton(FUIAction(
				FExecuteAction::CreateLambda([this] { bAutoUpdate = !bAutoUpdate; SaveSettings(); }),
				FCanExecuteAction(),
				FGetActionCheckState::CreateLambda([this] { return bAutoUpdate ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })),
			NAME_None, LOCTEXT("AutoUpdate", "Auto Update"),
			LOCTEXT("AutoUpdateTip", "Update the preview after every change of the Map Type, its graph or its theme. Off: press Generate."),
			FSlateIcon(Style, "EditorViewport.ToggleRealTime"), EUserInterfaceActionType::ToggleButton);
		Builder.EndSection();

		Builder.BeginSection(TEXT("MapForgeMapTypeView"));
		Builder.AddComboButton(FUIAction(), FOnGetContent::CreateSP(this, &FMapForgeMapTypeEditor::MakeStageMenu),
			TAttribute<FText>::CreateLambda([this]
			{
				const AMapForgePreviewActor* Actor = GetPreviewActor();
				const FStageInfo* Info = GetStages().FindByPredicate([Actor](const FStageInfo& S) { return Actor && S.Stage == Actor->Stage; });
				return Info ? Info->Label : FText::GetEmpty();
			}),
			LOCTEXT("StageTip", "How much of the map the preview builds."), FSlateIcon(Style, "Icons.Layout"));
		Builder.AddComboButton(FUIAction(), FOnGetContent::CreateSP(this, &FMapForgeMapTypeEditor::MakeOverlayMenu),
			LOCTEXT("Overlays", "Overlays"), LOCTEXT("OverlaysTip", "Layout elements drawn over the map."), FSlateIcon(Style, "Icons.Visible"));
		Builder.EndSection();

		Builder.BeginSection(TEXT("MapForgeMapTypePlay"));
		Builder.AddToolBarButton(FUIAction(
				FExecuteAction::CreateLambda([this]
				{
					const AMapForgePreviewActor* Actor = GetPreviewActor();
					if (const UMapForgeMapType* Type = MapType.Get(); Type && Actor)
					{
						UE::MapForge::Editor::PreviewTools::PlayMapType(*Type, Actor->Seed);
					}
				}),
				FCanExecuteAction::CreateLambda([this] { return MapType.IsValid() && MapType->Graph && GEditor && !GEditor->PlayWorld && !GEditor->IsPlaySessionInProgress(); })),
			NAME_None, LOCTEXT("Play", "Play This Map"),
			LOCTEXT("PlayTip", "Play this Map Type with the preview's seed in an empty temporary level. Uses the game mode of the open level. Nothing is saved."),
			FSlateIcon(Style, "Icons.Toolbar.Play"));
		Builder.EndSection();

		Builder.BeginSection(TEXT("MapForgeMapTypeProblems"));
		Builder.AddToolBarButton(FUIAction(FExecuteAction::CreateLambda([this] { InvokeTab(ProblemsTabId); })), NAME_None,
			TAttribute<FText>::CreateLambda([this]
			{
				const FText Errors = FText::Format(LOCTEXT("Errors", "{0} {0}|plural(one=Error,other=Errors)"), NumErrors);
				const FText Warnings = FText::Format(LOCTEXT("Warnings", "{0} {0}|plural(one=Warning,other=Warnings)"), NumWarnings);
				return NumErrors > 0 && NumWarnings > 0 ? FText::Format(LOCTEXT("ErrorsWarnings", "{0}, {1}"), Errors, Warnings)
					: NumErrors > 0 ? Errors : NumWarnings > 0 ? Warnings : LOCTEXT("NoProblems", "No Problems");
			}),
			LOCTEXT("ProblemsTip", "Show the Problems panel."),
			TAttribute<FSlateIcon>::CreateLambda([this, Style]
			{
				return FSlateIcon(Style, NumErrors > 0 ? "Kismet.Status.Error" : NumWarnings > 0 ? "Kismet.Status.Warning" : "Kismet.Status.Good");
			}));
		Builder.EndSection();
	}));
	AddToolbarExtender(Extender);
}

TSharedRef<SWidget> FMapForgeMapTypeEditor::MakeStageMenu()
{
	using namespace UE::MapForge::Editor::MapTypePrivate;
	FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	for (const FStageInfo& Info : GetStages())
	{
		const EMapForgePreviewStage Stage = Info.Stage;
		Menu.AddMenuEntry(Info.Label, Info.ToolTip, FSlateIcon(), FUIAction(
				FExecuteAction::CreateSP(this, &FMapForgeMapTypeEditor::SetStage, Stage),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this, Stage] { const AMapForgePreviewActor* Actor = GetPreviewActor(); return Actor && Actor->Stage == Stage; })),
			NAME_None, EUserInterfaceActionType::RadioButton);
	}
	return Menu.MakeWidget();
}

TSharedRef<SWidget> FMapForgeMapTypeEditor::MakeOverlayMenu()
{
	using namespace UE::MapForge::Editor::MapTypePrivate;
	// Stays open: several are switched at once.
	FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ false, nullptr);
	auto SetAll = [this](bool bShow)
	{
		if (AMapForgePreviewActor* Actor = GetPreviewActor())
		{
			for (const FOverlaySwitch& Overlay : GetOverlays())
			{
				Actor->*Overlay.Flag = bShow;
			}
			Actor->RedrawOverlays();
			SaveSettings();
		}
	};
	for (const FOverlaySwitch& Overlay : GetOverlays())
	{
		bool AMapForgePreviewActor::* Flag = Overlay.Flag;
		Menu.AddMenuEntry(Overlay.Label, Overlay.ToolTip, FSlateIcon(), FUIAction(
				FExecuteAction::CreateLambda([this, Flag]
				{
					if (AMapForgePreviewActor* Actor = GetPreviewActor())
					{
						Actor->*Flag = !(Actor->*Flag);
						Actor->RedrawOverlays();
						SaveSettings();
					}
				}),
				FCanExecuteAction(),
				FIsActionChecked::CreateLambda([this, Flag] { const AMapForgePreviewActor* Actor = GetPreviewActor(); return Actor && Actor->*Flag; })),
			NAME_None, EUserInterfaceActionType::ToggleButton);
	}
	Menu.AddMenuSeparator();
	Menu.AddMenuEntry(LOCTEXT("ShowAll", "Show All"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([SetAll] { SetAll(true); })));
	Menu.AddMenuEntry(LOCTEXT("HideAll", "Hide All"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([SetAll] { SetAll(false); })));
	return Menu.MakeWidget();
}

// Problems

TSharedRef<SWidget> FMapForgeMapTypeEditor::MakeProblemsPanel()
{
	return SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("Brushes.Recessed"))
		.Padding(0.f)
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SAssignNew(ProblemList, SListView<FProblemPtr>)
				.ListItemsSource(&Problems)
				.SelectionMode(ESelectionMode::Single)
				.OnGenerateRow(this, &FMapForgeMapTypeEditor::MakeProblemRow)
				.OnSelectionChanged_Lambda([this](FProblemPtr Problem, ESelectInfo::Type)
				{
					if (const UMapForgeRealizer* Realizer = Problem ? Cast<UMapForgeRealizer>(Problem->Target.Get()) : nullptr)
					{
						Stack->SelectRealizer(Realizer);
					}
				})
				.OnMouseButtonDoubleClick_Lambda([this](FProblemPtr Problem)
				{
					const UObject* Target = Problem ? Problem->Target.Get() : nullptr;
					if (Target && Target->IsAsset() && Target != MapType.Get() && GEditor)
					{
						GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(const_cast<UObject*>(Target));
					}
				})
			]
			+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("NothingFound", "No problems found."))
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Visibility_Lambda([this] { return Problems.IsEmpty() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
			]
		];
}

TSharedRef<ITableRow> FMapForgeMapTypeEditor::MakeProblemRow(FProblemPtr Problem, const TSharedRef<STableViewBase>& Owner)
{
	using namespace UE::MapForge::Editor::MapTypePrivate;
	const UObject* Target = Problem->Target.Get();
	const FText ToolTip = Target && Target->IsA<UMapForgeRealizer>() ? LOCTEXT("SelectTip", "Click to select the realizer.")
		: Target && Target != MapType.Get() ? FText::Format(LOCTEXT("OpenTip", "Double-click to open {0}."), FText::FromString(Target->GetName())) : FText::GetEmpty();
	return SNew(STableRow<FProblemPtr>, Owner)
		.Padding(FMargin(8.f, 3.f))
		.ToolTipText(ToolTip)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SImage).Image(GetSeverityBrush(Problem->Severity))
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(Problem->Message)).AutoWrapText(true)
			]
		];
}

void FMapForgeMapTypeEditor::Validate()
{
	bValidatePending = false;
	if (const UMapForgeMapType* Type = MapType.Get())
	{
		AssetProblems = UE::MapForge::Editor::ValidateMapType(*Type);
		// A cave's ceiling is invisible but casts shadows.
		Preview->SetSunShadows(!Type->Realizers.ContainsByPredicate([](const UMapForgeRealizer* R) { return R && R->bEnabled && R->IsA<UMapForgeRealizer_CaveWalls>(); }));
		FindSources();
		ShowProblems();
	}
}

void FMapForgeMapTypeEditor::ShowProblems()
{
	using namespace UE::MapForge::Editor;
	TArray<FMapTypeProblem> All = AssetProblems;
	All.Append(GenerationProblems);
	All.Append(RealizationProblems);
	SortProblems(All);

	Problems.Reset();
	NumErrors = 0;
	NumWarnings = 0;
	TMap<TWeakObjectPtr<const UObject>, SMapForgeRealizerStack::FNote> Notes;
	for (FMapTypeProblem& Problem : All)
	{
		NumErrors += Problem.Severity == EMapForgeSeverity::Error ? 1 : 0;
		NumWarnings += Problem.Severity == EMapForgeSeverity::Warning ? 1 : 0;
		SMapForgeRealizerStack::FNote& Note = Notes.FindOrAdd(Problem.Target);
		Note.Severity = FMath::Max(Note.Severity, Problem.Severity);
		Note.Text += (Note.Text.IsEmpty() ? TEXT("") : TEXT("\n")) + Problem.Message;
		Problems.Add(MakeShared<FMapTypeProblem>(MoveTemp(Problem)));
	}
	Stack->SetNotes(MoveTemp(Notes));
	ProblemList->RequestListRefresh();
}

// Following changes

void FMapForgeMapTypeEditor::FindSources()
{
	Sources.Reset();
	const UMapForgeMapType* Type = MapType.Get();
	if (!Type)
	{
		return;
	}
	// Graphs (with their subgraphs) and data assets such as room kits, reached from the Map Type through any of their objects.
	TArray<UObject*> ToVisit = { const_cast<UMapForgeMapType*>(Type) };
	TSet<UObject*> Visited;
	while (!ToVisit.IsEmpty())
	{
		UObject* Object = ToVisit.Pop();
		bool bAlready = false;
		Visited.Add(Object, &bAlready);
		if (bAlready)
		{
			continue;
		}
		if (Object->IsAsset())
		{
			Sources.Add(Object);
		}
		TArray<UObject*> References;
		FReferenceFinder Finder(References, nullptr, /*bInRequireDirectOuter*/ false, /*bInShouldIgnoreArchetype*/ true);
		Finder.FindReferences(Object);
		for (UObject* Reference : References)
		{
			if (!Reference || Reference->IsA<UClass>() || Reference->IsA<AActor>() || Reference->IsA<UPackage>())
			{
				continue;
			}
			if (Reference->IsA<UDataAsset>() || Reference->IsA<UMapForgeGraph>() || Reference->GetPackage() == Object->GetPackage())
			{
				ToVisit.Add(Reference);
			}
		}
	}
}

void FMapForgeMapTypeEditor::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	const UMapForgeMapType* Type = MapType.Get();
	// Undo and redo: PostUndo. Slider drags: the change that commits the value follows.
	if (!Type || !Object || GIsTransacting || Event.ChangeType == EPropertyChangeType::Interactive)
	{
		return;
	}
	if (Object == Type)
	{
		const FName Name = Event.GetMemberPropertyName();
		if (Name == GET_MEMBER_NAME_CHECKED(UMapForgeMapType, AnchorHandlers))
		{
			bValidatePending = true; // Only used in Play.
			return;
		}
		const bool bContent = Name == GET_MEMBER_NAME_CHECKED(UMapForgeMapType, Realizers) || Name == GET_MEMBER_NAME_CHECKED(UMapForgeMapType, Theme);
		// Without a name anything may have changed.
		MarkStale(/*bGraph*/ !bContent, /*bLayout*/ false, /*bContent*/ bContent || Name.IsNone());
		return;
	}
	if (Object->IsIn(Type) || Object == Type->Theme)
	{
		MarkStale(/*bGraph*/ false, /*bLayout*/ false, /*bContent*/ true);
		return;
	}
	if (Type->AnchorHandlers && (Object == Type->AnchorHandlers || Object->IsIn(Type->AnchorHandlers)))
	{
		bValidatePending = true;
		return;
	}
	for (const UObject* Outer = Object; Outer; Outer = Outer->GetOuter())
	{
		if (Sources.Contains(Outer))
		{
			const bool bGraph = Outer->IsA<UMapForgeGraph>();
			MarkStale(bGraph, /*bLayout*/ !bGraph, /*bContent*/ false);
			return;
		}
	}
}

void FMapForgeMapTypeEditor::OnObjectModified(UObject* Object)
{
	// The graph editor writes nodes and links into the graph without a property change. This comes before the change, the preview updates well after it.
	if (GIsTransacting || !Object)
	{
		return;
	}
	const UMapForgeGraph* Graph = Cast<UMapForgeGraph>(Object);
	Graph = Graph ? Graph : Object->GetTypedOuter<UMapForgeGraph>();
	if (Graph && Sources.Contains(Graph))
	{
		MarkStale(/*bGraph*/ true, /*bLayout*/ false, /*bContent*/ false);
	}
}

void FMapForgeMapTypeEditor::PostUndo(bool bSuccess)
{
	if (Stack)
	{
		Stack->Refresh();
		RealizerDetails->ForceRefresh();
		MapTypeDetails->ForceRefresh();
		MarkStale(/*bGraph*/ true, /*bLayout*/ false, /*bContent*/ true);
	}
}

void FMapForgeMapTypeEditor::MarkStale(bool bGraph, bool bLayout, bool bContent)
{
	Stale.bGraph |= bGraph;
	Stale.bLayout |= bLayout;
	Stale.bContent |= bContent;
	LastChangeSeconds = FPlatformTime::Seconds();
	bValidatePending = true;
}

bool FMapForgeMapTypeEditor::Tick(float DeltaTime)
{
	using namespace UE::MapForge::Editor::MapTypePrivate;
	if (!MapType.IsValid())
	{
		return true;
	}
	if (Stack->IsOutOfDate())
	{
		// A function button or a script changed the stack.
		Stack->Refresh();
		MarkStale(/*bGraph*/ false, /*bLayout*/ false, /*bContent*/ true);
	}
	const bool bPaused = FPlatformTime::Seconds() - LastChangeSeconds >= UpdateDelaySeconds;
	if (bPaused && bValidatePending)
	{
		Validate();
	}
	// Play needs the machine for itself: the preview catches up afterwards.
	if (bPaused && bAutoUpdate && Stale.IsSet() && GEditor && !GEditor->PlayWorld && !GEditor->IsPlaySessionInProgress())
	{
		UpdatePreview();
	}
	return true;
}

uint64 FMapForgeMapTypeEditor::GetLayoutKey() const
{
	const UMapForgeMapType* Type = MapType.Get();
	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Type ? Type->Compile(Diagnostics) : nullptr;
	return Compiled ? (Compiled->GraphVersion ^ (uint64(Type->MaxAttempts) * 0x9e3779b97f4a7c15ull)) : 0;
}

void FMapForgeMapTypeEditor::UpdatePreview()
{
	AMapForgePreviewActor* Actor = GetPreviewActor();
	if (!Actor)
	{
		return;
	}
	// Moving a node or renaming a variable changes the graph, but not what it generates.
	if (Stale.bLayout || (Stale.bGraph && GetLayoutKey() != GeneratedKey))
	{
		Generate();
		return;
	}
	const bool bContent = Stale.bContent;
	Stale = FStale();
	if (bContent && Actor->Stage != EMapForgePreviewStage::LayoutOnly && Actor->GetLastResult())
	{
		RealizationProblems.Reset();
		Stack->SetTimings(nullptr);
		Actor->RealizeAgain();
		ShowProblems();
	}
}

void FMapForgeMapTypeEditor::Generate()
{
	Stale = FStale();
	GeneratedKey = GetLayoutKey();
	GenerationProblems.Reset();
	RealizationProblems.Reset();
	Stack->SetTimings(nullptr);
	Validate();
	if (GeneratedKey != 0)
	{
		Preview->Generate();
	}
	else if (AMapForgePreviewActor* Actor = GetPreviewActor())
	{
		// The Problems panel says why. The last map would only mislead.
		Actor->Clear();
		Actor->Status = TEXT("Nothing to show: see Problems.");
	}
}

void FMapForgeMapTypeEditor::OnPreviewGenerated(AMapForgePreviewActor* Actor, const FMapForgeGenerateResult& Result)
{
	if (!Actor || Actor != GetPreviewActor())
	{
		return;
	}
	const UMapForgeGraph* Graph = MapType.IsValid() ? MapType->Graph.Get() : nullptr;
	GenerationProblems.Reset();
	RealizationProblems.Reset();
	Stack->SetTimings(nullptr); // Also after a reroll, which does not go through Generate.
	if (!Result.IsSuccess())
	{
		GenerationProblems.Add({ EMapForgeSeverity::Error, FString::Printf(TEXT("Seed %d gave no valid map after %d attempts."), Actor->Seed, Result.Attempts), Graph });
	}
	// Compile messages are in the asset problems. Earlier attempts were thrown away.
	for (const FMapForgeDiagnostic& Diagnostic : Result.Diagnostics)
	{
		if (Diagnostic.Attempt != INDEX_NONE && Diagnostic.Attempt == Result.Attempts - 1 && Diagnostic.Severity != EMapForgeSeverity::Info)
		{
			GenerationProblems.Add({ Diagnostic.Severity, FString::Printf(TEXT("Seed %d: %s%s%s"), Actor->Seed, *Diagnostic.NodeTitle,
				Diagnostic.NodeTitle.IsEmpty() ? TEXT("") : TEXT(": "), *Diagnostic.Message), Graph });
		}
	}
	ShowProblems();
}

void FMapForgeMapTypeEditor::OnPreviewRealized(AMapForgePreviewActor* Actor)
{
	const AMapForgeInstance* Instance = Actor && Actor == GetPreviewActor() ? Actor->GetInstance() : nullptr;
	if (!Instance)
	{
		return;
	}
	const FMapForgeRealizationStats& Stats = Instance->GetStats();
	Stack->SetTimings(&Stats);
	RealizationProblems.Reset();
	for (const FString& Message : Stats.Messages)
	{
		// "<realizer>: <message>"
		const FMapForgeRealizerTiming* Source = Stats.Realizers.FindByPredicate([&Message](const FMapForgeRealizerTiming& T) { return Message.StartsWith(T.Name + TEXT(": ")); });
		const UObject* Target = Source ? Source->Template.Get() : nullptr;
		RealizationProblems.Add({ EMapForgeSeverity::Warning, FString::Printf(TEXT("Seed %d: %s"), Actor->Seed, *Message), Target });
	}
	ShowProblems();
}

// Preview

AMapForgePreviewActor* FMapForgeMapTypeEditor::GetPreviewActor() const
{
	return Preview ? Preview->GetPreviewActor() : nullptr;
}

void FMapForgeMapTypeEditor::SetStage(EMapForgePreviewStage Stage)
{
	AMapForgePreviewActor* Actor = GetPreviewActor();
	if (!Actor || Actor->Stage == Stage)
	{
		return;
	}
	Actor->Stage = Stage;
	SaveSettings();
	RealizationProblems.Reset();
	Stack->SetTimings(nullptr);
	if (Actor->GetLastResult())
	{
		Actor->RealizeAgain();
	}
	ShowProblems();
}

void FMapForgeMapTypeEditor::LoadSettings()
{
	using namespace UE::MapForge::Editor::MapTypePrivate;
	GConfig->GetBool(ConfigSection, AutoUpdateKey, bAutoUpdate, GEditorPerProjectIni);
	if (AMapForgePreviewActor* Actor = GetPreviewActor())
	{
		int32 Stage = int32(EMapForgePreviewStage::Full);
		GConfig->GetInt(ConfigSection, StageKey, Stage, GEditorPerProjectIni);
		Actor->Stage = EMapForgePreviewStage(FMath::Clamp(Stage, 0, int32(EMapForgePreviewStage::Full)));
		for (const FOverlaySwitch& Overlay : GetOverlays())
		{
			bool bShow = Overlay.bDefault;
			GConfig->GetBool(ConfigSection, Overlay.Key, bShow, GEditorPerProjectIni);
			Actor->*Overlay.Flag = bShow;
		}
	}
}

void FMapForgeMapTypeEditor::SaveSettings() const
{
	using namespace UE::MapForge::Editor::MapTypePrivate;
	GConfig->SetBool(ConfigSection, AutoUpdateKey, bAutoUpdate, GEditorPerProjectIni);
	if (const AMapForgePreviewActor* Actor = GetPreviewActor())
	{
		GConfig->SetInt(ConfigSection, StageKey, int32(Actor->Stage), GEditorPerProjectIni);
		for (const FOverlaySwitch& Overlay : GetOverlays())
		{
			GConfig->SetBool(ConfigSection, Overlay.Key, Actor->*Overlay.Flag, GEditorPerProjectIni);
		}
	}
}

// Tabs

FText FMapForgeMapTypeEditor::GetBaseToolkitName() const
{
	return LOCTEXT("ToolkitName", "MapForge Map Type");
}

void FMapForgeMapTypeEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	using namespace UE::MapForge::Editor::MapTypePrivate;
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu", "MapForge Map Type"));
	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	auto Register = [&](FName Id, const FText& Label, const TSharedPtr<SWidget>& Content, const TCHAR* Icon)
	{
		InTabManager->RegisterTabSpawner(Id, FOnSpawnTab::CreateLambda([Label, WeakContent = TWeakPtr<SWidget>(Content)](const FSpawnTabArgs&)
		{
			const TSharedPtr<SWidget> Pinned = WeakContent.Pin();
			return SNew(SDockTab).Label(Label)[Pinned ? Pinned.ToSharedRef() : SNullWidget::NullWidget];
		})).SetDisplayName(Label).SetGroup(WorkspaceMenuCategory.ToSharedRef()).SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), Icon));
	};
	Register(StackTabId, LOCTEXT("StackTab", "Realizers"), Stack, TEXT("Icons.Layout"));
	Register(PreviewTabId, LOCTEXT("PreviewTab", "Preview"), Preview, TEXT("LevelEditor.Tabs.Viewports"));
	Register(ProblemsTabId, LOCTEXT("ProblemsTab", "Problems"), ProblemsPanel, TEXT("Icons.Warning"));
	Register(RealizerTabId, LOCTEXT("RealizerTab", "Selected Realizer"), RealizerDetails, TEXT("LevelEditor.Tabs.Details"));
	Register(DetailsTabId, LOCTEXT("DetailsTab", "Map Type"), MapTypeDetails, TEXT("LevelEditor.Tabs.Details"));
}

void FMapForgeMapTypeEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	using namespace UE::MapForge::Editor::MapTypePrivate;
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
	for (const FName& Id : { StackTabId, PreviewTabId, ProblemsTabId, RealizerTabId, DetailsTabId })
	{
		InTabManager->UnregisterTabSpawner(Id);
	}
}

#undef LOCTEXT_NAMESPACE
