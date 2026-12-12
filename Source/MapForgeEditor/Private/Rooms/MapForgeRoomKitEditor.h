#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "GameplayTagContainer.h"
#include "Toolkits/AssetEditorToolkit.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STileView.h"

class IDetailsView;
class SMapForgeRoomIssueList;
class SMapForgeRoomKitPreview;
class UMapForgeRoomKit;
class UMapForgeRoomModule;
struct FMapForgeRoomIssue;
struct FPropertyChangedEvent;

/**
 * Asset editor for UMapForgeRoomKit: a gallery of the kit's modules (drop Room Modules from the Content Browser to add them, double-click to open one), a
 * summary of the socket sizes with their caps, the live validation list, a test assembly viewport and its settings, and the kit's details.
 */
class FMapForgeRoomKitEditor : public FAssetEditorToolkit, public FSelfRegisteringEditorUndoClient
{
public:
	static void OpenEditor(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeRoomKit* Kit);

	virtual ~FMapForgeRoomKitEditor() override;

	//~ FAssetEditorToolkit
	virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& InTabManager) override;
	virtual FName GetToolkitFName() const override { return TEXT("MapForgeRoomKitEditor"); }
	virtual FText GetBaseToolkitName() const override;
	virtual FString GetWorldCentricTabPrefix() const override { return TEXT("MapForgeRoomKit "); }
	virtual FLinearColor GetWorldCentricTabColorScale() const override { return FLinearColor(0.45f, 0.35f, 0.2f, 0.5f); }

	//~ FEditorUndoClient
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }

	/** One gallery tile: a module entry of the kit (Module null for an empty entry). */
	struct FModuleItem
	{
		int32 Index = INDEX_NONE;
		TWeakObjectPtr<UMapForgeRoomModule> Module;
		int32 Errors = 0;
		int32 Warnings = 0;
	};

	/** One row of the socket summary: a socket size used by the modules or named by a cap entry. */
	struct FSizeRow
	{
		FGameplayTag Size;
		int32 Sockets = 0;
		int32 Modules = 0;
		float MinWidth = 0.f;
		float MaxWidth = 0.f;
		int32 CapIndex = INDEX_NONE;
		bool bWallCap = false;
		bool bDoor = false;
	};

private:
	void Init(EToolkitMode::Type Mode, const TSharedPtr<IToolkitHost>& Host, UMapForgeRoomKit* InKit);
	void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);
	/** Gallery, socket summary and issues from the kit; reassembles the test dungeon when asked. */
	void Refresh(bool bAssemble);
	bool IsKitModule(const UObject* Object) const;

	TSharedRef<SWidget> MakeGalleryTab();
	TSharedRef<ITableRow> MakeModuleTile(TSharedPtr<FModuleItem> Item, const TSharedRef<STableViewBase>& Owner);
	TSharedPtr<SWidget> MakeGalleryContextMenu();
	void AddModules(TConstArrayView<UMapForgeRoomModule*> NewModules);
	void RemoveModuleEntry(int32 Index);

	TSharedRef<SWidget> MakeSocketsTab();
	void AddCapEntry(const FGameplayTag& Size);

	TSharedRef<SWidget> MakeSettingsTab();
	void OnIssueClicked(const FMapForgeRoomIssue& Issue);

	TWeakObjectPtr<UMapForgeRoomKit> Kit;
	TSharedPtr<IDetailsView> Details;
	TSharedPtr<IDetailsView> GrammarDetails;
	TSharedPtr<IDetailsView> PlacementDetails;
	TSharedPtr<SMapForgeRoomIssueList> IssueList;
	TSharedPtr<SMapForgeRoomKitPreview> Preview;

	TArray<TSharedPtr<FModuleItem>> ModuleItems;
	TSharedPtr<STileView<TSharedPtr<FModuleItem>>> Gallery;
	TArray<TSharedPtr<FSizeRow>> SizeRows;
	TSharedPtr<SListView<TSharedPtr<FSizeRow>>> SizeList;

	FDelegateHandle PropertyChangedHandle;
	bool bEditing = false;
};
