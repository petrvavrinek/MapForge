#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Graph/MapForgeDiagnostics.h"
#include "Graph/MapForgeVariables.h"
#include "StructUtils/InstancedStruct.h"

#include "MapForgeWorldAsset.generated.h"

class UMapForgeMapType;
class UMapForgeNetworkRules;

/** Who travels when a player uses a portal. */
UENUM(BlueprintType)
enum class EMapForgeTravelPolicy : uint8
{
	/** Only the player who used the portal. */
	Solo,
	/** Every party member confirms, then the whole party travels (e.g. boss entrances). Solo in single player. */
	ReadyCheck,
	/** The whole party travels at once, no vote. Solo in single player. */
	PullParty
};

UENUM(BlueprintType)
enum class EMapForgeSessionVariableOp : uint8
{
	/** Replaces the value the map would have. */
	Set,
	/** Is added to the value the map would have. */
	Add
};

/** Changes a numeric graph variable of a map, or of every map of a session, such as an area level or a density. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeSessionVariable
{
	GENERATED_BODY()

	/** Name of an exposed Bool, Int or Float variable. Maps whose graph has none with this name are left alone. */
	UPROPERTY(SaveGame, EditAnywhere, BlueprintReadWrite, Category = "MapForge|Session")
	FName Name;

	UPROPERTY(SaveGame, EditAnywhere, BlueprintReadWrite, Category = "MapForge|Session")
	EMapForgeSessionVariableOp Operation = EMapForgeSessionVariableOp::Set;

	UPROPERTY(SaveGame, EditAnywhere, BlueprintReadWrite, Category = "MapForge|Session")
	double Value = 0.0;

	/** The value changes evenly with the way from the start: the first maps get Value, those farthest away End Value. */
	UPROPERTY(SaveGame, EditAnywhere, BlueprintReadWrite, Category = "MapForge|Session", meta = (InlineEditConditionToggle))
	bool bUseEndValue = false;

	UPROPERTY(SaveGame, EditAnywhere, BlueprintReadWrite, Category = "MapForge|Session", meta = (EditCondition = "bUseEndValue"))
	double EndValue = 0.0;
};

/** A map of the network: one instance per node (instances are shared by every player who enters). */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeWorldNode
{
	GENERATED_BODY()

	/** Stable id: instance seeds are derived from it, so renaming a node changes its maps. Never an index. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FName Id;

	/** What players read, for example on portals that lead here. None = the id. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	TObjectPtr<UMapForgeMapType> MapType;

	/** Applied after the Map Type's own overrides (e.g. AreaLevel, density). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FMapForgeVariableOverrides VariableOverrides;

	/** Changes to the variables after everything else, also after those of the session. For maps that stand out, such as one that is harder than the maps around it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World", meta = (TitleProperty = "Name"))
	TArray<FMapForgeSessionVariable> FinalChanges;

	/**
	 * The map stays when a next session starts (UMapForgeSubsystem::StartNextSession): the same seed, its state and, while it is loaded, the same instance.
	 * For places players come back to between worlds, such as a town or a camp.
	 * Session variables do not change it, and it keeps the number and kinds of its side areas, whose maps are new.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	bool bPersistent = false;

	/** Network view position. */
	UPROPERTY(EditAnywhere, Category = "MapForge|World")
	FVector2D EditorPosition = FVector2D::ZeroVector;
};

