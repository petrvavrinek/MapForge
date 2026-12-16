#include "Editor/MapForgeGraphEditor.h"

#include "EdGraphNode_Comment.h"
#include "EdGraphUtilities.h"
#include "Editor.h"
#include "Editor/SMapForgePalette.h"
#include "Editor/SMapForgePreviewViewport.h"
#include "Editor/TransBuffer.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Commands/Commands.h"
#include "Framework/Commands/GenericCommands.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeEdGraph.h"
#include "Graph/MapForgeEdGraphNode.h"
#include "Graph/MapForgeEdGraphSchema.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "GraphEditorActions.h"
#include "HAL/PlatformApplicationMisc.h"
#include "IDetailsView.h"
#include "IMessageLogListing.h"
#include "Logging/TokenizedMessage.h"
#include "MapForgeEditorModule.h"
#include "MessageLogModule.h"
#include "Misc/ITransaction.h"
#include "Misc/TransactionObjectEvent.h"
#include "Modules/ModuleManager.h"
#include "Nodes/MapForgeNodes_Cache.h"
#include "Nodes/MapForgeNodes_Subgraph.h"
#include "Preview/MapForgePreviewActor.h"
#include "PropertyEditorModule.h"
#include "SNodePanel.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "TimerManager.h"
#include "UObject/ObjectSaveContext.h"
#include "Variables/MapForgeVariableEditing.h"
#include "Variables/SMapForgeVariables.h"
#include "Widgets/Docking/SDockTab.h"

#define LOCTEXT_NAMESPACE "MapForgeGraphEditor"

const FName FMapForgeGraphEditor::GraphTabId(TEXT("MapForgeGraphEditor_Graph"));
const FName FMapForgeGraphEditor::DetailsTabId(TEXT("MapForgeGraphEditor_Details"));
const FName FMapForgeGraphEditor::PaletteTabId(TEXT("MapForgeGraphEditor_Palette"));
const FName FMapForgeGraphEditor::VariablesTabId(TEXT("MapForgeGraphEditor_Variables"));
const FName FMapForgeGraphEditor::CompilerResultsTabId(TEXT("MapForgeGraphEditor_CompilerResults"));
const FName FMapForgeGraphEditor::PreviewTabId(TEXT("MapForgeGraphEditor_Preview"));
const FName FMapForgeGraphEditor::PreviewSettingsTabId(TEXT("MapForgeGraphEditor_PreviewSettings"));

namespace UE::MapForge::Editor::Private
{
	class FGraphEditorCommands : public TCommands<FGraphEditorCommands>
	{
	public:
		FGraphEditorCommands()
			: TCommands<FGraphEditorCommands>(TEXT("MapForgeGraphEditor"), LOCTEXT("CommandsContext", "MapForge Graph Editor"), NAME_None, FAppStyle::GetAppStyleSetName())
		{
		}

		virtual void RegisterCommands() override
		{
			UI_COMMAND(Compile, "Compile", "Validate the graph: pin types, links, cycles, variables. Errors and warnings appear on the nodes.", EUserInterfaceActionType::Button, FInputChord(EKeys::F7));
			UI_COMMAND(GeneratePreview, "Generate Preview", "Generate in the Preview tab and with every MapForge preview actor in the current level that uses this graph. Select a node to inspect its output. The Preview tab also regenerates after every change.", EUserInterfaceActionType::Button, FInputChord());
		}

		TSharedPtr<FUICommandInfo> Compile;
		TSharedPtr<FUICommandInfo> GeneratePreview;
	};

	TArray<TWeakPtr<FMapForgeGraphEditor>>& OpenEditors()
	{
		static TArray<TWeakPtr<FMapForgeGraphEditor>> Editors;
		return Editors;
	}

	EMessageSeverity::Type ToMessageSeverity(EMapForgeSeverity Severity)
	{
		switch (Severity)
		{
		case EMapForgeSeverity::Error: return EMessageSeverity::Error;
		case EMapForgeSeverity::Warning: return EMessageSeverity::Warning;
		default: return EMessageSeverity::Info;
		}
	}
}

// Lifetime

void FMapForgeGraphEditor::OpenEditor(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeGraph* Graph)
{
	TSharedRef<FMapForgeGraphEditor> Editor = MakeShared<FMapForgeGraphEditor>();
	Editor->Init(Mode, Host, Graph);
	UE::MapForge::Editor::Private::OpenEditors().Add(Editor);
}

TSharedPtr<FMapForgeGraphEditor> FMapForgeGraphEditor::FindEditorForGraph(const UEdGraph* InGraph)
{
	for (const TWeakPtr<FMapForgeGraphEditor>& Weak : UE::MapForge::Editor::Private::OpenEditors())
	{
		const TSharedPtr<FMapForgeGraphEditor> Editor = Weak.Pin();
		if (Editor && InGraph && Editor->EdGraph == InGraph)
		{
			return Editor;
		}
	}
	return nullptr;
}

FMapForgeGraphEditor::~FMapForgeGraphEditor()
{
	UE::MapForge::Editor::Private::OpenEditors().RemoveAll([this](const TWeakPtr<FMapForgeGraphEditor>& Weak) { return !Weak.IsValid() || Weak.Pin().Get() == this; });

	if (UTransBuffer* TransBuffer = GEditor ? Cast<UTransBuffer>(GEditor->Trans) : nullptr)
	{
		TransBuffer->OnTransactionStateChanged().Remove(TransactionStateHandle);
	}
	FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);
	FCoreUObjectDelegates::OnObjectPreSave.Remove(PreSaveHandle);
	AMapForgePreviewActor::OnPreviewGenerated.Remove(PreviewGeneratedHandle);
}

