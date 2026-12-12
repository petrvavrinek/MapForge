#pragma once

#include "CoreMinimal.h"
#include "PreviewScene.h"
#include "Rooms/MapForgeRoomKit.h"
#include "SEditorViewport.h"

class AActor;
class FMapForgeRoomModuleViewportClient;
class UMapForgeRoomModule;

/** What the Room Module editor has selected, its snapping settings and the module's current issues. */
struct FMapForgeRoomModuleEditState
{
	enum class EKind : uint8
	{
		None,
		/** Footprint point (and the edge from it to the next point). */
		Point,
		Socket,
		Marker
	};

	TWeakObjectPtr<UMapForgeRoomModule> Module;

	EKind SelectedKind = EKind::None;
	int32 SelectedIndex = INDEX_NONE;

	/** Snap dragged items to a grid (cm) and rotations to steps (degrees). */
	bool bGridSnap = true;
	float GridSize = 50.f;
	float RotationSnap = 15.f;
	/** Dragged sockets stay on the nearest footprint edge, facing out; sockets follow moved footprint points. */
	bool bSnapSocketsToEdges = true;

	TArray<FMapForgeRoomIssue> Issues;

	FSimpleMulticastDelegate OnSelectionChanged;
	/** The viewport changed the module (a drag ended, an item was added or removed). */
	FSimpleMulticastDelegate OnModuleEdited;

	void Select(EKind Kind, int32 Index);
	bool IsSelected(EKind Kind, int32 Index) const { return SelectedKind == Kind && SelectedIndex == Index; }
	/** False if the selection points past the module's arrays (after undo or edits in the details panel). */
	bool HasValidSelection() const;
	/** 0 = fine, 1 = warning, 2 = error. */
	int32 GetIssueLevel(EKind Kind, int32 Index) const;
	void RefreshIssues();
	FVector2D Snap(const FVector2D& P) const;
	double SnapYaw(double Yaw) const;

	void LoadSettings();
	void SaveSettings() const;

	/** Puts a socket on the nearest footprint edge, facing out. False if the footprint has no edge. */
	static bool SnapSocketToEdge(const UMapForgeRoomModule& Module, FMapForgeRoomSocket& Socket);
};

/**
 * The Room Module editor's viewport: the module's prefab in a private preview scene, with the footprint, the wall line,
 * the door sockets and the anchor markers drawn over it. Click to select; drag with the transform gizmo (W / E);
 * click an edge's midpoint handle to insert a footprint point; Delete removes the selected item.
 */
class SMapForgeRoomModuleViewport : public SEditorViewport
{
public:
	SLATE_BEGIN_ARGS(SMapForgeRoomModuleViewport) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<FMapForgeRoomModuleEditState>& InState);
	virtual ~SMapForgeRoomModuleViewport() override;

	/** Spawns the prefab again if the module's Prefab changed (or always, with bForce). */
	void RefreshPrefab(bool bForce = false);
	AActor* GetPrefabActor() const { return PrefabActor.Get(); }

	/** Frames the footprint and the prefab. */
	void FrameModule();
	/** Frames the selected item. */
	void FrameSelection();
	void Redraw();

	//~ SEditorViewport
	virtual void OnFocusViewportToSelection() override;

protected:
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	virtual void PopulateViewportOverlays(TSharedRef<SOverlay> Overlay) override;

private:
	FText GetSelectionText() const;
	void OnBlueprintCompiled();

	TSharedPtr<FMapForgeRoomModuleEditState> State;
	FPreviewScene PreviewScene;
	TSharedPtr<FMapForgeRoomModuleViewportClient> ViewportClient;
	TWeakObjectPtr<AActor> PrefabActor;
	TWeakObjectPtr<UClass> PrefabClass;
	FDelegateHandle BlueprintCompiledHandle;
};