/** A two-way connection between portal slots of two nodes. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeWorldLink
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FName FromNode;

	/** Portal key in FromNode's layout ("MainExit"...). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FName FromPortal;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FName ToNode;

	/** Portal key in ToNode's layout ("Entry"...). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FName ToPortal;

	/** Policy when travelling From -> To. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	EMapForgeTravelPolicy Policy = EMapForgeTravelPolicy::Solo;

	/** Policy when travelling To -> From (back). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	EMapForgeTravelPolicy ReturnPolicy = EMapForgeTravelPolicy::Solo;

	/** All must be met to travel From -> To. The way back is never locked. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World", meta = (BaseStruct = "/Script/MapForge.MapForgeLinkCondition", ExcludeBaseStruct))
	TArray<FInstancedStruct> Conditions;
};

/** One possible map of a pool: a side area of a rule or a map of the network rules. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeSideAreaChoice
{
	GENERATED_BODY()

	/** Name used in the rolled node id ("Cave", "Ruin"...). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	TObjectPtr<UMapForgeMapType> MapType;

	/** Applied after the Map Type's own overrides. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FMapForgeVariableOverrides VariableOverrides;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World", meta = (ClampMin = "0"))
	float Weight = 1.f;
};

/**
 * "0-2 side dungeons from pool {Cave, Ruin}" on a node.
 * Rolled from the world seed when the session starts.
 * The rolled count is written to the exposed graph variable the slot's count is bound to, so the parent's layout places that many portals of PortalSlot (named
 * like the slot's node names them: "Side" for one, "Side0", "Side1"... for more; Room Grammar always numbers).
 * Each side area is linked from one of them to its ArrivalPortal, both ways.
 *
 * Where the side portals appear on the parent map is decided by that slot in the parent's Map Type (Place Portals: Placement, Region Tags, far from other
 * portals).
 * Use several slots (e.g. "Side" in clearings, "SideDeep" near the exit) with one rule each to put different pools in different places.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeSideAreaRule
{
	GENERATED_BODY()

	/**
	 * Portal slot key of the parent's layout (a Place Portals or Room Grammar slot).
	 * The slot decides where the portals go.
	 * Its count must be bound to an exposed graph variable.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FName PortalSlot = TEXT("Side");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World", meta = (ClampMin = "0", ClampMax = "16"))
	int32 MinCount = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World", meta = (ClampMin = "0", ClampMax = "16"))
	int32 MaxCount = 2;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World", meta = (TitleProperty = "Name"))
	TArray<FMapForgeSideAreaChoice> Pool;

	/** Portal key of the side area's layout the link arrives at (and leaves from on the way back). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FName ArrivalPortal = TEXT("Entry");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	EMapForgeTravelPolicy Policy = EMapForgeTravelPolicy::Solo;
};

USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeSideAreaRules
{
	GENERATED_BODY()

	/** Parent node. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	FName Node;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|World")
	TArray<FMapForgeSideAreaRule> Rules;
};

/** What a session changes about its world. Saved with the session, so a loaded one rolls the same maps. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeSessionOptions
{
	GENERATED_BODY()

	/** Applied in order, after the overrides of the Map Type and the node. Persistent nodes are left alone. */
	UPROPERTY(SaveGame, EditAnywhere, BlueprintReadWrite, Category = "MapForge|Session", meta = (TitleProperty = "Name"))
	TArray<FMapForgeSessionVariable> Variables;

	/** How large the Network Rules of the world make it: 0 is the smallest, 1 the largest. Nothing without such rules. */
	UPROPERTY(SaveGame, EditAnywhere, BlueprintReadWrite, Category = "MapForge|Session", meta = (ClampMin = "0", ClampMax = "1"))
	float Complexity = 0.f;
};

/** The main maps and links of a world: those of its asset and those its Network Rules roll. */
struct MAPFORGE_API FMapForgeWorldNetwork
{
	TArray<FMapForgeWorldNode> Nodes;
	TArray<FMapForgeWorldLink> Links;
	TArray<FMapForgeSideAreaRules> SideAreas;
	FName StartNode;

	FMapForgeWorldNode* FindNode(FName Id);
	const FMapForgeWorldNode* FindNode(FName Id) const;

	/** See UMapForgeWorldAsset::GetNodeProgress. */
	TMap<FName, double> GetNodeProgress() const;
};