void FMapForgeGraphEditor::Init(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeGraph* InGraph)
{
	Graph = InGraph;
	Graph->SetFlags(RF_Transactional);
	// Repairs assets saved while deleting a node left its links behind.
	if (const int32 Removed = Graph->RemoveDanglingLinks())
	{
		UE_LOG(LogMapForgeEditor, Warning, TEXT("%s: removed %d link(s) to nodes that no longer exist. Save the graph to keep the fix."), *Graph->GetName(), Removed);
	}

	// Transient (never saved) and transactional (graph editor operations record it, so transactions can be matched).
	EdGraph = NewObject<UMapForgeEdGraph>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	EdGraph->Init(Graph);

	FGraphEditorCommands::Register();
	UE::MapForge::Editor::Private::FGraphEditorCommands::Register();
	BindCommands();
	CreateWidgets();

	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("Standalone_MapForgeGraphEditor_Layout_v3")
	->AddArea
	(
		FTabManager::NewPrimaryArea()->SetOrientation(Orient_Horizontal)
		->Split
		(
			FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)->SetSizeCoefficient(0.15f)
			->Split(FTabManager::NewStack()->SetSizeCoefficient(0.6f)->AddTab(PaletteTabId, ETabState::OpenedTab))
			->Split(FTabManager::NewStack()->SetSizeCoefficient(0.4f)->AddTab(VariablesTabId, ETabState::OpenedTab))
		)
		->Split
		(
			FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)->SetSizeCoefficient(0.5f)
			->Split(FTabManager::NewStack()->SetSizeCoefficient(0.8f)->SetHideTabWell(true)->AddTab(GraphTabId, ETabState::OpenedTab))
			->Split(FTabManager::NewStack()->SetSizeCoefficient(0.2f)->AddTab(CompilerResultsTabId, ETabState::OpenedTab))
		)
		->Split
		(
			FTabManager::NewSplitter()->SetOrientation(Orient_Vertical)->SetSizeCoefficient(0.35f)
			->Split(FTabManager::NewStack()->SetSizeCoefficient(0.5f)->AddTab(PreviewTabId, ETabState::OpenedTab))
			->Split(FTabManager::NewStack()->SetSizeCoefficient(0.5f)
				->AddTab(DetailsTabId, ETabState::OpenedTab)
				->AddTab(PreviewSettingsTabId, ETabState::OpenedTab)
				->SetForegroundTab(DetailsTabId))
		)
	);

	InitAssetEditor(Mode, Host, TEXT("MapForgeGraphEditorApp"), Layout, /*bCreateDefaultStandaloneMenu*/ true, /*bCreateDefaultToolbar*/ true, Graph);
	ExtendToolbar();
	RegenerateMenusAndToolbars();

	if (UTransBuffer* TransBuffer = Cast<UTransBuffer>(GEditor->Trans))
	{
		TransactionStateHandle = TransBuffer->OnTransactionStateChanged().AddSP(this, &FMapForgeGraphEditor::OnTransactionStateChanged);
	}
	PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &FMapForgeGraphEditor::OnObjectPropertyChanged);
	PreSaveHandle = FCoreUObjectDelegates::OnObjectPreSave.AddSP(this, &FMapForgeGraphEditor::OnObjectPreSave);
	PreviewGeneratedHandle = AMapForgePreviewActor::OnPreviewGenerated.AddSP(this, &FMapForgeGraphEditor::OnPreviewGenerated);

	if (CompileGraph())
	{
		RegenerateOwnPreview();
	}
}

void FMapForgeGraphEditor::OnClose()
{
	SetInspectedNode(FGuid());
	FAssetEditorToolkit::OnClose();
}

void FMapForgeGraphEditor::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(Graph);
	Collector.AddReferencedObject(EdGraph);
	Collector.AddReferencedObject(SelectedVariable);
}

FName FMapForgeGraphEditor::GetToolkitFName() const
{
	return TEXT("MapForgeGraphEditor");
}

FText FMapForgeGraphEditor::GetBaseToolkitName() const
{
	return LOCTEXT("AppLabel", "MapForge Graph Editor");
}

FString FMapForgeGraphEditor::GetWorldCentricTabPrefix() const
{
	return LOCTEXT("WorldCentricTabPrefix", "MapForge ").ToString();
}

FLinearColor FMapForgeGraphEditor::GetWorldCentricTabColorScale() const
{
	return FLinearColor(0.15f, 0.65f, 0.35f, 0.5f);
}

// Widgets and tabs

void FMapForgeGraphEditor::CreateWidgets()
{
	GraphEditor = CreateGraphEditorWidget();

	FPropertyEditorModule& PropertyModule = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");

	FDetailsViewArgs NodeArgs;
	NodeArgs.bHideSelectionTip = true;
	NodeArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	NodeDetails = PropertyModule.CreateDetailView(NodeArgs);

	SelectedVariable = NewObject<UMapForgeVariableProxy>(GetTransientPackage(), NAME_None, RF_Transient);
	SelectedVariable->Graph = Graph;
	NodeDetails->RegisterInstancedCustomPropertyLayout(UMapForgeVariableProxy::StaticClass(),
		FOnGetDetailCustomizationInstance::CreateLambda([] { return MakeShared<FMapForgeVariableDetails>(); }));
	NodeDetails->SetExtensionHandler(MakeShared<UE::MapForge::Editor::FSettingBindingExtension>([this] { return GetNodeInDetails(); }));

	Variables = SNew(SMapForgeVariables, Graph)
		.OnVariableSelected(this, &FMapForgeGraphEditor::OnVariableSelected)
		.OnFindUses(this, &FMapForgeGraphEditor::FindVariableUses);

	Palette = SNew(SMapForgePalette);

	PreviewViewport = SNew(SMapForgePreviewViewport, Graph);

	FDetailsViewArgs PreviewArgs;
	PreviewArgs.bHideSelectionTip = true;
	PreviewArgs.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	PreviewSettings = PropertyModule.CreateDetailView(PreviewArgs);
	PreviewSettings->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda([](const FPropertyAndParent& PropertyAndParent)
	{
		// The preview actor's own MapForge settings; the Map Type (replaced by this graph) and actor properties are hidden.
		const FProperty* Top = PropertyAndParent.ParentProperties.Num() > 0 ? PropertyAndParent.ParentProperties.Last() : &PropertyAndParent.Property;
		if (Top->GetOwnerClass() != AMapForgePreviewActor::StaticClass())
		{
			return false;
		}
		const FName Name = Top->GetFName();
		return Name != GET_MEMBER_NAME_CHECKED(AMapForgePreviewActor, MapType) && Name != GET_MEMBER_NAME_CHECKED(AMapForgePreviewActor, Stage);
	}));
	PreviewSettings->SetObject(PreviewViewport->GetPreviewActor());

	FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
	FMessageLogInitializationOptions LogOptions;
	LogOptions.bShowPages = false;
	LogOptions.bShowFilters = true;
	LogOptions.bAllowClear = false;
	CompilerResults = MessageLogModule.CreateLogListing(TEXT("MapForgeGraphCompiler"), LogOptions);
	CompilerResultsWidget = MessageLogModule.CreateLogListingWidget(CompilerResults.ToSharedRef());
}

