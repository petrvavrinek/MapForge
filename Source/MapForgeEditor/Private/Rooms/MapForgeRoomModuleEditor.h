#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "Toolkits/AssetEditorToolkit.h"

class IDetailsView;
class SMapForgeRoomIssueList;
class SMapForgeRoomModuleViewport;
class UMapForgeRoomModule;
struct FMapForgeRoomIssue;
struct FMapForgeRoomModuleEditState;
struct FPropertyChangedEvent;

/**
 * Asset editor for UMapForgeRoomModule: a 3D viewport with the prefab and the editable footprint, sockets and markers, the module's details, and a live
 * validation list.
 * The toolbar fits the footprint to the prefab, adds sockets and markers, reads markers from the prefab, and sets snapping.
 */
class FMapForgeRoomModuleEditor : public FAssetEditorToolkit, public FSelfRegisteringEditorUndoClient
{
public:
	static void OpenEditor(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeRoomModule* Module);

	virtual ~FMapForgeRoomModuleEditor() override;

	//~ FAssetEditorToolkit
	virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual FName GetToolkitFName() const override { return TEXT("MapForgeRoomModuleEditor"); }
	virtual FText GetBaseToolkitName() const override;
	virtual FString GetWorldCentricTabPrefix() const override { return TEXT("MapForgeRoomModule "); }
	virtual FLinearColor GetWorldCentricTabColorScale() const override { return FLinearColor(0.55f, 0.45f, 0.3f, 0.5f); }

	//~ FEditorUndoClient
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }

private:
	void Init(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeRoomModule* InModule);
	void ExtendToolbar();
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);
	/** Issues, viewport and (after structural edits) the details panel. */
	void OnModuleChanged(bool bRefreshDetails);
	void OnIssueClicked(const FMapForgeRoomIssue& Issue);

	void FitFootprintToPrefab();
	void AddSocket();
	void AddMarker();
	void RefreshMarkersFromPrefab();

	TWeakObjectPtr<UMapForgeRoomModule> Module;
	TSharedPtr<FMapForgeRoomModuleEditState> State;
	TSharedPtr<SMapForgeRoomModuleViewport> Viewport;
	TSharedPtr<IDetailsView> Details;
	TSharedPtr<SMapForgeRoomIssueList> IssueList;
	FDelegateHandle PropertyChangedHandle;
};
