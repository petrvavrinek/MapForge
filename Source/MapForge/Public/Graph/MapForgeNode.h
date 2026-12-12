#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Graph/MapForgeDataTypes.h"
#include "Graph/MapForgeDiagnostics.h"
#include "UObject/Object.h"

#include "MapForgeNode.generated.h"

class FMapForgeNodeContext;
class UMapForgeGraph;

UENUM()
enum class EMapForgeNodeResult : uint8
{
	Success,
	/** Validation failed: the whole graph reruns with Attempt + 1. */
	Fail,
	/** Unrecoverable (bad input, misconfiguration). Generation stops without retrying. */
	Error
};

struct FMapForgePinDesc
{
	FName Name;
	EMapForgeDataType Type = EMapForgeDataType::None;
	/** Inputs only: may stay unconnected. */
	bool bOptional = false;
	/** Inputs only: accepts several links, delivered in a fixed order. */
	bool bMulti = false;
};

/** Filled by UMapForgeNode::DeclarePins. */
struct FMapForgePinDeclarations
{
	TArray<FMapForgePinDesc> Inputs;
	TArray<FMapForgePinDesc> Outputs;

	void AddInput(FName Name, EMapForgeDataType Type, bool bOptional = false, bool bMulti = false)
	{
		Inputs.Add({ Name, Type, bOptional, bMulti });
	}

	void AddOutput(FName Name, EMapForgeDataType Type)
	{
		Outputs.Add({ Name, Type, false, false });
	}

	const FMapForgePinDesc* FindInput(FName Name) const { return Inputs.FindByPredicate([Name](const FMapForgePinDesc& P) { return P.Name == Name; }); }
	const FMapForgePinDesc* FindOutput(FName Name) const { return Outputs.FindByPredicate([Name](const FMapForgePinDesc& P) { return P.Name == Name; }); }
};

/**
 * A named portal slot a node places in its layout (entry, main exit, side exits...).
 * Describes the node's settings for world validation and the map network editor; never used during generation.
 */
struct MAPFORGE_API FMapForgePortalSlotInfo
{
	/** Slot key ("Entry", "Side"). Portal keys are made from it with GetPortalKey. */
	FName Key;
	/** Portals placed when CountParameter is None or not set anywhere. */
	int32 Count = 1;
	/** Graph parameter that sets the count (e.g. "SideExitCount"); side-area rules write their rolled count to it. */
	FName CountParameter;
	/** Portals are always named Key0, Key1... (else a single portal is named Key). */
	bool bAlwaysNumbered = false;
	FGameplayTag Kind;
	/** Where the node puts these portals, for designers ("Boundary", "Region: Clearing", "Wall"...). */
	FString Placement;
	/** The node that declared the slot. */
	FGuid SourceNode;
	FString SourceNodeTitle;

	/** Key of portal Index of InCount, as the node names it ("Side", or "Side0", "Side1"...). */
	FName GetPortalKey(int32 Index, int32 InCount) const;

	/** The count with these parameter values (later entries win); Count if CountParameter is not among them. */
	int32 ResolveCount(TConstArrayView<FMapForgeParameter> Parameters) const;
};

/** Drives a numeric node property from a graph parameter. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeParameterBinding
{
	GENERATED_BODY()

	/** Name of the node property (C++ name, e.g. "Amplitude"). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Parameter")
	FName PropertyName;

	/** Graph parameter that supplies the value. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Parameter")
	FName ParameterName;
};

/**
 * One generation step.
 * Properties are designer settings.
 *
 * Execute runs on worker threads: it must not create UObjects, touch the world or global state, and must draw all randomness from Ctx.GetRandom().
 * Pin data it receives is immutable.
 *
 * Editor metadata comes from UCLASS meta: DisplayName, MapForgeCategory (palette category), MapForgeColor (optional title colour, e.g. "(R=0.2,G=0.4,B=0.8)")
 * and the class comment (tooltip).
 * Override the GetNode* functions for anything dynamic.
 */