TSharedRef<SGraphEditor> FMapForgeGraphEditor::CreateGraphEditorWidget()
{
	FGraphAppearanceInfo Appearance;
	Appearance.CornerText = LOCTEXT("CornerText", "MAPFORGE");

	SGraphEditor::FGraphEditorEvents Events;
	Events.OnSelectionChanged = SGraphEditor::FOnSelectionChanged::CreateSP(this, &FMapForgeGraphEditor::OnSelectedNodesChanged);
	Events.OnTextCommitted = FOnNodeTextCommitted::CreateSP(this, &FMapForgeGraphEditor::OnNodeTitleCommitted);
	Events.OnNodeDoubleClicked = FSingleNodeEvent::CreateSP(this, &FMapForgeGraphEditor::OnNodeDoubleClicked);

	return SNew(SGraphEditor)
		.AdditionalCommands(GraphEditorCommands)
		.IsEditable(true)
		.Appearance(Appearance)
		.GraphToEdit(EdGraph)
		.GraphEvents(Events)
		.AutoExpandActionMenu(true)
		.ShowGraphStateOverlay(false);
}

void FMapForgeGraphEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	WorkspaceMenuCategory = InTabManager->AddLocalWorkspaceMenuCategory(LOCTEXT("WorkspaceMenu", "MapForge Graph Editor"));
	const TSharedRef<FWorkspaceItem> Category = WorkspaceMenuCategory.ToSharedRef();

	FAssetEditorToolkit::RegisterTabSpawners(InTabManager);

	InTabManager->RegisterTabSpawner(GraphTabId, FOnSpawnTab::CreateSP(this, &FMapForgeGraphEditor::SpawnTab_Graph))
		.SetDisplayName(LOCTEXT("GraphTab", "Graph"))
		.SetGroup(Category)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "GraphEditor.EventGraph_16x"));
	InTabManager->RegisterTabSpawner(DetailsTabId, FOnSpawnTab::CreateSP(this, &FMapForgeGraphEditor::SpawnTab_Details))
		.SetDisplayName(LOCTEXT("DetailsTab", "Details"))
		.SetGroup(Category)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));
	InTabManager->RegisterTabSpawner(PaletteTabId, FOnSpawnTab::CreateSP(this, &FMapForgeGraphEditor::SpawnTab_Palette))
		.SetDisplayName(LOCTEXT("PaletteTab", "Palette"))
		.SetGroup(Category)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Kismet.Tabs.Palette"));
	InTabManager->RegisterTabSpawner(VariablesTabId, FOnSpawnTab::CreateSP(this, &FMapForgeGraphEditor::SpawnTab_Variables))
		.SetDisplayName(LOCTEXT("VariablesTab", "Variables"))
		.SetGroup(Category)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Kismet.Tabs.Variables"));
	InTabManager->RegisterTabSpawner(PreviewTabId, FOnSpawnTab::CreateSP(this, &FMapForgeGraphEditor::SpawnTab_Preview))
		.SetDisplayName(LOCTEXT("PreviewTab", "Preview"))
		.SetGroup(Category)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Viewports"));
	InTabManager->RegisterTabSpawner(PreviewSettingsTabId, FOnSpawnTab::CreateSP(this, &FMapForgeGraphEditor::SpawnTab_PreviewSettings))
		.SetDisplayName(LOCTEXT("PreviewSettingsTab", "Preview Settings"))
		.SetGroup(Category)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "LevelEditor.Tabs.Details"));
	InTabManager->RegisterTabSpawner(CompilerResultsTabId, FOnSpawnTab::CreateSP(this, &FMapForgeGraphEditor::SpawnTab_CompilerResults))
		.SetDisplayName(LOCTEXT("CompilerResultsTab", "Compiler Results"))
		.SetGroup(Category)
		.SetIcon(FSlateIcon(FAppStyle::GetAppStyleSetName(), "Kismet.Tabs.CompilerResults"));
}

void FMapForgeGraphEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager)
{
	FAssetEditorToolkit::UnregisterTabSpawners(InTabManager);
	InTabManager->UnregisterTabSpawner(GraphTabId);
	InTabManager->UnregisterTabSpawner(DetailsTabId);
	InTabManager->UnregisterTabSpawner(PaletteTabId);
	InTabManager->UnregisterTabSpawner(VariablesTabId);
	InTabManager->UnregisterTabSpawner(CompilerResultsTabId);
	InTabManager->UnregisterTabSpawner(PreviewTabId);
	InTabManager->UnregisterTabSpawner(PreviewSettingsTabId);
}

TSharedRef<SDockTab> FMapForgeGraphEditor::SpawnTab_Graph(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab).Label(LOCTEXT("GraphTab", "Graph"))[GraphEditor.ToSharedRef()];
}

TSharedRef<SDockTab> FMapForgeGraphEditor::SpawnTab_Details(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab).Label(LOCTEXT("DetailsTab", "Details"))[NodeDetails.ToSharedRef()];
}

TSharedRef<SDockTab> FMapForgeGraphEditor::SpawnTab_Palette(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab).Label(LOCTEXT("PaletteTab", "Palette"))[Palette.ToSharedRef()];
}

TSharedRef<SDockTab> FMapForgeGraphEditor::SpawnTab_Variables(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab).Label(LOCTEXT("VariablesTab", "Variables"))[Variables.ToSharedRef()];
}

TSharedRef<SDockTab> FMapForgeGraphEditor::SpawnTab_Preview(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab).Label(LOCTEXT("PreviewTab", "Preview"))[PreviewViewport.ToSharedRef()];
}

