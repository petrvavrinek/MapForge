#pragma once

#include "CoreMinimal.h"
#include "Debug/MapForgeOverlay.h"
#include "Subsystems/WorldSubsystem.h"

#include "MapForgeDebugOverlay.generated.h"

class AMapForgeInstance;
class APlayerController;
class UCanvas;
class ULineBatchComponent;

USTRUCT()
struct FMapForgeDebugOverlayEntry
{
	GENERATED_BODY()

	TWeakObjectPtr<AMapForgeInstance> Instance;

	UPROPERTY()
	TObjectPtr<ULineBatchComponent> Lines;

	/** The layout drawn (kept alive so a new layout never reuses its address unnoticed). */
	TSharedPtr<const FMapLayout> Layout;
	uint32 Signature = 0;
	bool bRealized = false;
	int32 LineCount = 0;
	TArray<FMapForgeOverlayLabel> Labels;
};

/**
 * Runtime layout overlay (MapForge.Debug.Overlay): draws every MapForge instance of a game world with the same builder as the editor preview, on this machine
 * only (server instances on the server, local copies on a client).
 * Rebuilt when an instance gets a new layout, finishes realizing or the MapForge.Debug.Overlay.* options change; hidden with its instance.
 * Labels are drawn on the canvas near the camera.
 * Not created in Shipping builds.
 */
UCLASS()
class MAPFORGE_API UMapForgeDebugOverlaySubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** One update, as every tick does (for tests). */
	void UpdateOverlay();

	/** Lines drawn for the instance (0 when it has no overlay). */
	int32 GetLineCount(const AMapForgeInstance* Instance) const;

	/** Labels of the instance's overlay. */
	TConstArrayView<FMapForgeOverlayLabel> GetLabels(const AMapForgeInstance* Instance) const;

	int32 GetOverlayCount() const { return Entries.Num(); }

private:
	void RemoveEntry(int32 Index);
	void Rebuild(FMapForgeDebugOverlayEntry& Entry, AMapForgeInstance& Instance, const FMapForgeOverlayOptions& Options);
	void DrawLabels(UCanvas* Canvas, APlayerController* PC);

	UPROPERTY(Transient)
	TArray<FMapForgeDebugOverlayEntry> Entries;

	FDelegateHandle DrawHandle;
};
