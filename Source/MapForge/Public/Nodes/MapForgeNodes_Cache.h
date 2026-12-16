#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeNode.h"

#include "MapForgeNodes_Cache.generated.h"

class UMapForgeGraph;

/**
 * Names a value so it can be reused anywhere in the graph without a long link: every Use Cached node with the same cache name outputs whatever is linked into
 * this node (like Save Cached Pose in an Animation Blueprint).
 * Graph-editing aid only: the compiler links the users straight to the source, so it costs nothing at generation.
 */
UCLASS(meta = (DisplayName = "Save Cached", MapForgeCategory = "Utility", MapForgeColor = "(R=0.08,G=0.30,B=0.30)"))
class MAPFORGE_API UMapForgeNode_SaveCached : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Name the Use Cached nodes refer to. Unique among the graph's Save Cached nodes. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cache")
	FName CacheName = TEXT("Cache");

	/** Type of the cached value. Set from the pin when the node is created by dragging from an output. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cache")
	EMapForgeDataType Type = EMapForgeDataType::Points;

	static const FName InputPinName;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
	virtual bool CanBindSetting(FName PropertyName) const override { return false; }
#if WITH_EDITOR
	virtual FText GetNodeDisplayName() const override;
	virtual FText GetNodeSubtitle() const override;
	virtual void PreEditChange(FProperty* PropertyAboutToChange) override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

private:
#if WITH_EDITORONLY_DATA
	/** Cache name before the current details-panel edit, so Use Cached nodes follow a rename. */
	FName NameBeforeEdit;
#endif
};

/** Outputs the value saved by the Save Cached node with the same cache name. Place as many as you like. */
UCLASS(meta = (DisplayName = "Use Cached", MapForgeCategory = "Utility", MapForgeColor = "(R=0.08,G=0.30,B=0.30)"))
class MAPFORGE_API UMapForgeNode_UseCached : public UMapForgeNode
{
	GENERATED_BODY()

public:
	/** Cache name of a Save Cached node in this graph. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Cache", meta = (GetOptions = "GetCacheNameOptions"))
	FName CacheName;

	/** Type of the referenced cache. Kept in step by the editor; the compiler uses the Save Cached node's type. */
	UPROPERTY(VisibleAnywhere, Category = "MapForge|Cache")
	EMapForgeDataType Type = EMapForgeDataType::None;

	static const FName OutputPinName;

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const override;
	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const override;
	virtual bool CanBindSetting(FName PropertyName) const override { return false; }

	UFUNCTION()
	TArray<FName> GetCacheNameOptions() const;

#if WITH_EDITOR
	virtual FText GetNodeDisplayName() const override;
	virtual FText GetNodeSubtitle() const override;
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};

namespace UE::MapForge
{
	/** The Save Cached node of the graph with this cache name (the first, if several), or null. */
	MAPFORGE_API const UMapForgeNode_SaveCached* FindSaveCached(const UMapForgeGraph& Graph, FName CacheName);

#if WITH_EDITOR
	/** Sets every Use Cached node's Type from its Save Cached node (Modify only on change). Returns true if any changed. */
	MAPFORGE_API bool RefreshUseCachedTypes(UMapForgeGraph& Graph);
#endif
}
