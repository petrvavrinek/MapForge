#pragma once

#include "CoreMinimal.h"
#include "Components/LineBatchComponent.h"
#include "Layout/MapForgeLayout.h"

/** What FMapForgeOverlayBuilder draws. Shared by the editor preview and the runtime overlay (MapForge.Debug.*). */
struct MAPFORGE_API FMapForgeOverlayOptions
{
	bool bBounds = true;
	bool bRegions = true;
	/** Heightfield grid coloured by height (or by Mask when set). */
	bool bHeightField = false;
	bool bPaths = true;
	bool bPOIs = true;
	bool bPortals = true;
	bool bAnchors = true;
	bool bLabels = true;

	/** Colours the heightfield grid by this mask (drawn even without bHeightField). None = height colours. */
	FName Mask;

	/** Max grid lines per axis of the heightfield overlay. */
	int32 HeightFieldResolution = 160;

	/** Overlays float this far above the heightfield, cm. */
	float HeightOffset = 60.f;

	float Thickness = 0.f;
	uint8 DepthPriority = SDPG_World;

	/** Anchors to draw instead of the layout's (e.g. AMapForgeInstance::GatherAnchors once realized). */
	const TArray<FMapAnchor>* AnchorsOverride = nullptr;

	/** Hash of every drawing option (not AnchorsOverride): tells when an overlay must be rebuilt. */
	uint32 GetSignature() const;
};

struct FMapForgeOverlayLabel
{
	FVector Location = FVector::ZeroVector;
	FString Text;
	FColor Color = FColor::White;
};

/**
 * Turns a layout into debug lines and labels in world space (layout coordinates are local to Transform).
 * The editor preview and the runtime overlay both draw with it, so they always show the same thing.
 */
class MAPFORGE_API FMapForgeOverlayBuilder
{
public:
	FMapForgeOverlayBuilder(const FMapLayout& InLayout, const FTransform& InTransform, const FMapForgeOverlayOptions& InOptions);

	/** Adds every layout element the options enable. */
	void BuildLayout();

	/** Line strip that follows the terrain (long segments are subdivided), HeightOffset above it. */
	void AddStrip(TConstArrayView<FVector2D> Points, bool bClosed, const FLinearColor& Color);

	/** A layout-local point on the terrain, ZOffset above it, in world space. */
	FVector ToWorld(const FVector2D& P, float ZOffset) const;

	void AddLabel(const FVector2D& P, const FString& Text, const FLinearColor& Color);

	TArray<FBatchedLine> Lines;
	TArray<FMapForgeOverlayLabel> Labels;

	static TArray<FVector2D> MakeCircle(const FVector2D& Center, double Radius, int32 Segments = 32);
	static FLinearColor HeightColor(float T);
	static FLinearColor MaskColor(float T);
	static FLinearColor TagColor(const FGameplayTag& Tag, uint8 Saturation = 200);
	static FLinearColor PathColor(const FGameplayTag& Type);
	static FLinearColor RegionColor(const FMapRegion& Region);
	static FString TagLeaf(const FGameplayTag& Tag);

private:
	void AddHeightField();
	void AddCross(const FVector2D& P, double Size, const FLinearColor& Color);

	const FMapLayout& Layout;
	FTransform Transform;
	const FMapForgeOverlayOptions& Options;
	double Step = 0.0;
};
