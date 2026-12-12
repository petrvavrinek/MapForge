#pragma once

#include "CoreMinimal.h"
#include "Layout/MapForgeLayout.h"
#include "PreviewScene.h"
#include "SEditorViewport.h"
#include "UObject/GCObject.h"

class AActor;
class FMapForgeRoomKitPreviewClient;
class UMapForgeGraph;
class UMapForgeNode_PlaceRoomModules;
class UMapForgeNode_RoomGrammar;
class UMapForgeRoomKit;

/**
 * The Room Kit editor's Test Assembly tab: runs a transient Room Grammar -> Place Room Modules graph on the kit with a seed, then spawns every room's prefab,
 * the wall caps in unused sockets and the door frames (as the Room Kit realizer does, without theme overrides) in a private preview scene, with the placed
 * footprints and sockets drawn over them.
 */
class SMapForgeRoomKitPreview : public SEditorViewport, public FGCObject
{
public:
	SLATE_BEGIN_ARGS(SMapForgeRoomKitPreview) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMapForgeRoomKit* InKit);
	virtual ~SMapForgeRoomKitPreview() override;

	/** Generates with the current seed and rebuilds the scene. */
	void Assemble();
	void FrameDungeon();

	/** The settings the Assembly Settings tab edits. */
	UMapForgeNode_RoomGrammar* GetGrammar() const { return Grammar; }
	UMapForgeNode_PlaceRoomModules* GetPlacement() const { return Placement; }

	/** Regenerate whenever the kit, its modules or the settings change. */
	bool bAutoAssemble = true;

	//~ SEditorViewport
	virtual void OnFocusViewportToSelection() override { FrameDungeon(); }

	//~ FGCObject
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override;
	virtual FString GetReferencerName() const override { return TEXT("SMapForgeRoomKitPreview"); }

protected:
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	virtual void PopulateViewportOverlays(TSharedRef<SOverlay> Overlay) override;

private:
	void BuildGraph();
	void ClearSpawned();
	void SpawnPieces();
	AActor* SpawnPiece(const TSoftClassPtr<AActor>& Class, const FTransform& Transform);

	TWeakObjectPtr<UMapForgeRoomKit> Kit;
	TObjectPtr<UMapForgeGraph> Graph;
	TObjectPtr<UMapForgeNode_RoomGrammar> Grammar;
	TObjectPtr<UMapForgeNode_PlaceRoomModules> Placement;

	FPreviewScene PreviewScene;
	TSharedPtr<FMapForgeRoomKitPreviewClient> ViewportClient;
	TArray<TWeakObjectPtr<AActor>> Spawned;

	int32 Seed = 1;
	bool bShowPrefabs = true;
	bool bFramedOnce = false;
	FText Status;
	/** The last successful placement (drawn by the client). */
	FMapRoomGraph Rooms;

	friend class FMapForgeRoomKitPreviewClient;
};
