#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeDiagnostics.h"
#include "Graph/MapForgeVariables.h"
#include "UObject/Object.h"

#include "MapForgeGraph.generated.h"

class UMapForgeNode;
struct FMapForgePortalSlotInfo;
struct FMapForgeCompiledGraph;

/** (FromNode, FromPin) -> (ToNode, ToPin). Nodes are referenced by GUID. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeGraphLink
{
	GENERATED_BODY()

#if WITH_EDITORONLY_DATA
	/** Editing aid: type a node name here; the GUID below is resolved from it when the graph is edited. */
	UPROPERTY(EditAnywhere, Category = "MapForge|Link")
	FName FromNodeName;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Link")
	FName FromPin;

#if WITH_EDITORONLY_DATA
	UPROPERTY(EditAnywhere, Category = "MapForge|Link")
	FName ToNodeName;
#endif

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Link")
	FName ToPin;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Link", AdvancedDisplay)
	FGuid FromNode;

	UPROPERTY(VisibleAnywhere, Category = "MapForge|Link", AdvancedDisplay)
	FGuid ToNode;
};

/** A comment box of the graph editor. Editor-only data: it never affects generation. */
USTRUCT()
struct MAPFORGE_API FMapForgeGraphComment
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid Id;

	UPROPERTY()
	FString Text;

	UPROPERTY()
	FIntPoint Position = FIntPoint::ZeroValue;

	UPROPERTY()
	FIntPoint Size = FIntPoint(400, 100);

	UPROPERTY()
	FLinearColor Color = FLinearColor::White;

	UPROPERTY()
	int32 FontSize = 18;

	bool operator==(const FMapForgeGraphComment& Other) const = default;
};

/** One place a graph variable is used. */
struct FMapForgeVariableUse
{
	const UMapForgeNode* Node = nullptr;
	/** The bound setting. Invalid for a Get node of the variable. */
	FMapForgeSettingPath Setting;
};

/**
 * Generation graph asset (runtime representation): instanced nodes, links and variables.
 * Edited in the MapForge graph editor (a UEdGraph mirror that writes back here) or in the details panel.
 */
UCLASS(BlueprintType)
class MAPFORGE_API UMapForgeGraph : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Instanced, Category = "MapForge|Graph")
	TArray<TObjectPtr<UMapForgeNode>> Nodes;

	UPROPERTY(EditAnywhere, Category = "MapForge|Graph")
	TArray<FMapForgeGraphLink> Links;

#if WITH_EDITORONLY_DATA
	/** Comment boxes of the graph editor. */
	UPROPERTY()
	TArray<FMapForgeGraphComment> Comments;
#endif

	/** True if the graph has Subgraph Output nodes: it runs inside Subgraph nodes, not on its own. */
	bool IsSubgraph() const;

	/** Creates a node of the given class inside this graph. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph")
	UMapForgeNode* AddNode(TSubclassOf<UMapForgeNode> NodeClass, FName NodeName);

	/** Links two pins by node name. Returns false if either node is not found. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph")
	bool AddLink(FName FromNodeName, FName FromPin, FName ToNodeName, FName ToPin);

	// Variables: named values that node settings are bound to. They are constant during a generation.

	/** In display order. Desc.ID identifies a variable; its name can change. */
	TConstArrayView<FPropertyBagPropertyDesc> GetVariables() const;
	const FPropertyBagPropertyDesc* FindVariable(FName VariableName) const { return Variables.FindPropertyDescByName(VariableName); }
	const FPropertyBagPropertyDesc* FindVariable(const FGuid& Id) const { return Variables.FindPropertyDescByID(Id); }
	/** Exposed variables can be overridden by Map Types, world nodes, side areas, Subgraph nodes and the preview. Private ones cannot. */
	bool IsVariableExposed(const FGuid& Id) const { return !PrivateVariables.Contains(Id); }
	FMapForgeValueRef GetVariableDefault(const FGuid& Id) const { return UE::MapForge::GetBagValue(Variables, Id); }
	/** The defaults, one property per variable. */
	const FInstancedPropertyBag& GetVariableBag() const { return Variables; }

	/** Adds an exposed variable. The name is made valid and unique. Without an id a new one is created. Returns the id, invalid if the type is not supported. */
	FGuid AddVariable(FName VariableName, const FMapForgeValueType& Type, const FGuid& Id = FGuid());
	/** Bindings to the variable are removed: the settings use their own values again. Get nodes of it stay and fail to compile. */
	bool RemoveVariable(const FGuid& Id);
	/** Fails if the name is invalid or taken. */
	bool RenameVariable(const FGuid& Id, FName NewName);
	/** The default is kept if it converts. */
	bool SetVariableType(const FGuid& Id, const FMapForgeValueType& Type);
	bool SetVariableDefault(const FGuid& Id, const FMapForgeValueRef& Value);
	void SetVariableExposed(const FGuid& Id, bool bExposed);
	bool MoveVariable(const FGuid& Id, int32 NewIndex);
	/** Removes every variable. Bindings to them stay: a graph builder adds the same variables again, with the same ids. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph")
	void ResetVariables();
	/** Valid, and not used by another variable than Ignore. */
	FName MakeUniqueVariableName(FName Base, const FGuid& Ignore = FGuid()) const;
	void FindVariableUses(const FGuid& Id, TArray<FMapForgeVariableUse>& OutUses) const;
