#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "MapType/MapForgeMapTypeValidation.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Widgets/Views/SListView.h"

class AMapForgePreviewActor;
class IDetailsView;
class SMapForgePreviewViewport;
class SMapForgeRealizerStack;
class UMapForgeGraph;
class UMapForgeMapType;
class UMapForgeRealizer;
struct FMapForgeGenerateResult;
struct FPropertyChangedEvent;
enum class EMapForgePreviewStage : uint8;

/**
 * Asset editor for UMapForgeMapType: the realizer stack, a 3D preview of the built map, the problems found, and the settings of the selected realizer and of
 * the Map Type.
 * The preview follows edits of the Map Type, its graph, its theme and the data assets they use.
 */
class FMapForgeMapTypeEditor : public FAssetEditorToolkit, public FSelfRegisteringEditorUndoClient
{
public:
	static void OpenEditor(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeMapType* MapType);

	virtual ~FMapForgeMapTypeEditor() override;

	//~ FAssetEditorToolkit
	virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual FName GetToolkitFName() const override { return TEXT("MapForgeMapTypeEditor"); }
	virtual FText GetBaseToolkitName() const override;
	virtual FString GetWorldCentricTabPrefix() const override { return TEXT("MapForgeMapType "); }
	virtual FLinearColor GetWorldCentricTabColorScale() const override { return FLinearColor(0.25f, 0.5f, 0.9f, 0.5f); }

	//~ FEditorUndoClient
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }

private:
	using FProblemPtr = TSharedPtr<UE::MapForge::Editor::FMapTypeProblem>;

	/** What the preview shows no longer matches the assets. */
	struct FStale
	{
		/** The graph or its values may have changed: generate if the compiled graph differs. */
		bool bGraph = false;
		/** Generate in any case. */
		bool bLayout = false;
		/** Realizers or theme: build the same layout again. */
		bool bContent = false;

		bool IsSet() const { return bGraph || bLayout || bContent; }
	};

	void Init(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeMapType* InMapType);
	void ExtendToolbar();
	TSharedRef<SWidget> MakeStageMenu();
	TSharedRef<SWidget> MakeOverlayMenu();
	TSharedRef<SWidget> MakeProblemsPanel();
	TSharedRef<class ITableRow> MakeProblemRow(FProblemPtr Problem, const TSharedRef<class STableViewBase>& Owner);

	bool Tick(float DeltaTime);
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);
	void OnObjectModified(UObject* Object);
	void OnPreviewGenerated(AMapForgePreviewActor* Actor, const FMapForgeGenerateResult& Result);
	void OnPreviewRealized(AMapForgePreviewActor* Actor);

	/** Something changed: validate and update the preview once edits pause. */
	void MarkStale(bool bGraph, bool bLayout, bool bContent);
	/** Updates the preview with the least work that covers what changed. */
	void UpdatePreview();
	void Generate();
	/** Changes whenever the Map Type would generate another layout from the same seed. 0 if the graph does not compile. */
	uint64 GetLayoutKey() const;

	void Validate();
	void ShowProblems();
	/** The graphs and data assets this Map Type generates from. */
	void FindSources();

	AMapForgePreviewActor* GetPreviewActor() const;
	void SetStage(EMapForgePreviewStage Stage);
	void LoadSettings();
	void SaveSettings() const;

	TWeakObjectPtr<UMapForgeMapType> MapType;
	TSharedPtr<SMapForgeRealizerStack> Stack;
	TSharedPtr<SMapForgePreviewViewport> Preview;
	TSharedPtr<IDetailsView> RealizerDetails;
	TSharedPtr<IDetailsView> MapTypeDetails;
	TSharedPtr<SWidget> ProblemsPanel;
	TSharedPtr<SListView<FProblemPtr>> ProblemList;

	/** Shown: those of the assets and those of the last run. */
	TArray<FProblemPtr> Problems;
	TArray<UE::MapForge::Editor::FMapTypeProblem> AssetProblems;
	TArray<UE::MapForge::Editor::FMapTypeProblem> GenerationProblems;
	TArray<UE::MapForge::Editor::FMapTypeProblem> RealizationProblems;
	int32 NumErrors = 0;
	int32 NumWarnings = 0;

	TSet<TWeakObjectPtr<const UObject>> Sources;
	FStale Stale;
	double LastChangeSeconds = 0.0;
	uint64 GeneratedKey = 0;
	bool bAutoUpdate = true;
	bool bValidatePending = false;

	FTSTicker::FDelegateHandle TickerHandle;
	FDelegateHandle PropertyChangedHandle;
	FDelegateHandle ModifiedHandle;
	FDelegateHandle GeneratedHandle;
	FDelegateHandle RealizedHandle;
};
