#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "GraphEditor.h"
#include "Graph/MapForgeDiagnostics.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "UObject/GCObject.h"

class AMapForgePreviewActor;
class IDetailsView;
class IMessageLogListing;
class SGraphEditor;
class SMapForgePalette;
class SMapForgePreviewViewport;
class SMapForgeVariables;
class UEdGraph;
class UEdGraphNode;
class UMapForgeEdGraph;
class UMapForgeGraph;
class UMapForgeNode;
class UMapForgeVariableProxy;
enum class ETransactionStateEventType : uint8;
struct FMapForgeGenerateResult;
struct FTransactionContext;

/**
 * Asset editor for UMapForgeGraph: node graph (a UMapForgeEdGraph mirror), node details, palette, variables, compiler results.
 * Compile and Generate Preview on the toolbar; selecting a node inspects it in the level's preview actors.
 */
class FMapForgeGraphEditor : public FAssetEditorToolkit, public FSelfRegisteringEditorUndoClient, public FGCObject
{
public:
	static void OpenEditor(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeGraph* Graph);
	/** The open editor showing this mirror graph, if any. */
	static TSharedPtr<FMapForgeGraphEditor> FindEditorForGraph(const UEdGraph* Graph);

	virtual ~FMapForgeGraphEditor() override;

	UMapForgeGraph* GetGraph() const { return Graph; }
	UMapForgeEdGraph* GetEdGraph() const { return EdGraph; }

	bool GetBoundsForSelectedNodes(FSlateRect& Rect, float Padding) const;
	int32 GetNumberOfSelectedNodes() const;

	/** Writes pending edits back, compiles, and shows the messages on the nodes and in Compiler Results. True without errors. */
	bool CompileGraph();

	/** Generates in the Preview tab, and with every preview actor in the level that uses this graph. */
	void GeneratePreview();

	//~ FAssetEditorToolkit
	virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual FName GetToolkitFName() const override;
	virtual FText GetBaseToolkitName() const override;
	virtual FString GetWorldCentricTabPrefix() const override;
	virtual FLinearColor GetWorldCentricTabColorScale() const override;
	virtual void OnClose() override;

	//~ FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("FMapForgeGraphEditor"); }

	//~ FEditorUndoClient
	virtual bool MatchesContext(const FTransactionContext& InContext, const TArray<TPair<UObject*, FTransactionObjectEvent>>& TransactionObjectContexts) const override;
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override;

private:
	enum class ECompileState : uint8 { Unknown, Good, Warning, Error };

	struct FNodeRunStats
	{
		double Milliseconds = 0.0;
		FString ResultSummary;
	};

	void Init(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeGraph* InGraph);
	void CreateWidgets();
	TSharedRef<SGraphEditor> CreateGraphEditorWidget();
	void BindCommands();
	void ExtendToolbar();

	TSharedRef<SDockTab> SpawnTab_Graph(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnTab_Details(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnTab_Palette(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnTab_Variables(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnTab_CompilerResults(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnTab_Preview(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnTab_PreviewSettings(const FSpawnTabArgs& Args);

	// Mirror <-> runtime
	/** True if the transaction being finalized recorded the mirror graph or one of its nodes. */
	bool TransactionTouchesMirror() const;
	void OnTransactionStateChanged(const FTransactionContext& Context, ETransactionStateEventType State);
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);
	void OnObjectPreSave(UObject* Object, FObjectPreSaveContext SaveContext);
	/** Rebuilds the mirror from the runtime graph, keeping the selection and the node annotations. */
	void RebuildMirrorKeepingSelection();
	void RequestCompile();
	void OnDeferredCompile();
	bool UsesSubgraph(const UMapForgeGraph* Other) const;

	// Annotations
	void ApplyNodeAnnotations();
	void FillCompilerResults();
	void JumpToNode(FGuid RuntimeGuid);
	void ApplyRunResult(const FMapForgeGenerateResult& Result, const FString& Source);
	void OnPreviewGenerated(AMapForgePreviewActor* Actor, const FMapForgeGenerateResult& Result);
	FSlateIcon GetCompileStatusIcon() const;

	// Preview / inspection
	/** The Preview tab's actor and every preview actor in the editor level that uses this graph. */
	TArray<AMapForgePreviewActor*> FindPreviewActors() const;
	AMapForgePreviewActor* GetOwnPreviewActor() const;
	/** Regenerates the Preview tab (not the level's actors, which regenerate on Generate Preview). */
	void RegenerateOwnPreview();
	void SetInspectedNode(const FGuid& RuntimeGuid);

	// Variables
	/** Shows a variable in the node details, or clears them if the id is invalid. */
	void OnVariableSelected(const FGuid& Id);
	/** Selects the nodes that use a variable. */
	void FindVariableUses(const FGuid& Id);
	/** The node shown in the details, if it is the only one. */
	UMapForgeNode* GetNodeInDetails() const;

	// Graph editor events and commands
	void OnSelectedNodesChanged(const TSet<UObject*>& NewSelection);
	void OnNodeTitleCommitted(const FText& NewText, ETextCommit::Type CommitInfo, UEdGraphNode* NodeBeingChanged);
	void OnNodeDoubleClicked(UEdGraphNode* Node);
	FGraphPanelSelectionSet GetSelectedNodes() const;
	void SelectAllNodes();
	void DeleteSelectedNodes();
	bool CanDeleteNodes() const;
	void CopySelectedNodes();
	bool CanCopyNodes() const;
	void CutSelectedNodes();
	void PasteNodes();
	void PasteNodesHere(const FVector2f& Location);
	bool CanPasteNodes() const;
	void DuplicateNodes();
	void CreateComment();
	void UndoAction();
	void RedoAction();

	TObjectPtr<UMapForgeGraph> Graph;
	TObjectPtr<UMapForgeEdGraph> EdGraph;
	TObjectPtr<UMapForgeVariableProxy> SelectedVariable;

	TSharedPtr<SGraphEditor> GraphEditor;
	TSharedPtr<IDetailsView> NodeDetails;
	TSharedPtr<SMapForgeVariables> Variables;
	TSharedPtr<SMapForgePalette> Palette;
	TSharedPtr<SMapForgePreviewViewport> PreviewViewport;
	TSharedPtr<IDetailsView> PreviewSettings;
	TSharedPtr<IMessageLogListing> CompilerResults;
	TSharedPtr<SWidget> CompilerResultsWidget;
	TSharedPtr<FUICommandList> GraphEditorCommands;

	bool bCompileScheduled = false;
	ECompileState CompileState = ECompileState::Unknown;
	TArray<FMapForgeDiagnostic> CompileDiagnostics;
	/** Warnings and errors of the last generation (cleared when the graph changes). */
	TArray<FMapForgeDiagnostic> RunDiagnostics;
	TMap<FGuid, FNodeRunStats> RunStats;
	FString RunSummary;
	FGuid InspectedNode;

	FDelegateHandle TransactionStateHandle;
	FDelegateHandle PropertyChangedHandle;
	FDelegateHandle PreSaveHandle;
	FDelegateHandle PreviewGeneratedHandle;

	static const FName GraphTabId;
	static const FName DetailsTabId;
	static const FName PaletteTabId;
	static const FName VariablesTabId;
	static const FName CompilerResultsTabId;
	static const FName PreviewTabId;
	static const FName PreviewSettingsTabId;
};
