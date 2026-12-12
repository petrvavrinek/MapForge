#pragma once

#include "CoreMinimal.h"
#include "PreviewScene.h"
#include "SEditorViewport.h"

class AMapForgePreviewActor;
class FMapForgePreviewViewportClient;
class UMapForgeGraph;

/**
 * The graph editor's Preview tab: a private preview scene with a transient AMapForgePreviewActor that generates the edited graph.
 * Seed / Reroll / Frame controls float over the viewport; overlay settings are in Preview Settings.
 */
class SMapForgePreviewViewport : public SEditorViewport
{
public:
	SLATE_BEGIN_ARGS(SMapForgePreviewViewport) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UMapForgeGraph* InGraph);
	virtual ~SMapForgePreviewViewport() override;

	AMapForgePreviewActor* GetPreviewActor() const;

	/** Generates with the current seed. The camera frames the map after the first result. */
	void Generate();
	/** Frames the whole map. */
	void FrameMap();

	//~ SEditorViewport
	virtual void OnFocusViewportToSelection() override { FrameMap(); }

protected:
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	virtual void PopulateViewportOverlays(TSharedRef<SOverlay> Overlay) override;

private:
	FText GetStatusText() const;
	void OnPreviewGenerated(AMapForgePreviewActor* Actor, const struct FMapForgeGenerateResult& Result);

	FPreviewScene PreviewScene;
	TSharedPtr<FMapForgePreviewViewportClient> ViewportClient;
	TWeakObjectPtr<AMapForgePreviewActor> PreviewActor;
	bool bFramedOnce = false;
	FDelegateHandle PreviewGeneratedHandle;
};