TSharedRef<SDockTab> FMapForgeGraphEditor::SpawnTab_PreviewSettings(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab).Label(LOCTEXT("PreviewSettingsTab", "Preview Settings"))[PreviewSettings.ToSharedRef()];
}

TSharedRef<SDockTab> FMapForgeGraphEditor::SpawnTab_CompilerResults(const FSpawnTabArgs& Args)
{
	return SNew(SDockTab).Label(LOCTEXT("CompilerResultsTab", "Compiler Results"))[CompilerResultsWidget.ToSharedRef()];
}

void FMapForgeGraphEditor::BindCommands()
{
	const UE::MapForge::Editor::Private::FGraphEditorCommands& Commands = UE::MapForge::Editor::Private::FGraphEditorCommands::Get();

	ToolkitCommands->MapAction(Commands.Compile, FExecuteAction::CreateLambda([this] { CompileGraph(); }));
	ToolkitCommands->MapAction(Commands.GeneratePreview, FExecuteAction::CreateSP(this, &FMapForgeGraphEditor::GeneratePreview));
	ToolkitCommands->MapAction(FGenericCommands::Get().Undo, FExecuteAction::CreateSP(this, &FMapForgeGraphEditor::UndoAction));
	ToolkitCommands->MapAction(FGenericCommands::Get().Redo, FExecuteAction::CreateSP(this, &FMapForgeGraphEditor::RedoAction));

	GraphEditorCommands = MakeShared<FUICommandList>();
	GraphEditorCommands->MapAction(FGenericCommands::Get().SelectAll, FExecuteAction::CreateSP(this, &FMapForgeGraphEditor::SelectAllNodes));
	GraphEditorCommands->MapAction(FGenericCommands::Get().Delete,
		FExecuteAction::CreateSP(this, &FMapForgeGraphEditor::DeleteSelectedNodes), FCanExecuteAction::CreateSP(this, &FMapForgeGraphEditor::CanDeleteNodes));
	GraphEditorCommands->MapAction(FGenericCommands::Get().Copy,
		FExecuteAction::CreateSP(this, &FMapForgeGraphEditor::CopySelectedNodes), FCanExecuteAction::CreateSP(this, &FMapForgeGraphEditor::CanCopyNodes));
	GraphEditorCommands->MapAction(FGenericCommands::Get().Cut,
		FExecuteAction::CreateSP(this, &FMapForgeGraphEditor::CutSelectedNodes), FCanExecuteAction::CreateSP(this, &FMapForgeGraphEditor::CanCopyNodes));
	GraphEditorCommands->MapAction(FGenericCommands::Get().Paste,
		FExecuteAction::CreateSP(this, &FMapForgeGraphEditor::PasteNodes), FCanExecuteAction::CreateSP(this, &FMapForgeGraphEditor::CanPasteNodes));
	GraphEditorCommands->MapAction(FGenericCommands::Get().Duplicate,
		FExecuteAction::CreateSP(this, &FMapForgeGraphEditor::DuplicateNodes), FCanExecuteAction::CreateSP(this, &FMapForgeGraphEditor::CanCopyNodes));
	GraphEditorCommands->MapAction(FGenericCommands::Get().Rename,
		FExecuteAction::CreateLambda([this]
		{
			const FGraphPanelSelectionSet Selection = GetSelectedNodes();
			if (Selection.Num() == 1)
			{
				if (UEdGraphNode* Node = Cast<UEdGraphNode>(*Selection.CreateConstIterator()))
				{
					GraphEditor->IsNodeTitleVisible(Node, /*bRequestRename*/ true);
				}
			}
		}),
		FCanExecuteAction::CreateLambda([this]
		{
			const FGraphPanelSelectionSet Selection = GetSelectedNodes();
			const UEdGraphNode* Node = Selection.Num() == 1 ? Cast<UEdGraphNode>(*Selection.CreateConstIterator()) : nullptr;
			return Node && Node->GetCanRenameNode();
		}));
	GraphEditorCommands->MapAction(FGraphEditorCommands::Get().CreateComment, FExecuteAction::CreateSP(this, &FMapForgeGraphEditor::CreateComment));
}

void FMapForgeGraphEditor::ExtendToolbar()
{
	TSharedPtr<FExtender> Extender = MakeShared<FExtender>();
	Extender->AddToolBarExtension(TEXT("Asset"), EExtensionHook::After, GetToolkitCommands(),
		FToolBarExtensionDelegate::CreateLambda([this](FToolBarBuilder& Builder)
		{
			const UE::MapForge::Editor::Private::FGraphEditorCommands& Commands = UE::MapForge::Editor::Private::FGraphEditorCommands::Get();
			Builder.BeginSection(TEXT("MapForge"));
			Builder.AddToolBarButton(Commands.Compile, NAME_None, TAttribute<FText>(), TAttribute<FText>(),
				TAttribute<FSlateIcon>::CreateSP(this, &FMapForgeGraphEditor::GetCompileStatusIcon));
			Builder.AddToolBarButton(Commands.GeneratePreview, NAME_None, TAttribute<FText>(), TAttribute<FText>(),
				FSlateIcon(FAppStyle::GetAppStyleSetName(), "PlayWorld.PlayInViewport"));
			Builder.EndSection();
		}));
	AddToolbarExtender(Extender);
}

FSlateIcon FMapForgeGraphEditor::GetCompileStatusIcon() const
{
	switch (CompileState)
	{
	case ECompileState::Good: return FSlateIcon(FAppStyle::GetAppStyleSetName(), "Kismet.Status.Good");
	case ECompileState::Warning: return FSlateIcon(FAppStyle::GetAppStyleSetName(), "Kismet.Status.Warning");
	case ECompileState::Error: return FSlateIcon(FAppStyle::GetAppStyleSetName(), "Kismet.Status.Error");
	default: return FSlateIcon(FAppStyle::GetAppStyleSetName(), "Kismet.Status.Unknown");
	}
}

// Mirror <-> runtime

bool FMapForgeGraphEditor::TransactionTouchesMirror() const
{
	if (!GUndo || !EdGraph)
	{
		return false;
	}
	if (GUndo->ContainsObject(EdGraph))
	{
		return true;
	}
	for (const UEdGraphNode* Node : EdGraph->Nodes)
	{
		if (Node && GUndo->ContainsObject(Node))
		{
			return true;
		}
	}
	return false;
}