/** A node of the rolled instance graph (authored or side area). */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRolledNode
{
	GENERATED_BODY()

	/** Authored id, "<Choice><Number>" for maps of the Network Rules, or "<Parent>.<Choice><Index>" for side areas. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	FName Id;

	/** What players read. Several maps can have the same. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	FName Name;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	TObjectPtr<UMapForgeMapType> MapType;

	/** Node overrides, the session's variables and the rolled side-area counts. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	FMapForgeVariableOverrides VariableOverrides;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	int32 Seed = 0;

	/** Side areas: the node they hang off. None for authored nodes. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	FName Parent;

	/** Side areas: index among the parent's side areas (over all its rules). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	int32 SideIndex = INDEX_NONE;

	/** FMapForgeWorldNode::bPersistent. Never set for side areas. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	bool bPersistent = false;

	bool IsSideArea() const { return !Parent.IsNone(); }
};

/** One direction of a rolled link: using portal FromPortal in FromNode leads to ToPortal in ToNode. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRolledLink
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	FName FromNode;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	FName FromPortal;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	FName ToNode;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	FName ToPortal;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	EMapForgeTravelPolicy Policy = EMapForgeTravelPolicy::Solo;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	TArray<FInstancedStruct> Conditions;
};

/** The full instance graph of one world seed. Known up front; no layout is generated to roll it. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeRolledWorld
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	int32 WorldSeed = 0;

	/** Authored nodes in asset order, the nodes of the Network Rules, then side areas sorted by id. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	TArray<FMapForgeRolledNode> Nodes;

	/** Both directions of every link, sorted by (FromNode, FromPortal). */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	TArray<FMapForgeRolledLink> Links;

	const FMapForgeRolledNode* FindNode(FName Id) const;
	const FMapForgeRolledLink* FindLink(FName FromNode, FName FromPortal) const;

	/** One line per node and link, for logs and tests. */
	FString ToString() const;
};

/** A problem World validation found, attached to a node (and portal) when it is about one. */
struct MAPFORGE_API FMapForgeWorldIssue
{
	EMapForgeSeverity Severity = EMapForgeSeverity::Error;
	/** None for asset-level problems. */
	FName Node;
	/** Portal key of Node the problem is about, or None. */
	FName Portal;
	FString Message;
};

