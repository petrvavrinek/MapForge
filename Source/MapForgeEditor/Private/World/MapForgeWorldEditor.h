#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "UObject/GCObject.h"

class IDetailsView;
class SMapForgeWorldView;
class UMapForgeWorldAsset;
class UMapForgeWorldSelection;
struct FPropertyChangedEvent;

/**
 * Asset editor for UMapForgeWorldAsset: the editable map network view, a Selection panel (the selected map with its side-area rules, or the selected link) and
 * the asset's full details.
 */
class FMapForgeWorldEditor : public FAssetEditorToolkit, public FSelfRegisteringEditorUndoClient, public FGCObject
{
public:
	static void OpenEditor(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeWorldAsset* Asset);

	virtual ~FMapForgeWorldEditor() override;

	//~ FAssetEditorToolkit
	virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual FName GetToolkitFName() const override { return TEXT("MapForgeWorldEditor"); }
	virtual FText GetBaseToolkitName() const override;
	virtual FString GetWorldCentricTabPrefix() const override { return TEXT("MapForgeWorld "); }
	virtual FLinearColor GetWorldCentricTabColorScale() const override { return FLinearColor(0.25f, 0.5f, 0.9f, 0.5f); }

	//~ FEditorUndoClient
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }

	//~ FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("FMapForgeWorldEditor"); }

private:
	void Init(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeWorldAsset* InAsset);
	/** World seed, side-area toggle, view actions (fit, arrange, snap) and the problem count. */
	void ExtendToolbar();
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);
	void OnSelectionChanged(FName Node, int32 LinkIndex);
	/** Reloads the Selection panel from the asset (after edits elsewhere or undo). */
	void ReloadSelection();
	bool IsSelectionPropertyVisible(const struct FPropertyAndParent& PropertyAndParent) const;

	TWeakObjectPtr<UMapForgeWorldAsset> Asset;
	TObjectPtr<UMapForgeWorldSelection> Selection;
	TSharedPtr<SMapForgeWorldView> View;
	TSharedPtr<IDetailsView> Details;
	TSharedPtr<IDetailsView> SelectionDetails;
	FDelegateHandle PropertyChangedHandle;
	bool bApplyingSelection = false;
};