void FMapForgeGraphEditor::OnTransactionStateChanged(const FTransactionContext& Context, ETransactionStateEventType State)
{
	// Mirror edits are written to the runtime graph before the transaction closes, so they share its undo step.
	if (State == ETransactionStateEventType::PreTransactionFinalized && TransactionTouchesMirror())
	{
		if (EdGraph->SyncToRuntime())
		{
			RunDiagnostics.Reset();
			RequestCompile();
		}
	}
}

void FMapForgeGraphEditor::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	// Undo/redo applies both graphs; PostUndo rebuilds once everything is restored.
	if (GIsTransacting || !Object || !Graph || Event.ChangeType == EPropertyChangeType::Interactive)
	{
		return;
	}

	if (Object == GetOwnPreviewActor())
	{
		// Overlay settings only redraw (the actor does that itself); seed and variables need a new generation.
		const FName Name = Event.GetMemberPropertyName();
		if (Name == GET_MEMBER_NAME_CHECKED(AMapForgePreviewActor, Seed) || Name == GET_MEMBER_NAME_CHECKED(AMapForgePreviewActor, VariableOverrides))
		{
			RegenerateOwnPreview();
		}
		return;
	}

	const bool bOwnGraph = Object == Graph || Object->IsIn(Graph);
	if (bOwnGraph)
	{
		// Details panel or Variables panel edit: pins, titles or subgraph references may have changed.
		RebuildMirrorKeepingSelection();
		Variables->Refresh();
		RunDiagnostics.Reset();
		RequestCompile();
		return;
	}

	// Another graph changed: Subgraph nodes running it may have new pins.
	const UMapForgeGraph* OtherGraph = Cast<UMapForgeGraph>(Object);
	if (!OtherGraph)
	{
		OtherGraph = Object->GetTypedOuter<UMapForgeGraph>();
	}
	if (OtherGraph && OtherGraph != Graph && UsesSubgraph(OtherGraph))
	{
		RebuildMirrorKeepingSelection();
		RequestCompile();
	}
}

void FMapForgeGraphEditor::OnObjectPreSave(UObject* Object, FObjectPreSaveContext SaveContext)
{
	if (Object == Graph && !SaveContext.IsProceduralSave())
	{
		// Compile on save: messages land on the nodes; saving is never blocked.
		CompileGraph();
	}
}

bool FMapForgeGraphEditor::UsesSubgraph(const UMapForgeGraph* Other) const
{
	for (const UMapForgeNode* Node : Graph->Nodes)
	{
		if (Node && Node->GetSubgraph() == Other)
		{
			return true;
		}
	}
	return false;
}

void FMapForgeGraphEditor::RebuildMirrorKeepingSelection()
{
	TSet<FGuid> Selected;
	for (UObject* Object : GetSelectedNodes())
	{
		if (const UMapForgeEdGraphNode* Node = Cast<UMapForgeEdGraphNode>(Object))
		{
			if (Node->RuntimeNode) { Selected.Add(Node->RuntimeNode->GetNodeGuid()); }
		}
		else if (const UEdGraphNode* Comment = Cast<UEdGraphNode_Comment>(Object))
		{
			Selected.Add(Comment->NodeGuid);
		}
	}

	if (GraphEditor)
	{
		GraphEditor->ClearSelectionSet();
	}
	EdGraph->RebuildFromRuntime();
	ApplyNodeAnnotations();

	if (GraphEditor)
	{
		for (UEdGraphNode* Node : EdGraph->Nodes)
		{
			const UMapForgeEdGraphNode* MapForgeNode = Cast<UMapForgeEdGraphNode>(Node);
			const FGuid Guid = MapForgeNode && MapForgeNode->RuntimeNode ? MapForgeNode->RuntimeNode->GetNodeGuid() : Node->NodeGuid;
			if (Selected.Contains(Guid))
			{
				GraphEditor->SetNodeSelection(Node, true);
			}
		}
	}
}

void FMapForgeGraphEditor::RequestCompile()
{
	if (!bCompileScheduled && GEditor)
	{
		bCompileScheduled = true;
		GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateSP(this, &FMapForgeGraphEditor::OnDeferredCompile));
	}
}

void FMapForgeGraphEditor::OnDeferredCompile()
{
	bCompileScheduled = false;
	if (CompileGraph())
	{
		// Live preview: every graph change regenerates the Preview tab (a newer request cancels a running one).
		RegenerateOwnPreview();
	}
}

bool FMapForgeGraphEditor::MatchesContext(const FTransactionContext& InContext, const TArray<TPair<UObject*, FTransactionObjectEvent>>& TransactionObjectContexts) const
{
	for (const TPair<UObject*, FTransactionObjectEvent>& Pair : TransactionObjectContexts)
	{
		const UObject* Object = Pair.Key;
		if (Object && (Object == Graph || Object->IsIn(Graph) || Object == EdGraph || Object->IsIn(EdGraph)))
		{
			return true;
		}
	}
	return false;
}

void FMapForgeGraphEditor::PostUndo(bool bSuccess)
{
	// The runtime graph is the source of truth: rebuild the mirror from the restored state.
	RebuildMirrorKeepingSelection();
	NodeDetails->ForceRefresh();
	Variables->Refresh();
	RunDiagnostics.Reset();
	RequestCompile();
	FSlateApplication::Get().DismissAllMenus();
}

void FMapForgeGraphEditor::PostRedo(bool bSuccess)
{
	PostUndo(bSuccess);
}

void FMapForgeGraphEditor::UndoAction()
{
	GEditor->UndoTransaction();
}

void FMapForgeGraphEditor::RedoAction()
{
	GraphEditor->ClearSelectionSet();
	GEditor->RedoTransaction();
}

// Compile, annotations, results

bool FMapForgeGraphEditor::CompileGraph()
{
	CompileDiagnostics.Reset();
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(CompileDiagnostics);

	CompileState = !Compiled.IsValid() || UE::MapForge::HasErrors(CompileDiagnostics) ? ECompileState::Error
		: CompileDiagnostics.ContainsByPredicate([](const FMapForgeDiagnostic& D) { return D.Severity == EMapForgeSeverity::Warning; }) ? ECompileState::Warning
		: ECompileState::Good;

	ApplyNodeAnnotations();
	FillCompilerResults();
	return Compiled.IsValid();
}

