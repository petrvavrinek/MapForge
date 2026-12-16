#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Graph/MapForgeDiagnostics.h"
#include "Graph/MapForgeVariables.h"
#include "MapForgeTypes.h"

#include <atomic>

#include "MapForgePreviewActor.generated.h"

class AMapForgeInstance;
class ULineBatchComponent;
class UTextRenderComponent;
class UMapForgeGraph;
class UMapForgeMapType;
struct FMapForgeGenerateResult;

UENUM(BlueprintType)
enum class EMapForgePreviewStage : uint8
{
	/** Debug draw of the layout data only. */
	LayoutOnly UMETA(DisplayName = "Layout only"),
	/** Layout overlays plus the Terrain realizer. */
	Terrain,
	/** Layout overlays plus every realizer of the Map Type's stack. */
	Full
};

/**
 * Editor preview of a Map Type + seed, using the runtime generation and realization code.
 * Generates asynchronously; the Terrain / Full stages realize the layout into a transient AMapForgeInstance attached to this actor (unbudgeted in the editor).
 * Nothing it creates is saved or dirties the level, and none of it is copied into PIE: with bGenerateOnBeginPlay the PIE copy regenerates the same seed itself.
 */
UCLASS(hidecategories = (Rendering, Physics, Collision, HLOD, Input, Replication, Networking, Cooking, LOD, DataLayers, WorldPartition))
class MAPFORGE_API AMapForgePreviewActor : public AActor
{
	GENERATED_BODY()

public:
	AMapForgePreviewActor();

	UFUNCTION(CallInEditor, Category = "MapForge|Preview")
	void Generate();

	/** New random seed, then Generate. */
	UFUNCTION(CallInEditor, Category = "MapForge|Preview")
	void Reroll();

	UFUNCTION(CallInEditor, Category = "MapForge|Preview")
	void Clear();

	/** Builds the last layout again with the Map Type's current realizers and theme, without generating it. */
	void RealizeAgain();

	/** Draws the overlays again after their settings changed. */
	void RedrawOverlays() { Redraw(); }

	/**
	 * Starts Play In Editor in this level with this Map Type and seed: only this preview generates there (other preview actors stay idle), realizes everything,
	 * and the players start at the layout's PlayerStart.
	 * Needs the MapForge editor module.
	 */
	UFUNCTION(CallInEditor, Category = "MapForge|Preview", meta = (DisplayName = "Play This Seed"))
	void PlayThisSeed();

	/** Logs every portal, POI, path and anchor of the last layout (id, type, position, area level). */
	UFUNCTION(CallInEditor, Category = "MapForge|Preview")
	void PrintLayoutSummary();

	UPROPERTY(EditAnywhere, Category = "MapForge|Preview")
	TObjectPtr<UMapForgeMapType> MapType;

	UPROPERTY(EditAnywhere, Category = "MapForge|Preview")
	int32 Seed = 1;

	/** Applied after the Map Type's own overrides. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Preview")
	FMapForgeVariableOverrides VariableOverrides;

	/** Layout only = debug overlays. Terrain / Full also realize the layout with the Map Type's realizer stack. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Preview")
	EMapForgePreviewStage Stage = EMapForgePreviewStage::LayoutOnly;

	/**
	 * In PIE / game worlds: generate this seed at BeginPlay and realize it at Stage, budgeted like at runtime.
	 * Lets you walk the generated terrain (editor previews are never copied into PIE).
	 */
	UPROPERTY(EditAnywhere, Category = "MapForge|Preview")
	bool bGenerateOnBeginPlay = true;

	/**
	 * In game worlds: once realization finished, move every player's pawn to the layout's PlayerStart anchor (the pawn usually spawns before the terrain and
	 * its collision exist).
	 */
	UPROPERTY(EditAnywhere, Category = "MapForge|Preview")
	bool bPlacePlayersAtStart = true;

	/** Realization budget in game worlds, ms per frame (the editor preview is unbudgeted). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Preview", meta = (ClampMin = "0"))
	float PlayBudgetMilliseconds = 12.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	bool bDrawBounds = true;

	/** Debug points emitted by nodes (e.g. Poisson Points). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	bool bDrawPoints = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	bool bDrawRegions = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	bool bDrawHeightField = true;

	/** Debug shapes of other categories (e.g. the Connect graph). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	bool bDrawOtherDebugShapes = false;

	/** Paths coloured by type, with their width as edge lines. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	bool bDrawPaths = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	bool bDrawPOIs = true;

	/** Pads with an arrow pointing into the map. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	bool bDrawPortals = true;

	/** Anchors with their radius. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	bool bDrawAnchors = true;

	/** Text labels for portals, POIs and anchors (tag + area level). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	bool bDrawLabels = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays", meta = (ClampMin = "50"))
	float LabelSize = 600.f;

	/** Colours the heightfield grid by this mask instead of by height (None = height). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays", meta = (GetOptions = "GetMaskNames"))
	FName OverlayMask;

	/** Max grid lines per axis for the heightfield overlay (the grid is subsampled above this). */
	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays", meta = (ClampMin = "8", ClampMax = "1024"))
	int32 HeightFieldDrawResolution = 160;

