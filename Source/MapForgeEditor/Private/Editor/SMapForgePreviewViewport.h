#pragma once

#include "CoreMinimal.h"
#include "PreviewScene.h"
#include "SEditorViewport.h"

class AMapForgePreviewActor;
class FMapForgePreviewViewportClient;
class UMapForgeGraph;
class UMapForgeMapType;

/**
 * Preview of the graph editor and the Map Type editor: a private preview scene with a transient AMapForgePreviewActor.
 * It generates either the edited graph (layout only) or a whole Map Type, whose scene is lit and can run every realizer, PCG included.
 * Seed / Reroll / Frame controls float over the viewport; the owning editor has the overlay settings.
 */
class SMapForgePreviewViewport : public SEditorViewport
{
public:
	SLATE_BEGIN_ARGS(SMapForgePreviewViewport) {}
	SLATE_END_ARGS()

	/** Set one of them. */
	void Construct(const FArguments& InArgs, UMapForgeGraph* InGraph, UMapForgeMapType* InMapType = nullptr);
	virtual ~SMapForgePreviewViewport() override;

	AMapForgePreviewActor* GetPreviewActor() const;

	/** Generates with the current seed. The camera frames the map after the first result. */
	void Generate();
	/** Frames the whole map. */
	void FrameMap();
	/** Sun shadows of the Map Type scene. Off for maps under a roof, which would be black seen from above. */
	void SetSunShadows(bool bCast);

	//~ SEditorViewport
	virtual void OnFocusViewportToSelection() override { FrameMap(); }

protected:
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	virtual void PopulateViewportOverlays(TSharedRef<SOverlay> Overlay) override;

private:
	FText GetStatusText() const;
	void OnPreviewGenerated(AMapForgePreviewActor* Actor, const struct FMapForgeGenerateResult& Result);

	TUniquePtr<FPreviewScene> PreviewScene;
	TSharedPtr<FMapForgePreviewViewportClient> ViewportClient;
	TWeakObjectPtr<AMapForgePreviewActor> PreviewActor;
	bool bFramedOnce = false;
	FDelegateHandle PreviewGeneratedHandle;
};