void FMapForgeGraphEditor::ApplyNodeAnnotations()
{
	struct FNodeMessages
	{
		EMapForgeSeverity Severity = EMapForgeSeverity::Info;
		TArray<FString> Lines;
	};
	TMap<FGuid, FNodeMessages> ByNode;
	auto Collect = [&ByNode](const TArray<FMapForgeDiagnostic>& Diagnostics)
	{
		for (const FMapForgeDiagnostic& D : Diagnostics)
		{
			if (D.NodeGuid.IsValid() && D.Severity != EMapForgeSeverity::Info)
			{
				FNodeMessages& Messages = ByNode.FindOrAdd(D.NodeGuid);
				Messages.Severity = FMath::Max(Messages.Severity, D.Severity);
				Messages.Lines.AddUnique(D.Attempt == INDEX_NONE ? D.Message : FString::Printf(TEXT("(attempt %d) %s"), D.Attempt, *D.Message));
			}
		}
	};
	Collect(CompileDiagnostics);
	Collect(RunDiagnostics);

	for (UMapForgeEdGraphNode* Node : EdGraph->GetMapForgeNodes())
	{
		const FGuid Guid = Node->RuntimeNode->GetNodeGuid();

		const FNodeRunStats* Stats = RunStats.Find(Guid);
		Node->bHasRunStats = Stats != nullptr;
		Node->LastMilliseconds = Stats ? Stats->Milliseconds : 0.0;
		Node->LastResultSummary = Stats ? Stats->ResultSummary : FString();

		const FNodeMessages* Messages = ByNode.Find(Guid);
		Node->bHasCompilerMessage = Messages != nullptr;
		Node->ErrorType = !Messages ? EMessageSeverity::Info
			: Messages->Severity == EMapForgeSeverity::Error ? EMessageSeverity::Error : EMessageSeverity::Warning;
		Node->ErrorMsg = Messages ? FString::Join(Messages->Lines, TEXT("\n")) : FString();
	}

	if (GraphEditor)
	{
		GraphEditor->NotifyGraphChanged();
	}
}

void FMapForgeGraphEditor::FillCompilerResults()
{
	using namespace UE::MapForge::Editor::Private;

	TArray<TSharedRef<FTokenizedMessage>> Messages;
	auto Add = [this, &Messages](const FMapForgeDiagnostic& D, const FText& Prefix)
	{
		TSharedRef<FTokenizedMessage> Message = FTokenizedMessage::Create(ToMessageSeverity(D.Severity));
		if (D.NodeGuid.IsValid())
		{
			const FText Title = FText::FromString(D.NodeTitle.IsEmpty() ? D.NodeGuid.ToString() : D.NodeTitle);
			Message->AddToken(FActionToken::Create(Title, LOCTEXT("JumpToNode", "Show this node in the graph"),
				FOnActionTokenExecuted::CreateSP(this, &FMapForgeGraphEditor::JumpToNode, D.NodeGuid)));
		}
		const FString Attempt = D.Attempt == INDEX_NONE ? FString() : FString::Printf(TEXT("(attempt %d) "), D.Attempt);
		Message->AddToken(FTextToken::Create(FText::Format(LOCTEXT("MessageText", "{0}{1}{2}"), Prefix, FText::FromString(Attempt), FText::FromString(D.Message))));
		Messages.Add(Message);
	};

	for (const FMapForgeDiagnostic& D : CompileDiagnostics)
	{
		Add(D, FText::GetEmpty());
	}
	if (CompileState == ECompileState::Good)
	{
		Messages.Add(FTokenizedMessage::Create(EMessageSeverity::Info, LOCTEXT("CompiledOK", "Compiled without errors or warnings.")));
	}
	if (!RunSummary.IsEmpty())
	{
		Messages.Add(FTokenizedMessage::Create(EMessageSeverity::Info, FText::FromString(RunSummary)));
	}
	for (const FMapForgeDiagnostic& D : RunDiagnostics)
	{
		Add(D, LOCTEXT("RunPrefix", "[Generate] "));
	}

	CompilerResults->ClearMessages();
	CompilerResults->AddMessages(Messages);
}

void FMapForgeGraphEditor::JumpToNode(FGuid RuntimeGuid)
{
	if (UMapForgeEdGraphNode* Node = EdGraph->FindNodeByGuid(RuntimeGuid))
	{
		GraphEditor->JumpToNode(Node, /*bRequestRename*/ false, /*bSelectNode*/ true);
	}
}

void FMapForgeGraphEditor::ApplyRunResult(const FMapForgeGenerateResult& Result, const FString& Source)
{
	RunStats.Reset();
	for (const FMapForgeNodeTiming& Timing : Result.NodeTimings)
	{
		RunStats.Add(Timing.NodeGuid, { Timing.Milliseconds, Timing.ResultSummary });
	}

	RunDiagnostics.Reset();
	for (const FMapForgeDiagnostic& D : Result.Diagnostics)
	{
		if (D.Severity != EMapForgeSeverity::Info)
		{
			RunDiagnostics.Add(D);
		}
	}

	RunSummary = FString::Printf(TEXT("Generate (%s): %s, %d attempt(s), %.1f ms."), *Source,
		UE::MapForge::GenerateStatusToString(Result.Status), Result.Attempts, Result.TotalMilliseconds);

	ApplyNodeAnnotations();
	FillCompilerResults();
}

void FMapForgeGraphEditor::OnPreviewGenerated(AMapForgePreviewActor* Actor, const FMapForgeGenerateResult& Result)
{
	if (Actor && Actor->GetPreviewGraph() == Graph)
	{
		ApplyRunResult(Result, Actor == GetOwnPreviewActor() ? FString::Printf(TEXT("Preview tab, seed %d"), Actor->Seed) : Actor->GetActorNameOrLabel());
	}
}

// Preview