	/** Overlays float this far above the heightfield, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays")
	float OverlayHeightOffset = 60.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|Overlays", meta = (ClampMin = "0"))
	float LineThickness = 0.f;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Status")
	FString Status;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Status")
	FString LayoutHash;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Status")
	int32 Attempts = 0;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Status")
	float TotalMilliseconds = 0.f;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Status")
	TArray<FString> NodeTimings;

	/**
	 * Per-realizer prepare / apply / async timings of the last realization, a summary line, and (after Generate) the wall time from Generate to fully realized
	 * against the 3 s budget.
	 */
	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Status")
	TArray<FString> RealizerTimings;

	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Status")
	TArray<FString> Messages;

	/**
	 * The overlay element last clicked in the viewport (portal, POI, anchor, room, path or region): id, tags, area level and the graph node that made it.
	 * Answers "why is this camp here?".
	 */
	UPROPERTY(VisibleInstanceOnly, Transient, Category = "MapForge|Status", meta = (MultiLine = true))
	FString SelectedElement;

	UFUNCTION()
	TArray<FName> GetMaskNames() const;

	/** The graph this preview generates (the graph override, else its Map Type's graph), or null. */
	UMapForgeGraph* GetPreviewGraph() const;

	/**
	 * Generates this graph instead of the Map Type's (the graph editor's own preview).
	 * The Map Type's parameter overrides and attempts still apply when its graph is this one.
	 * Null returns to the Map Type.
	 */
	void SetGraphOverride(UMapForgeGraph* InGraph);

	/**
	 * Selects the overlay element nearest to a world-space ray (a viewport click): fills SelectedElement and highlights the element.
	 * Returns false (and clears the selection) if nothing is close.
	 */
	bool PickOverlayElement(const FVector& RayOrigin, const FVector& RayDirection);

	void ClearSelectedElement();

	/** The instance holding the realized content, or null (Layout only, or nothing generated). */
	AMapForgeInstance* GetInstance() const { return Instance; }

	/** Result of the last finished generation, or null. */
	TSharedPtr<const FMapForgeGenerateResult> GetLastResult() const { return LastResult; }

	/**
	 * Graph editor "inspect node": draws only that node's output (debug shapes of the last generation).
	 * An invalid GUID returns to the normal overlays.
	 */
	void SetInspectedNode(const FGuid& NodeGuid);
	const FGuid& GetInspectedNode() const { return InspectedNode; }

#if WITH_EDITOR
	/** Broadcast on the game thread when any preview actor finishes a generation (also failed ones). */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnPreviewGenerated, AMapForgePreviewActor* /*Actor*/, const FMapForgeGenerateResult& /*Result*/);
	static FOnPreviewGenerated OnPreviewGenerated;

	/** Broadcast on the game thread when a preview actor's realization finished. GetInstance()->GetStats() has its timings and messages. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnPreviewRealized, AMapForgePreviewActor* /*Actor*/);
	static FOnPreviewRealized OnPreviewRealized;

	/** Bound by the MapForge editor module: starts the "Play this seed" PIE session. */
	DECLARE_DELEGATE_OneParam(FOnPlaySeedRequested, AMapForgePreviewActor* /*Actor*/);
	static FOnPlaySeedRequested OnPlaySeedRequested;

	/**
	 * While a "Play this seed" session runs: path of the editor preview actor that asked (without PIE prefix).
	 * Its PIE copy generates; every other preview actor skips BeginPlay generation.
	 * Empty otherwise.
	 */
	static FString PlaySeedActorPath;
#endif

	virtual void BeginPlay() override;
	virtual void Destroyed() override;
	virtual void BeginDestroy() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	virtual void PostEditMove(bool bFinished) override;
#endif

private:
	void OnGenerationComplete(int32 RequestId, TSharedRef<FMapForgeGenerateResult> Result);
	void CancelPending();

	/** Realizes the last layout at Stage (or removes the instance for Layout only). */
	void Realize();
	void DestroyInstance();
	void OnInstanceRealized(AMapForgeInstance* InInstance);
	void Redraw();

	void ClearLabels();
	void AddLabel(const FVector& WorldLocation, const FString& Text, const FColor& Color);

	UPROPERTY(Transient, DuplicateTransient)
	TObjectPtr<ULineBatchComponent> Overlay;

	UPROPERTY(Transient, DuplicateTransient)
	TArray<TObjectPtr<UTextRenderComponent>> Labels;

	UPROPERTY(Transient)
	TObjectPtr<UMapForgeGraph> GraphOverride;

	UPROPERTY(Transient, DuplicateTransient)
	TObjectPtr<AMapForgeInstance> Instance;

	/** Status line of the last generation, before realization notes are appended. */
	FString GenerationStatus;

	/** When Generate was called (0 when the current realization did not start from Generate). */
	double GenerateStartSeconds = 0.0;

	TSharedPtr<FMapForgeGenerateResult> LastResult;
	FGuid InspectedNode;
	FMapForgeId SelectedElementId;
	TSharedPtr<std::atomic<bool>> PendingCancel;
	int32 LatestRequestId = 0;
};