UCLASS(Abstract, EditInlineNew, DefaultToInstanced, CollapseCategories)
class MAPFORGE_API UMapForgeNode : public UObject
{
	GENERATED_BODY()

public:
	virtual void PostInitProperties() override;
#if WITH_EDITOR
	virtual void PostEditImport() override;
#endif

	virtual void DeclarePins(FMapForgePinDeclarations& Pins) const PURE_VIRTUAL(UMapForgeNode::DeclarePins, );

	virtual EMapForgeNodeResult Execute(FMapForgeNodeContext& Ctx) const PURE_VIRTUAL(UMapForgeNode::Execute, return EMapForgeNodeResult::Error;);

	/**
	 * Validation nodes may return Fail to trigger a retry.
	 * They run even when nothing consumes their outputs (the compiler keeps them and their upstream nodes).
	 */
	virtual bool IsValidationNode() const { return false; }

	/** Another graph this node runs inline (Subgraph node). The compiler compiles it into this node's task. */
	virtual const UMapForgeGraph* GetSubgraph() const { return nullptr; }

	/**
	 * Game thread, at compile time, called on the compiled graph's private snapshot of this node: copy what Execute needs from referenced assets (e.g. a room
	 * kit) into plain members, so Execute never reads assets that could be edited while a generation runs.
	 * Append everything about them that affects the layout to OutVersion (it becomes part of the graph version).
	 * Problems go to OutErrors / OutWarnings and show as compile messages on this node.
	 */
	virtual void SnapshotReferencedAssets(FString& OutVersion, TArray<FString>& OutErrors, TArray<FString>& OutWarnings) {}

	/**
	 * Portal slots this node places, from its current settings (Place Portals, Room Grammar...).
	 * Override in any node that creates portals so world validation and the map network editor know the keys a Map Type offers.
	 * Game thread, outside generation.
	 */
	virtual void GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots) const {}

	/** Graph parameter bound to a node property, or None. */
	FName FindParameterBinding(FName PropertyName) const;

	/** "NodeName (Class Display Name)", or the class display name when NodeName is empty. */
	FString GetNodeTitle() const;

	const FGuid& GetNodeGuid() const { return NodeGuid; }
	FName GetNodeName() const { return NodeName; }
	void SetNodeName(FName InName) { NodeName = InName; }

	void RegenerateGuid() { NodeGuid = FGuid::NewGuid(); }

#if WITH_EDITOR
	/** Palette and title name. Default: the class DisplayName. */
	virtual FText GetNodeDisplayName() const;
	/** Palette category. Default: the class MapForgeCategory meta, else "Misc". */
	virtual FText GetNodeCategory() const;
	/** Default: the class comment. */
	virtual FText GetNodeTooltip() const;
	/** Title bar colour. Default: the class MapForgeColor meta, else a colour per category. */
	virtual FLinearColor GetNodeColor() const;
	/** Short text drawn under the title (e.g. a Subgraph Input's pin name and type). Default: empty. */
	virtual FText GetNodeSubtitle() const { return FText::GetEmpty(); }
	/** Hidden classes (Abstract, Hidden, HideDropdown, Deprecated) never appear in the palette. */
	static bool IsPaletteClass(const UClass* NodeClass);

	FIntPoint GetEditorPosition() const { return EditorPosition; }
	void SetEditorPosition(const FIntPoint& InPosition) { EditorPosition = InPosition; }
#endif

protected:
	/** Stable identity: seeds the node's random stream and element ids. Never edit by hand. */
	UPROPERTY(VisibleAnywhere, Category = "MapForge|Node")
	FGuid NodeGuid;

	/** Label used by links in the details panel and by error messages. Must be unique in the graph. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Node")
	FName NodeName;

	UPROPERTY(EditAnywhere, Category = "MapForge|Node")
	TArray<FMapForgeParameterBinding> ParameterBindings;

#if WITH_EDITORONLY_DATA
	/** Position in the graph editor. Editor-only: never part of the graph version or the cooked data. */
	UPROPERTY()
	FIntPoint EditorPosition = FIntPoint::ZeroValue;
#endif

	friend class UMapForgeGraph;
	friend class FMapForgeCompiler;
};