/** The map network: authored nodes, links between their portal slots and side-area rules. */
UCLASS(BlueprintType)
class MAPFORGE_API UMapForgeWorldAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|World", meta = (TitleProperty = "Id"))
	TArray<FMapForgeWorldNode> Nodes;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	TArray<FMapForgeWorldLink> Links;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|World", meta = (TitleProperty = "Node"))
	TArray<FMapForgeSideAreaRules> SideAreas;

	/** Node where a session starts; players spawn at its PlayerStart anchors. None = the first node. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	FName StartNode;

	/** Adds maps and links that are rolled from the seed of a session, for worlds that differ in size and shape. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Instanced, Category = "MapForge|World")
	TObjectPtr<UMapForgeNetworkRules> NetworkRules;

	/**
	 * How portals describe the map they lead to.
	 * {Name} is the name of the map, any other name in braces is a numeric variable of its graph, for example "{Name}, level {AreaLevel}".
	 * Maps without that variable, and all maps when this is empty, are described by their name.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "MapForge|World")
	FText DestinationFormat;

	/** Deterministic: the same asset and seed always give the same instance graph. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|World")
	FMapForgeRolledWorld Roll(int32 WorldSeed) const;

	/** Roll, with the options of a session. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|World")
	FMapForgeRolledWorld RollWithOptions(int32 WorldSeed, const FMapForgeSessionOptions& Options) const;

	/**
	 * Where each node is on the way through the world: 0 for the first maps, 1 for those farthest from the start.
	 * Counted in links, in the direction they were authored.
	 * Links with conditions do not count, because they are often shortcuts; only maps that cannot be reached otherwise are counted through them.
	 * Persistent nodes do not count as a part of the way.
	 * For the smallest world of the Network Rules, if there are any.
	 */
	TMap<FName, double> GetNodeProgress() const;

	/** The maps and links of a session, without side areas. */
	FMapForgeWorldNetwork MakeNetwork(int32 WorldSeed, const FMapForgeSessionOptions& Options) const;

	/** The text of a portal that leads to a rolled map. */
	UFUNCTION(BlueprintPure, Category = "MapForge|World")
	FText DescribeNode(const FMapForgeRolledNode& Node) const;

	FName GetStartNode() const;

	const FMapForgeWorldNode* FindNode(FName Id) const;

	/**
	 * Duplicate or missing ids, links to unknown nodes or to portals a Map Type does not place, portals linked twice or not at all, unreachable nodes,
	 * side-area rules whose slot or arrival portal is missing, empty pools...
	 * With Network Rules, some of the worlds they roll are checked as well.
	 */
	void Validate(TArray<FMapForgeWorldIssue>& OutIssues) const;

	/** Validate, as plain messages. */
	void Validate(TArray<FString>& OutErrors, TArray<FString>& OutWarnings) const;

	FMapForgeSideAreaRules* FindSideAreaRules(FName Node);
	const FMapForgeSideAreaRules* FindSideAreaRules(FName Node) const;

	// Editing (the map network editor wraps these in transactions; they do not call Modify).

	/** Base, or Base2, Base3... whichever no node uses yet. */
	FName MakeUniqueNodeId(FName Base) const;

	/** Adds a node with a unique id made from Id. Returns its index. */
	int32 AddNode(FName Id, UMapForgeMapType* MapType, const FVector2D& EditorPosition);

	/** Removes the node with its links and side-area rules. Clears StartNode if it was this node. */
	bool RemoveNode(FName Id);

	/**
	 * Renames a node everywhere (links, side-area rules, start node).
	 * Changes its instance seed and the ids of its side areas.
	 * Fails if NewId is None or taken.
	 */
	bool RenameNode(FName OldId, FName NewId);

	/**
	 * Links FromNode.FromPortal <-> ToNode.ToPortal, first removing links that use either portal (a portal has one link).
	 * Returns the new link's index, or INDEX_NONE if a node is unknown, a key is None or both ends are the same portal.
	 */
	int32 ConnectPortals(FName FromNode, FName FromPortal, FName ToNode, FName ToPortal);

	/** Removes every link using Node.Portal. Returns how many. */
	int32 DisconnectPortal(FName Node, FName Portal);

	/**
	 * Portal keys the node's Map Type places with the node's overrides, and the slots side-area rules of this node use (whose count is rolled).
	 * Sorted.
	 */
	void GetNodePortalKeys(FName Node, TArray<FName>& OutKeys) const;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(class FDataValidationContext& Context) const override;
#endif
};

namespace UE::MapForge
{
	/** Instance seed of an authored node: Hash(WorldSeed, WorldNodeId). Stable across machines and runs. */
	MAPFORGE_API int32 MakeInstanceSeed(int32 WorldSeed, FName WorldNodeId);

	/** Instance seed of a side area: Hash(WorldSeed, ParentNodeId, SideIndex). */
	MAPFORGE_API int32 MakeSideAreaSeed(int32 WorldSeed, FName ParentNodeId, int32 SideIndex);

	/**
	 * Writes how many portals of a slot the map gets to the exposed variable its count is bound to.
	 * False if the slot or its variable does not exist; the layout then ignores the count.
	 */
	MAPFORGE_API bool SetPortalSlotCount(const UMapForgeMapType* MapType, FName SlotKey, int32 Count, FMapForgeVariableOverrides& Overrides);

	/** Portal key Place Portals gives instance Index of a slot placed Count times ("Side" or "Side0", "Side1"...). */
	MAPFORGE_API FName MakeSlotPortalKey(FName SlotKey, int32 Index, int32 Count);

	/**
	 * Portal key of side area Index of Count on a parent of this Map Type: named like the parent's slot declares it (FMapForgePortalSlotInfo::GetPortalKey),
	 * MakeSlotPortalKey if the Map Type does not declare the slot.
	 */
	MAPFORGE_API FName MakeSidePortalKey(const UMapForgeMapType* ParentMapType, FName SlotKey, int32 Index, int32 Count);
}