TArray<AMapForgePreviewActor*> FMapForgeGraphEditor::FindPreviewActors() const
{
	TArray<AMapForgePreviewActor*> Actors;
	if (AMapForgePreviewActor* Own = GetOwnPreviewActor())
	{
		Actors.Add(Own);
	}
	UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (World)
	{
		for (TActorIterator<AMapForgePreviewActor> It(World); It; ++It)
		{
			if (It->GetPreviewGraph() == Graph)
			{
				Actors.Add(*It);
			}
		}
	}
	return Actors;
}

void FMapForgeGraphEditor::SetInspectedNode(const FGuid& RuntimeGuid)
{
	InspectedNode = RuntimeGuid;
	for (AMapForgePreviewActor* Actor : FindPreviewActors())
	{
		Actor->SetInspectedNode(RuntimeGuid);
	}
}

AMapForgePreviewActor* FMapForgeGraphEditor::GetOwnPreviewActor() const
{
	return PreviewViewport ? PreviewViewport->GetPreviewActor() : nullptr;
}

void FMapForgeGraphEditor::RegenerateOwnPreview()
{
	AMapForgePreviewActor* Own = GetOwnPreviewActor();
	if (!Own || Graph->IsSubgraph())
	{
		return;
	}
	Own->SetInspectedNode(InspectedNode);
	Own->Generate(); // Results arrive through OnPreviewGenerated.
}

void FMapForgeGraphEditor::GeneratePreview()
{
	if (!CompileGraph())
	{
		RunSummary = TEXT("Generate: not started, the graph has compile errors.");
		FillCompilerResults();
		return;
	}
	if (Graph->IsSubgraph())
	{
		RunSummary = TEXT("Generate: subgraphs run only inside a Subgraph node. Generate a graph that uses this one.");
		FillCompilerResults();
		return;
	}

	for (AMapForgePreviewActor* Actor : FindPreviewActors())
	{
		Actor->SetInspectedNode(InspectedNode);
		Actor->Generate(); // Results arrive through OnPreviewGenerated.
	}
}

// Selection and editing

FGraphPanelSelectionSet FMapForgeGraphEditor::GetSelectedNodes() const
{
	return GraphEditor ? GraphEditor->GetSelectedNodes() : FGraphPanelSelectionSet();
}

int32 FMapForgeGraphEditor::GetNumberOfSelectedNodes() const
{
	return GetSelectedNodes().Num();
}

bool FMapForgeGraphEditor::GetBoundsForSelectedNodes(FSlateRect& Rect, float Padding) const
{
	return GraphEditor && GraphEditor->GetBoundsForSelectedNodes(Rect, Padding);
}

void FMapForgeGraphEditor::OnSelectedNodesChanged(const TSet<UObject*>& NewSelection)
{
	TArray<UObject*> Objects;
	FGuid Inspect;
	int32 NumMapForgeNodes = 0;
	for (UObject* Object : NewSelection)
	{
		if (const UMapForgeEdGraphNode* Node = Cast<UMapForgeEdGraphNode>(Object))
		{
			if (Node->RuntimeNode)
			{
				Objects.Add(Node->RuntimeNode);
				Inspect = Node->RuntimeNode->GetNodeGuid();
				++NumMapForgeNodes;
			}
		}
		else
		{
			Objects.Add(Object); // Comments: colour, text, font size.
		}
	}
	if (Objects.IsEmpty() && SelectedVariable->Id.IsValid())
	{
		Objects.Add(SelectedVariable); // Rebuilding the mirror clears the selection too: keep showing the variable being edited.
	}
	else if (!Objects.IsEmpty())
	{
		SelectedVariable->Id.Invalidate();
		Variables->ClearSelection();
	}
	NodeDetails->SetObjects(Objects);

	// Inspect node: the level's preview actors draw only this node's output.
	SetInspectedNode(NumMapForgeNodes == 1 ? Inspect : FGuid());
}

void FMapForgeGraphEditor::OnVariableSelected(const FGuid& Id)
{
	SelectedVariable->Id = Id;
	GraphEditor->ClearSelectionSet();
	if (Id.IsValid())
	{
		NodeDetails->SetObject(SelectedVariable, /*bForceRefresh*/ true);
	}
	else
	{
		NodeDetails->SetObject(nullptr);
	}
}

void FMapForgeGraphEditor::FindVariableUses(const FGuid& Id)
{
	TArray<FMapForgeVariableUse> Uses;
	Graph->FindVariableUses(Id, Uses);
	GraphEditor->ClearSelectionSet();
	for (const FMapForgeVariableUse& Use : Uses)
	{
		if (UMapForgeEdGraphNode* Node = EdGraph->FindNodeByGuid(Use.Node->GetNodeGuid()))
		{
			GraphEditor->SetNodeSelection(Node, true);
		}
	}
	if (!Uses.IsEmpty())
	{
		GraphEditor->ZoomToFit(/*bOnlySelection*/ true);
	}
}

UMapForgeNode* FMapForgeGraphEditor::GetNodeInDetails() const
{
	const TArray<TWeakObjectPtr<UObject>>& Objects = NodeDetails->GetSelectedObjects();
	return Objects.Num() == 1 ? Cast<UMapForgeNode>(Objects[0].Get()) : nullptr;
}

void FMapForgeGraphEditor::OnNodeTitleCommitted(const FText& NewText, ETextCommit::Type CommitInfo, UEdGraphNode* NodeBeingChanged)
{
	if (NodeBeingChanged)
	{
		const FScopedTransaction Transaction(LOCTEXT("RenameNode", "Rename Node"));
		NodeBeingChanged->Modify();
		NodeBeingChanged->OnRenameNode(NewText.ToString());
	}
}

void FMapForgeGraphEditor::OnNodeDoubleClicked(UEdGraphNode* Node)
{
	const UMapForgeEdGraphNode* MapForgeNode = Cast<UMapForgeEdGraphNode>(Node);
	if (const UMapForgeNode_UseCached* Use = MapForgeNode ? Cast<UMapForgeNode_UseCached>(MapForgeNode->RuntimeNode) : nullptr)
	{
		// Like Use Cached Pose: double-click jumps to the node that saves the value.
		if (const UMapForgeNode_SaveCached* Save = EdGraph->FindSaveCached(Use->CacheName))
		{
			JumpToNode(Save->GetNodeGuid());
		}
		return;
	}
	const UMapForgeGraph* Subgraph = MapForgeNode && MapForgeNode->RuntimeNode ? MapForgeNode->RuntimeNode->GetSubgraph() : nullptr;
	if (Subgraph)
	{
		GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(const_cast<UMapForgeGraph*>(Subgraph));
	}
}