#if WITH_EDITOR
	/** "Category", "ToolTip", "ClampMin" or "ClampMax". Editor-only: only affects how the variable is edited. */
	FString GetVariableMetaData(const FGuid& Id, FName Key) const;
	/** An empty value removes the key. */
	void SetVariableMetaData(const FGuid& Id, FName Key, const FString& Value);
#endif

	/**
	 * For scripts: adds a variable of type Bool, Int, Float, Name, Vector2D, GameplayTag or GameplayTagContainer, or the path of an enum or asset class, with a
	 * default in text form.
	 * An existing variable of this name is replaced but keeps its id, so its bindings and overrides stay.
	 */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph", meta = (DisplayName = "Add Variable"))
	bool AddVariableByTypeName(FName VariableName, const FString& TypeName, const FString& DefaultValue, bool bExposed = true);

	/** Binds a node setting ("SizeX", "Slots[2].Count") to a variable. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph")
	bool BindVariable(FName NodeName, const FString& Setting, FName VariableName);

	/** BindVariable for a numeric setting: first adds the variable with the setting's type if it is missing, and sets its default. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph")
	bool BindNumber(FName NodeName, const FString& Setting, FName VariableName, double DefaultValue);

	UFUNCTION(BlueprintCallable, Category = "MapForge|Graph")
	UMapForgeNode* FindNodeByName(FName NodeName) const;

	UMapForgeNode* FindNodeByGuid(const FGuid& Guid) const;

	/** Portal slots the graph's nodes declare (UMapForgeNode::GetPortalSlots), subgraphs included, sorted by key, with the counts these overrides give. */
	void GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots, const FMapForgeVariableOverrides& Overrides = FMapForgeVariableOverrides()) const;

	/** Compiles and logs the result. */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "MapForge|Graph")
	bool Validate();

	/**
	 * Compiles the graph with these variable values.
	 * Game thread.
	 * Returns null on errors; see OutDiagnostics.
	 * To generate with several sets of values, compile once and use FMapForgeCompiler::ApplyOverrides.
	 */
	TSharedPtr<const FMapForgeCompiledGraph> Compile(TArray<FMapForgeDiagnostic>& OutDiagnostics, const FMapForgeVariableOverrides& Overrides = FMapForgeVariableOverrides()) const;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;

	/**
	 * Removes links whose node GUID names a node that is not in the graph (left by a deleted node).
	 * Links without a GUID yet (being typed in the details panel) stay.
	 * Calls Modify only if something is removed; returns the count.
	 */
	int32 RemoveDanglingLinks();

	/** Gives duplicated nodes and array entries fresh ids, drops bindings of removed settings and syncs link node names <-> GUIDs. */
	void FixupAfterEdit();
#endif

private:
	/** Rebuilds the bag from edited descriptions. Values follow the ids. */
	void EditVariables(TFunctionRef<void(TArray<FPropertyBagPropertyDesc>&)> Edit);

	/** The variables' types and defaults. The property's ID is the variable's identity. */
	UPROPERTY()
	FInstancedPropertyBag Variables;

	/** Variables that are not exposed. */
	UPROPERTY()
	TArray<FGuid> PrivateVariables;
};