void FMapForgeGraphEditor::SelectAllNodes()
{
	GraphEditor->SelectAllNodes();
}

bool FMapForgeGraphEditor::CanDeleteNodes() const
{
	for (UObject* Object : GetSelectedNodes())
	{
		const UEdGraphNode* Node = Cast<UEdGraphNode>(Object);
		if (Node && Node->CanUserDeleteNode())
		{
			return true;
		}
	}
	return false;
}

void FMapForgeGraphEditor::DeleteSelectedNodes()
{
	const FScopedTransaction Transaction(LOCTEXT("DeleteNodes", "Delete MapForge Nodes"));
	EdGraph->Modify();

	const FGraphPanelSelectionSet Selection = GetSelectedNodes();
	GraphEditor->ClearSelectionSet();
	for (UObject* Object : Selection)
	{
		UEdGraphNode* Node = Cast<UEdGraphNode>(Object);
		if (Node && Node->CanUserDeleteNode())
		{
			Node->Modify();
			for (UEdGraphPin* Pin : Node->Pins)
			{
				for (UEdGraphPin* Linked : Pin->LinkedTo)
				{
					if (Linked) { Linked->GetOwningNode()->Modify(); }
				}
			}
			Node->DestroyNode();
		}
	}
}

bool FMapForgeGraphEditor::CanCopyNodes() const
{
	for (UObject* Object : GetSelectedNodes())
	{
		const UEdGraphNode* Node = Cast<UEdGraphNode>(Object);
		if (Node && Node->CanDuplicateNode())
		{
			return true;
		}
	}
	return false;
}

void FMapForgeGraphEditor::CopySelectedNodes()
{
	const FGraphPanelSelectionSet Selection = GetSelectedNodes();
	for (UObject* Object : Selection)
	{
		if (UEdGraphNode* Node = Cast<UEdGraphNode>(Object))
		{
			Node->PrepareForCopying();
		}
	}

	FString Text;
	FEdGraphUtilities::ExportNodesToText(Selection, Text);
	FPlatformApplicationMisc::ClipboardCopy(*Text);

	for (UObject* Object : Selection)
	{
		if (UMapForgeEdGraphNode* Node = Cast<UMapForgeEdGraphNode>(Object))
		{
			Node->PostCopyNode();
		}
	}
}

void FMapForgeGraphEditor::CutSelectedNodes()
{
	CopySelectedNodes();
	DeleteSelectedNodes();
}

bool FMapForgeGraphEditor::CanPasteNodes() const
{
	FString Text;
	FPlatformApplicationMisc::ClipboardPaste(Text);
	return FEdGraphUtilities::CanImportNodesFromText(EdGraph, Text);
}

void FMapForgeGraphEditor::PasteNodes()
{
	PasteNodesHere(FVector2f(GraphEditor->GetPasteLocation2f()));
}

void FMapForgeGraphEditor::PasteNodesHere(const FVector2f& Location)
{
	const FScopedTransaction Transaction(LOCTEXT("PasteNodes", "Paste MapForge Nodes"));
	EdGraph->Modify();
	GraphEditor->ClearSelectionSet();

	FString Text;
	FPlatformApplicationMisc::ClipboardPaste(Text);
	TSet<UEdGraphNode*> Pasted;
	FEdGraphUtilities::ImportNodesFromText(EdGraph, Text, Pasted);

	FVector2f Average = FVector2f::ZeroVector;
	for (const UEdGraphNode* Node : Pasted)
	{
		Average += FVector2f(Node->NodePosX, Node->NodePosY);
	}
	if (Pasted.Num() > 0)
	{
		Average /= float(Pasted.Num());
	}

	for (UEdGraphNode* Node : Pasted)
	{
		if (UMapForgeEdGraphNode* MapForgeNode = Cast<UMapForgeEdGraphNode>(Node))
		{
			UMapForgeNode* RuntimeNode = MapForgeNode->RuntimeNode;
			if (!RuntimeNode)
			{
				// The node class no longer exists.
				EdGraph->RemoveNode(Node);
				continue;
			}
			// A pasted node is a new node: new identity, unique name. SyncToRuntime moves it into the runtime graph.
			RuntimeNode->RegenerateGuid();
			if (UMapForgeEdGraph::UsesNodeName(*RuntimeNode))
			{
				const FString Base = RuntimeNode->GetNodeName().IsNone() ? UMapForgeEdGraph::MakeBaseNodeName(*RuntimeNode) : RuntimeNode->GetNodeName().ToString();
				RuntimeNode->SetNodeName(EdGraph->MakeUniqueNodeName(Base, RuntimeNode));
			}
			else if (UMapForgeNode_SaveCached* Save = Cast<UMapForgeNode_SaveCached>(RuntimeNode))
			{
				// Cache names stay unique; pasted Use Cached nodes keep reading the cache they named.
				Save->CacheName = EdGraph->MakeUniqueCacheName(Save->CacheName.IsNone() ? TEXT("Cache") : Save->CacheName.ToString(), Save);
			}
		}

		Node->NodePosX = FMath::RoundToInt32(Node->NodePosX - Average.X + Location.X);
		Node->NodePosY = FMath::RoundToInt32(Node->NodePosY - Average.Y + Location.Y);
		Node->SnapToGrid(SNodePanel::GetSnapGridSize());
		Node->CreateNewGuid();
		GraphEditor->SetNodeSelection(Node, true);
	}

	EdGraph->NotifyGraphChanged();
}

void FMapForgeGraphEditor::DuplicateNodes()
{
	CopySelectedNodes();
	PasteNodes();
}

void FMapForgeGraphEditor::CreateComment()
{
	FMapForgeSchemaAction_NewComment Action;
	Action.PerformAction(EdGraph, nullptr, FVector2f(GraphEditor->GetPasteLocation2f()));
}

#undef LOCTEXT_NAMESPACE
