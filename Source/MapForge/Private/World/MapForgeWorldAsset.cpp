#include "World/MapForgeWorldAsset.h"

#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "Hash/CityHash.h"
#include "MapForgeMapType.h"
#include "MapForgeModule.h"
#include "Math/RandomStream.h"
#include "Misc/DataValidation.h"
#include "World/MapForgeLinkConditions.h"
#include "World/MapForgeNetworkRules.h"

#define LOCTEXT_NAMESPACE "MapForgeWorldAsset"

namespace UE::MapForge
{
	namespace WorldPrivate
	{
		/** FNames compare case-insensitively, so hash the lower-case UTF-8 text (independent of FName indices). */
		uint64 HashName(FName Name)
		{
			const FTCHARToUTF8 Utf8(*Name.ToString().ToLower());
			return CityHash64(Utf8.Get(), Utf8.Length());
		}

		int32 ToSeed(uint64 Hash)
		{
			return int32(uint32(Hash ^ (Hash >> 32)) & 0x7fffffffu);
		}

		/** Progress: see UMapForgeWorldAsset::GetNodeProgress. OutUsed collects the names of the variables the graph has. */
		void ApplyChanges(const TConstArrayView<FMapForgeSessionVariable> Changes, const double Progress, const UMapForgeMapType* MapType, FMapForgeVariableOverrides& Overrides,
			TSet<FName>& OutUsed)
		{
			const UMapForgeGraph* Graph = MapType ? MapType->Graph.Get() : nullptr;
			for (const FMapForgeSessionVariable& Change : Changes)
			{
				const FPropertyBagPropertyDesc* Variable = Graph ? Graph->FindVariable(Change.Name) : nullptr;
				if (!Variable || !Graph->IsVariableExposed(Variable->ID) || !FMapForgeValueType::FromVariable(*Variable).IsNumeric())
				{
					continue;
				}
				OutUsed.Add(Change.Name);
				double Value = Change.bUseEndValue ? FMath::Lerp(Change.Value, Change.EndValue, Progress) : Change.Value;
				if (Change.Operation == EMapForgeSessionVariableOp::Add)
				{
					FMapForgeValueRef Current = Overrides.Find(Variable->ID);
					if (!Current.Property)
					{
						Current = MapType->VariableOverrides.Find(Variable->ID);
					}
					if (!Current.Property)
					{
						Current = Graph->GetVariableDefault(Variable->ID);
					}
					Value += Current.ToNumber();
				}
				Overrides.Set(*Variable, FMapForgeValueRef(Value));
			}
		}

		void ValidateNetwork(const FMapForgeWorldNetwork& Network, TArray<FMapForgeWorldIssue>& OutIssues);
	}

	int32 MakeInstanceSeed(int32 WorldSeed, FName WorldNodeId)
	{
		const uint64 Hash = CityHash128to64(Uint128_64(uint64(uint32(WorldSeed)), WorldPrivate::HashName(WorldNodeId)));
		return WorldPrivate::ToSeed(Hash);
	}

	int32 MakeSideAreaSeed(int32 WorldSeed, FName ParentNodeId, int32 SideIndex)
	{
		const uint64 Inner = CityHash128to64(Uint128_64(uint64(uint32(WorldSeed)), WorldPrivate::HashName(ParentNodeId)));
		return WorldPrivate::ToSeed(CityHash128to64(Uint128_64(Inner, 0x5eed0000ull + uint64(uint32(SideIndex)))));
	}

	bool SetPortalSlotCount(const UMapForgeMapType* MapType, FName SlotKey, int32 Count, FMapForgeVariableOverrides& Overrides)
	{
		const UMapForgeGraph* Graph = MapType ? MapType->Graph.Get() : nullptr;
		if (!Graph)
		{
			return false;
		}
		TArray<FMapForgePortalSlotInfo> Slots;
		Graph->GetPortalSlots(Slots);
		const FMapForgePortalSlotInfo* Slot = Slots.FindByPredicate([SlotKey](const FMapForgePortalSlotInfo& S) { return S.Key == SlotKey; });
		const FPropertyBagPropertyDesc* Variable = Slot ? Graph->FindVariable(Slot->CountVariable) : nullptr;
		return Variable && Overrides.Set(*Variable, FMapForgeValueRef(double(Count)));
	}

	FName MakeSlotPortalKey(FName SlotKey, int32 Index, int32 Count)
	{
		return Count > 1 ? FName(*FString::Printf(TEXT("%s%d"), *SlotKey.ToString(), Index)) : SlotKey;
	}

	FName MakeSidePortalKey(const UMapForgeMapType* ParentMapType, FName SlotKey, int32 Index, int32 Count)
	{
		if (ParentMapType)
		{
			TArray<FMapForgePortalSlotInfo> Slots;
			ParentMapType->GetPortalSlots(Slots);
			if (const FMapForgePortalSlotInfo* Slot = Slots.FindByPredicate([SlotKey](const FMapForgePortalSlotInfo& S) { return S.Key == SlotKey; }))
			{
				return Slot->GetPortalKey(Index, Count);
			}
		}
		return MakeSlotPortalKey(SlotKey, Index, Count);
	}
}

const FMapForgeRolledNode* FMapForgeRolledWorld::FindNode(FName Id) const
{
	return Nodes.FindByPredicate([Id](const FMapForgeRolledNode& N) { return N.Id == Id; });
}

const FMapForgeRolledLink* FMapForgeRolledWorld::FindLink(FName FromNode, FName FromPortal) const
{
	return Links.FindByPredicate([&](const FMapForgeRolledLink& L) { return L.FromNode == FromNode && L.FromPortal == FromPortal; });
}

FString FMapForgeRolledWorld::ToString() const
{
	TStringBuilder<1024> S;
	S.Appendf(TEXT("World seed %d: %d nodes, %d links\n"), WorldSeed, Nodes.Num(), Links.Num());
	for (const FMapForgeRolledNode& N : Nodes)
	{
		S.Appendf(TEXT("  node %s  map %s  seed %d"), *N.Id.ToString(), *GetNameSafe(N.MapType), N.Seed);
		if (N.IsSideArea())
		{
			S.Appendf(TEXT("  (side %d of %s)"), N.SideIndex, *N.Parent.ToString());
		}
		if (!N.VariableOverrides.IsEmpty())
		{
			S.Appendf(TEXT("  %s"), *N.VariableOverrides.ToString());
		}
		S.Append(TEXT("\n"));
	}
	for (const FMapForgeRolledLink& L : Links)
	{
		S.Appendf(TEXT("  link %s.%s -> %s.%s  policy %d  conditions %d\n"), *L.FromNode.ToString(), *L.FromPortal.ToString(),
			*L.ToNode.ToString(), *L.ToPortal.ToString(), int32(L.Policy), L.Conditions.Num());
	}
	return S.ToString();
}

FName UMapForgeWorldAsset::GetStartNode() const
{
	if (!StartNode.IsNone())
	{
		return StartNode;
	}
	return Nodes.IsEmpty() ? NAME_None : Nodes[0].Id;
}

const FMapForgeWorldNode* UMapForgeWorldAsset::FindNode(FName Id) const
{
	return Nodes.FindByPredicate([Id](const FMapForgeWorldNode& N) { return N.Id == Id; });
}

FMapForgeWorldNode* FMapForgeWorldNetwork::FindNode(FName Id)
{
	return Nodes.FindByPredicate([Id](const FMapForgeWorldNode& N) { return N.Id == Id; });
}

const FMapForgeWorldNode* FMapForgeWorldNetwork::FindNode(FName Id) const
{
	return Nodes.FindByPredicate([Id](const FMapForgeWorldNode& N) { return N.Id == Id; });
}

TMap<FName, double> FMapForgeWorldNetwork::GetNodeProgress() const
{
	TMap<FName, int32> Steps;
	Steps.Add(StartNode, 0);
	auto Walk = [&Steps](const FName From, const FName To, const TMap<FName, int32>& Fixed)
	{
		const int32* Before = Steps.Find(From);
		if (!Before || Fixed.Contains(To))
		{
			return false;
		}
		const int32 Next = *Before + 1;
		int32& Known = Steps.FindOrAdd(To, MAX_int32);
		const bool bCloser = Next < Known;
		Known = FMath::Min(Known, Next);
		return bCloser;
	};
	for (bool bChanged = true; bChanged;)
	{
		bChanged = false;
		for (const FMapForgeWorldLink& Link : Links)
		{
			bChanged |= Link.Conditions.IsEmpty() && Walk(Link.FromNode, Link.ToNode, {});
		}
	}
	// The rest, through locked links or against their direction. What was reached before keeps its place.
	const TMap<FName, int32> Reached = Steps;
	for (bool bChanged = true; bChanged;)
	{
		bChanged = false;
		for (const FMapForgeWorldLink& Link : Links)
		{
			bChanged |= Walk(Link.FromNode, Link.ToNode, Reached);
			bChanged |= Walk(Link.ToNode, Link.FromNode, Reached);
		}
	}

	int32 First = MAX_int32;
	int32 Last = 0;
	for (const FMapForgeWorldNode& Node : Nodes)
	{
		if (const int32* Step = Node.bPersistent ? nullptr : Steps.Find(Node.Id))
		{
			First = FMath::Min(First, *Step);
			Last = FMath::Max(Last, *Step);
		}
	}
	TMap<FName, double> Progress;
	for (const FMapForgeWorldNode& Node : Nodes)
	{
		const int32* Step = Steps.Find(Node.Id);
		Progress.Add(Node.Id, Step && Last > First ? FMath::Clamp(double(*Step - First) / double(Last - First), 0.0, 1.0) : 0.0);
	}
	return Progress;
}

TMap<FName, double> UMapForgeWorldAsset::GetNodeProgress() const
{
	return MakeNetwork(0, FMapForgeSessionOptions()).GetNodeProgress();
}

FMapForgeWorldNetwork UMapForgeWorldAsset::MakeNetwork(int32 WorldSeed, const FMapForgeSessionOptions& Options) const
{
	FMapForgeWorldNetwork Network;
	Network.Nodes = Nodes;
	Network.Links = Links;
	Network.SideAreas = SideAreas;
	Network.StartNode = GetStartNode();
	if (NetworkRules)
	{
		NetworkRules->AddToNetwork(WorldSeed, Options, Network);
	}
	return Network;
}

FText UMapForgeWorldAsset::DescribeNode(const FMapForgeRolledNode& Node) const
{
	const FText Name = FText::FromString(FName::NameToDisplayString((Node.Name.IsNone() ? Node.Id : Node.Name).ToString(), /*bIsBool*/ false));
	if (DestinationFormat.IsEmpty())
	{
		return Name;
	}
	const UMapForgeGraph* Graph = Node.MapType ? Node.MapType->Graph.Get() : nullptr;
	const FMapForgeVariableOverrides Overrides = Node.MapType ? Node.MapType->CombineOverrides(Node.VariableOverrides) : Node.VariableOverrides;
	TArray<FString> Parameters;
	FText::GetFormatPatternParameters(DestinationFormat, Parameters);
	FFormatNamedArguments Arguments;
	for (const FString& Parameter : Parameters)
	{
		if (Parameter == TEXT("Name"))
		{
			Arguments.Add(Parameter, Name);
			continue;
		}
		const FPropertyBagPropertyDesc* Variable = Graph ? Graph->FindVariable(FName(*Parameter)) : nullptr;
		if (!Variable || !FMapForgeValueType::FromVariable(*Variable).IsNumeric())
		{
			return Name;
		}
		const FMapForgeValueRef Own = Overrides.Find(Variable->ID);
		Arguments.Add(Parameter, (Own.Property ? Own : Graph->GetVariableDefault(Variable->ID)).ToNumber());
	}
	return FText::Format(DestinationFormat, Arguments);
}

FMapForgeRolledWorld UMapForgeWorldAsset::Roll(int32 WorldSeed) const
{
	return RollWithOptions(WorldSeed, FMapForgeSessionOptions());
}

FMapForgeRolledWorld UMapForgeWorldAsset::RollWithOptions(int32 WorldSeed, const FMapForgeSessionOptions& Options) const
{
	using namespace UE::MapForge;

	FMapForgeRolledWorld World;
	World.WorldSeed = WorldSeed;

	const FMapForgeWorldNetwork Network = MakeNetwork(WorldSeed, Options);
	const TMap<FName, double> Progress = Options.Variables.IsEmpty() ? TMap<FName, double>() : Network.GetNodeProgress();
	TSet<FName> UsedVariables;

	TArray<FMapForgeRolledNode> SideNodes;
	for (const FMapForgeWorldNode& Node : Network.Nodes)
	{
		if (Node.Id.IsNone())
		{
			continue;
		}
		FMapForgeRolledNode& Rolled = World.Nodes.AddDefaulted_GetRef();
		Rolled.Id = Node.Id;
		Rolled.Name = Node.Name.IsNone() ? Node.Id : Node.Name;
		Rolled.MapType = Node.MapType;
		Rolled.VariableOverrides = Node.VariableOverrides;
		Rolled.Seed = MakeInstanceSeed(WorldSeed, Node.Id);
		Rolled.bPersistent = Node.bPersistent;
		if (!Node.bPersistent)
		{
			WorldPrivate::ApplyChanges(Options.Variables, Progress.FindRef(Node.Id), Node.MapType, Rolled.VariableOverrides, UsedVariables);
		}
		TSet<FName> UsedByNode;
		WorldPrivate::ApplyChanges(Node.FinalChanges, Progress.FindRef(Node.Id), Node.MapType, Rolled.VariableOverrides, UsedByNode);
	}

	for (const FMapForgeWorldLink& Link : Network.Links)
	{
		if (!Network.FindNode(Link.FromNode) || !Network.FindNode(Link.ToNode))
		{
			continue;
		}
		FMapForgeRolledLink& Forward = World.Links.AddDefaulted_GetRef();
		Forward.FromNode = Link.FromNode;
		Forward.FromPortal = Link.FromPortal;
		Forward.ToNode = Link.ToNode;
		Forward.ToPortal = Link.ToPortal;
		Forward.Policy = Link.Policy;
		Forward.Conditions = Link.Conditions;

		FMapForgeRolledLink& Back = World.Links.AddDefaulted_GetRef();
		Back.FromNode = Link.ToNode;
		Back.FromPortal = Link.ToPortal;
		Back.ToNode = Link.FromNode;
		Back.ToPortal = Link.FromPortal;
		Back.Policy = Link.ReturnPolicy;
	}

	// Side areas: one stream per parent node, independent of the other nodes and of asset order.
	for (const FMapForgeSideAreaRules& Entry : Network.SideAreas)
	{
		FMapForgeRolledNode* Parent = World.Nodes.FindByPredicate([&](const FMapForgeRolledNode& N) { return N.Id == Entry.Node; });
		if (!Parent)
		{
			continue;
		}
		// A persistent map keeps its side portals, so what is behind them must not depend on the world seed. Only the seeds of those maps do.
		FRandomStream Random(MakeSideAreaSeed(Parent->bPersistent ? 0 : WorldSeed, Entry.Node, -1));
		int32 SideIndex = 0;
		for (const FMapForgeSideAreaRule& Rule : Entry.Rules)
		{
			const int32 Lo = FMath::Clamp(Rule.MinCount, 0, 16);
			const int32 Hi = FMath::Clamp(Rule.MaxCount, Lo, 16);
			int32 Count = Random.RandRange(Lo, Hi);

			float TotalWeight = 0.f;
			for (const FMapForgeSideAreaChoice& Choice : Rule.Pool)
			{
				TotalWeight += Choice.MapType ? FMath::Max(Choice.Weight, 0.f) : 0.f;
			}
			if (TotalWeight <= 0.f)
			{
				Count = 0;
			}
			// Validate reports slots without a variable: their layout ignores the rolled count.
			SetPortalSlotCount(Parent->MapType, Rule.PortalSlot, Count, Parent->VariableOverrides);

			for (int32 I = 0; I < Count; ++I, ++SideIndex)
			{
				// Always one draw per side area: keeps later rules stable when a pool changes weights.
				float Pick = Random.FRand() * TotalWeight;
				const FMapForgeSideAreaChoice* Chosen = nullptr;
				for (const FMapForgeSideAreaChoice& Choice : Rule.Pool)
				{
					const float W = Choice.MapType ? FMath::Max(Choice.Weight, 0.f) : 0.f;
					if (W <= 0.f)
					{
						continue;
					}
					Chosen = &Choice;
					if (Pick < W)
					{
						break;
					}
					Pick -= W;
				}
				check(Chosen);

				FMapForgeRolledNode& Side = SideNodes.AddDefaulted_GetRef();
				const FString ChoiceName = Chosen->Name.IsNone() ? GetNameSafe(Chosen->MapType) : Chosen->Name.ToString();
				Side.Id = FName(*FString::Printf(TEXT("%s.%s%d"), *Entry.Node.ToString(), *ChoiceName, SideIndex));
				Side.Name = FName(*ChoiceName);
				Side.MapType = Chosen->MapType;
				Side.VariableOverrides = Chosen->VariableOverrides;
				WorldPrivate::ApplyChanges(Options.Variables, Progress.FindRef(Entry.Node), Side.MapType, Side.VariableOverrides, UsedVariables);
				Side.Seed = MakeSideAreaSeed(WorldSeed, Entry.Node, SideIndex);
				Side.Parent = Entry.Node;
				Side.SideIndex = SideIndex;

				const FName ParentPortal = MakeSidePortalKey(Parent->MapType, Rule.PortalSlot, I, Count);
				FMapForgeRolledLink& Down = World.Links.AddDefaulted_GetRef();
				Down.FromNode = Entry.Node;
				Down.FromPortal = ParentPortal;
				Down.ToNode = Side.Id;
				Down.ToPortal = Rule.ArrivalPortal;
				Down.Policy = Rule.Policy;

				FMapForgeRolledLink& Up = World.Links.AddDefaulted_GetRef();
				Up.FromNode = Side.Id;
				Up.FromPortal = Rule.ArrivalPortal;
				Up.ToNode = Entry.Node;
				Up.ToPortal = ParentPortal;
				Up.Policy = EMapForgeTravelPolicy::Solo;
			}
		}
	}

	for (const FMapForgeSessionVariable& Change : Options.Variables)
	{
		if (!UsedVariables.Contains(Change.Name))
		{
			UE_LOG(LogMapForge, Warning, TEXT("%s: no map has an exposed numeric variable '%s'; the session option does nothing."), *GetName(), *Change.Name.ToString());
		}
	}

	SideNodes.StableSort([](const FMapForgeRolledNode& A, const FMapForgeRolledNode& B) { return A.Id.LexicalLess(B.Id); });
	World.Nodes.Append(MoveTemp(SideNodes));
	World.Links.StableSort([](const FMapForgeRolledLink& A, const FMapForgeRolledLink& B)
	{
		if (A.FromNode != B.FromNode)
		{
			return A.FromNode.LexicalLess(B.FromNode);
		}
		return A.FromPortal.LexicalLess(B.FromPortal);
	});
	return World;
}

void UMapForgeWorldAsset::Validate(TArray<FString>& OutErrors, TArray<FString>& OutWarnings) const
{
	TArray<FMapForgeWorldIssue> Issues;
	Validate(Issues);
	for (const FMapForgeWorldIssue& Issue : Issues)
	{
		(Issue.Severity == EMapForgeSeverity::Error ? OutErrors : OutWarnings).Add(Issue.Message);
	}
}

void UE::MapForge::WorldPrivate::ValidateNetwork(const FMapForgeWorldNetwork& Network, TArray<FMapForgeWorldIssue>& OutIssues)
{
	auto Add = [&OutIssues](EMapForgeSeverity Severity, FName Node, FName Portal, FString Message)
	{
		OutIssues.Add({ Severity, Node, Portal, MoveTemp(Message) });
	};
	auto JoinKeys = [](const TArray<FName>& Keys)
	{
		FString Out;
		for (const FName Key : Keys)
		{
			Out += (Out.IsEmpty() ? TEXT("") : TEXT(", ")) + Key.ToString();
		}
		return Out.IsEmpty() ? FString(TEXT("none")) : Out;
	};

	TSet<FName> Ids;
	for (int32 I = 0; I < Network.Nodes.Num(); ++I)
	{
		const FMapForgeWorldNode& Node = Network.Nodes[I];
		if (Node.Id.IsNone())
		{
			Add(EMapForgeSeverity::Error, NAME_None, NAME_None, FString::Printf(TEXT("Node %d has no id."), I));
			continue;
		}
		if (Ids.Contains(Node.Id))
		{
			Add(EMapForgeSeverity::Error, Node.Id, NAME_None, FString::Printf(TEXT("Duplicate node id '%s'."), *Node.Id.ToString()));
		}
		Ids.Add(Node.Id);
		if (!Node.MapType)
		{
			Add(EMapForgeSeverity::Error, Node.Id, NAME_None, FString::Printf(TEXT("Node '%s' has no Map Type."), *Node.Id.ToString()));
		}
		else if (!Node.MapType->Graph)
		{
			// A warning: networks can be laid out before their Map Types are; generating the map fails and says so.
			Add(EMapForgeSeverity::Warning, Node.Id, NAME_None, FString::Printf(TEXT("Node '%s': Map Type %s has no Graph (the map cannot be generated)."), *Node.Id.ToString(),
				*Node.MapType->GetName()));
		}
	}
	if (!Network.StartNode.IsNone() && !Ids.Contains(Network.StartNode))
	{
		Add(EMapForgeSeverity::Error, NAME_None, NAME_None, FString::Printf(TEXT("Start node '%s' does not exist."), *Network.StartNode.ToString()));
	}

	// Portal keys each node's layout has (None entry = its Map Type declares no slots, so keys cannot be checked).
	TMap<FName, TArray<FName>> NodeKeys;
	for (const FMapForgeWorldNode& Node : Network.Nodes)
	{
		if (!Node.Id.IsNone() && Node.MapType && Node.MapType->Graph && !NodeKeys.Contains(Node.Id))
		{
			TArray<FMapForgePortalSlotInfo> Slots;
			Node.MapType->GetPortalSlots(Slots);
			if (Slots.IsEmpty())
			{
				Add(EMapForgeSeverity::Warning, Node.Id, NAME_None, FString::Printf(TEXT("Node '%s': no node of Map Type %s declares portal slots, so its portal keys cannot be checked."),
					*Node.Id.ToString(), *Node.MapType->GetName()));
				continue;
			}
			Node.MapType->GetPortalKeys(Node.VariableOverrides, NodeKeys.Add(Node.Id));
		}
	}

	TSet<TPair<FName, FName>> UsedSlots;
	auto UseSlot = [&](FName Node, FName Portal)
	{
		if (Portal.IsNone())
		{
			Add(EMapForgeSeverity::Error, Node, NAME_None, FString::Printf(TEXT("A link of node '%s' has no portal key."), *Node.ToString()));
			return;
		}
		bool bAlready = false;
		UsedSlots.Add(TPair<FName, FName>(Node, Portal), &bAlready);
		if (bAlready)
		{
			Add(EMapForgeSeverity::Error, Node, Portal, FString::Printf(TEXT("Portal '%s.%s' is linked more than once."), *Node.ToString(), *Portal.ToString()));
		}
		else if (const TArray<FName>* Keys = NodeKeys.Find(Node); Keys && !Keys->Contains(Portal))
		{
			Add(EMapForgeSeverity::Error, Node, Portal, FString::Printf(TEXT("Portal '%s.%s': Map Type %s places no portal '%s' (it places: %s)."), *Node.ToString(),
				*Portal.ToString(), *GetNameSafe(Network.FindNode(Node) ? Network.FindNode(Node)->MapType.Get() : nullptr), *Portal.ToString(), *JoinKeys(*Keys)));
		}
	};
	for (const FMapForgeWorldLink& Link : Network.Links)
	{
		for (const FName Node : { Link.FromNode, Link.ToNode })
		{
			if (!Ids.Contains(Node))
			{
				Add(EMapForgeSeverity::Error, Ids.Contains(Link.FromNode) ? Link.FromNode : NAME_None, NAME_None, FString::Printf(TEXT("Link %s.%s <-> %s.%s refers to unknown node '%s'."),
					*Link.FromNode.ToString(), *Link.FromPortal.ToString(), *Link.ToNode.ToString(), *Link.ToPortal.ToString(), *Node.ToString()));
			}
		}
		UseSlot(Link.FromNode, Link.FromPortal);
		UseSlot(Link.ToNode, Link.ToPortal);
		for (const FInstancedStruct& Condition : Link.Conditions)
		{
			if (!Condition.GetPtr<FMapForgeLinkCondition>())
			{
				Add(EMapForgeSeverity::Warning, Link.FromNode, Link.FromPortal, FString::Printf(TEXT("Link %s.%s has an empty condition."), *Link.FromNode.ToString(), *Link.FromPortal.ToString()));
			}
		}
	}

	// Slots side-area rules own, per node (their keys depend on the rolled count).
	TMap<FName, TSet<FName>> SideSlots;
	TSet<FName> SeenRuleNodes;
	for (const FMapForgeSideAreaRules& Entry : Network.SideAreas)
	{
		if (!Ids.Contains(Entry.Node))
		{
			Add(EMapForgeSeverity::Error, NAME_None, NAME_None, FString::Printf(TEXT("Side areas refer to unknown node '%s'."), *Entry.Node.ToString()));
			continue;
		}
		bool bAlready = false;
		SeenRuleNodes.Add(Entry.Node, &bAlready);
		if (bAlready)
		{
			Add(EMapForgeSeverity::Warning, Entry.Node, NAME_None, FString::Printf(TEXT("Node '%s' has more than one side-area entry; they roll as one list."), *Entry.Node.ToString()));
		}
		const FMapForgeWorldNode* Parent = Network.FindNode(Entry.Node);
		TArray<FMapForgePortalSlotInfo> ParentSlots;
		if (Parent && Parent->MapType)
		{
			Parent->MapType->GetPortalSlots(ParentSlots);
		}
		TSet<FName>& Owned = SideSlots.FindOrAdd(Entry.Node);
		for (const FMapForgeSideAreaRule& Rule : Entry.Rules)
		{
			const FString Where = FString::Printf(TEXT("Side areas of '%s' slot '%s'"), *Entry.Node.ToString(), *Rule.PortalSlot.ToString());
			if (Rule.PortalSlot.IsNone())
			{
				Add(EMapForgeSeverity::Error, Entry.Node, NAME_None, FString::Printf(TEXT("Side areas of '%s': a rule has no Portal Slot."), *Entry.Node.ToString()));
				continue;
			}
			bool bSlotTaken = false;
			Owned.Add(Rule.PortalSlot, &bSlotTaken);
			if (bSlotTaken)
			{
				Add(EMapForgeSeverity::Error, Entry.Node, Rule.PortalSlot, Where + TEXT(": two rules use the same slot."));
			}
			if (Rule.MaxCount < Rule.MinCount)
			{
				Add(EMapForgeSeverity::Warning, Entry.Node, Rule.PortalSlot, Where + TEXT(": Max Count < Min Count."));
			}
			if (!Rule.Pool.ContainsByPredicate([](const FMapForgeSideAreaChoice& C) { return C.MapType && C.Weight > 0.f; }))
			{
				Add(EMapForgeSeverity::Warning, Entry.Node, Rule.PortalSlot, Where + TEXT(" have an empty pool (never rolled)."));
			}
			if (Rule.ArrivalPortal.IsNone())
			{
				Add(EMapForgeSeverity::Error, Entry.Node, Rule.PortalSlot, Where + TEXT(" have no Arrival Portal."));
			}
			for (const FMapForgeSideAreaChoice& Choice : Rule.Pool)
			{
				if (!Choice.MapType)
				{
					Add(EMapForgeSeverity::Warning, Entry.Node, Rule.PortalSlot, FString::Printf(TEXT("%s: pool entry '%s' has no Map Type (never rolled)."), *Where, *Choice.Name.ToString()));
					continue;
				}
				TArray<FMapForgePortalSlotInfo> ChoiceSlots;
				Choice.MapType->GetPortalSlots(ChoiceSlots);
				TArray<FName> ChoiceKeys;
				Choice.MapType->GetPortalKeys(Choice.VariableOverrides, ChoiceKeys);
				if (!ChoiceSlots.IsEmpty() && !Rule.ArrivalPortal.IsNone() && !ChoiceKeys.Contains(Rule.ArrivalPortal))
				{
					Add(EMapForgeSeverity::Error, Entry.Node, Rule.PortalSlot, FString::Printf(TEXT("%s: pool entry '%s' (Map Type %s) places no arrival portal '%s' (it places: %s)."),
						*Where, *Choice.Name.ToString(), *Choice.MapType->GetName(), *Rule.ArrivalPortal.ToString(), *JoinKeys(ChoiceKeys)));
				}
			}
			if (!ParentSlots.IsEmpty())
			{
				const FMapForgePortalSlotInfo* Slot = ParentSlots.FindByPredicate([&](const FMapForgePortalSlotInfo& S) { return S.Key == Rule.PortalSlot; });
				if (!Slot)
				{
					TArray<FName> SlotKeys;
					for (const FMapForgePortalSlotInfo& S : ParentSlots)
					{
						SlotKeys.AddUnique(S.Key);
					}
					Add(EMapForgeSeverity::Error, Entry.Node, Rule.PortalSlot, FString::Printf(TEXT("%s: Map Type %s has no such portal slot (slots: %s)."), *Where,
						*GetNameSafe(Parent->MapType), *JoinKeys(SlotKeys)));
				}
				else if (!Slot->CountVariable.IsValid())
				{
					Add(EMapForgeSeverity::Error, Entry.Node, Rule.PortalSlot,
						FString::Printf(TEXT("%s: the slot's count (%s) is not bound to an exposed graph variable, so the layout ignores the rolled count."), *Where, *Slot->SourceNodeTitle));
				}
			}
			// Authored links on keys side areas also use.
			for (int32 I = 0; I < FMath::Max(Rule.MaxCount, 0); ++I)
			{
				for (const FName Key : { UE::MapForge::MakeSlotPortalKey(Rule.PortalSlot, I, 1), UE::MapForge::MakeSlotPortalKey(Rule.PortalSlot, I, 2) })
				{
					if (UsedSlots.Contains(TPair<FName, FName>(Entry.Node, Key)))
					{
						Add(EMapForgeSeverity::Error, Entry.Node, Key, FString::Printf(TEXT("Portal '%s.%s' is used by an authored link and by side areas."), *Entry.Node.ToString(), *Key.ToString()));
					}
				}
			}
		}
	}

	// Portals of the layout nobody links (players would find a dead portal).
	TArray<FMapForgePortalSlotInfo> Slots;
	for (const FMapForgeWorldNode& Node : Network.Nodes)
	{
		const TArray<FName>* Keys = NodeKeys.Find(Node.Id);
		if (!Keys)
		{
			continue;
		}
		Slots.Reset();
		Node.MapType->GetPortalSlots(Slots);
		const TSet<FName>* Owned = SideSlots.Find(Node.Id);
		for (const FName Key : *Keys)
		{
			if (UsedSlots.Contains(TPair<FName, FName>(Node.Id, Key)))
			{
				continue;
			}
			// Keys of slots side-area rules fill are linked when the world is rolled.
			const bool bSideSlot = Owned && Slots.ContainsByPredicate([&](const FMapForgePortalSlotInfo& S)
			{
				if (!Owned->Contains(S.Key))
				{
					return false;
				}
				for (int32 I = 0; I < 16; ++I)
				{
					if (S.GetPortalKey(I, 1) == Key || S.GetPortalKey(I, 2) == Key)
					{
						return true;
					}
				}
				return false;
			});
			if (!bSideSlot)
			{
				Add(EMapForgeSeverity::Warning, Node.Id, Key, FString::Printf(TEXT("Portal '%s.%s' is not linked: it leads nowhere."), *Node.Id.ToString(), *Key.ToString()));
			}
		}
	}

	// Reachability from the start node over authored links.
	const FName Start = Network.StartNode;
	if (!Start.IsNone() && Ids.Contains(Start))
	{
		TSet<FName> Reached = { Start };
		TArray<FName> Open = { Start };
		while (!Open.IsEmpty())
		{
			const FName Current = Open.Pop();
			for (const FMapForgeWorldLink& Link : Network.Links)
			{
				const FName Other = Link.FromNode == Current ? Link.ToNode : (Link.ToNode == Current ? Link.FromNode : NAME_None);
				if (!Other.IsNone() && !Reached.Contains(Other))
				{
					Reached.Add(Other);
					Open.Add(Other);
				}
			}
		}
		for (const FMapForgeWorldNode& Node : Network.Nodes)
		{
			if (!Node.Id.IsNone() && !Reached.Contains(Node.Id))
			{
				Add(EMapForgeSeverity::Warning, Node.Id, NAME_None, FString::Printf(TEXT("Node '%s' is unreachable from the start node '%s'."), *Node.Id.ToString(), *Start.ToString()));
			}
		}
	}
}

void UMapForgeWorldAsset::Validate(TArray<FMapForgeWorldIssue>& OutIssues) const
{
	const int32 First = OutIssues.Num();
	if (NetworkRules)
	{
		NetworkRules->Validate(*this, OutIssues);
	}
	// Without rules there is only one network. With them, a few of the smallest and largest ones.
	const int32 NumSeeds = NetworkRules ? 4 : 1;
	for (const float Complexity : { 0.f, 1.f })
	{
		for (int32 Seed = 0; Seed < NumSeeds; ++Seed)
		{
			FMapForgeSessionOptions Options;
			Options.Complexity = Complexity;
			TArray<FMapForgeWorldIssue> Found;
			UE::MapForge::WorldPrivate::ValidateNetwork(MakeNetwork(Seed, Options), Found);
			bool bError = false;
			for (FMapForgeWorldIssue& Issue : Found)
			{
				bError |= Issue.Severity == EMapForgeSeverity::Error;
				if (!MakeArrayView(OutIssues).RightChop(First).ContainsByPredicate([&Issue](const FMapForgeWorldIssue& I) { return I.Message == Issue.Message; }))
				{
					OutIssues.Add(MoveTemp(Issue));
				}
			}
			// The others would mostly repeat it with other names.
			if (bError || !NetworkRules)
			{
				return;
			}
		}
	}
}

FMapForgeSideAreaRules* UMapForgeWorldAsset::FindSideAreaRules(FName Node)
{
	return SideAreas.FindByPredicate([Node](const FMapForgeSideAreaRules& R) { return R.Node == Node; });
}

const FMapForgeSideAreaRules* UMapForgeWorldAsset::FindSideAreaRules(FName Node) const
{
	return SideAreas.FindByPredicate([Node](const FMapForgeSideAreaRules& R) { return R.Node == Node; });
}

FName UMapForgeWorldAsset::MakeUniqueNodeId(FName Base) const
{
	if (Base.IsNone())
	{
		Base = TEXT("Map");
	}
	if (!FindNode(Base))
	{
		return Base;
	}
	for (int32 Suffix = 2;; ++Suffix)
	{
		const FName Candidate(*FString::Printf(TEXT("%s%d"), *Base.ToString(), Suffix));
		if (!FindNode(Candidate))
		{
			return Candidate;
		}
	}
}

int32 UMapForgeWorldAsset::AddNode(FName Id, UMapForgeMapType* MapType, const FVector2D& EditorPosition)
{
	FMapForgeWorldNode Node;
	Node.Id = MakeUniqueNodeId(Id);
	Node.MapType = MapType;
	Node.EditorPosition = EditorPosition;
	return Nodes.Add(MoveTemp(Node));
}

bool UMapForgeWorldAsset::RemoveNode(FName Id)
{
	const int32 Removed = Nodes.RemoveAll([Id](const FMapForgeWorldNode& N) { return N.Id == Id; });
	if (Removed == 0)
	{
		return false;
	}
	Links.RemoveAll([Id](const FMapForgeWorldLink& L) { return L.FromNode == Id || L.ToNode == Id; });
	SideAreas.RemoveAll([Id](const FMapForgeSideAreaRules& R) { return R.Node == Id; });
	if (StartNode == Id)
	{
		StartNode = NAME_None;
	}
	return true;
}

bool UMapForgeWorldAsset::RenameNode(FName OldId, FName NewId)
{
	FMapForgeWorldNode* Node = Nodes.FindByPredicate([OldId](const FMapForgeWorldNode& N) { return N.Id == OldId; });
	if (!Node || NewId.IsNone() || (NewId != OldId && FindNode(NewId)))
	{
		return false;
	}
	Node->Id = NewId;
	for (FMapForgeWorldLink& Link : Links)
	{
		Link.FromNode = Link.FromNode == OldId ? NewId : Link.FromNode;
		Link.ToNode = Link.ToNode == OldId ? NewId : Link.ToNode;
	}
	for (FMapForgeSideAreaRules& Rules : SideAreas)
	{
		Rules.Node = Rules.Node == OldId ? NewId : Rules.Node;
	}
	StartNode = StartNode == OldId ? NewId : StartNode;
	return true;
}

int32 UMapForgeWorldAsset::ConnectPortals(FName FromNode, FName FromPortal, FName ToNode, FName ToPortal)
{
	if (!FindNode(FromNode) || !FindNode(ToNode) || FromPortal.IsNone() || ToPortal.IsNone() || (FromNode == ToNode && FromPortal == ToPortal))
	{
		return INDEX_NONE;
	}
	DisconnectPortal(FromNode, FromPortal);
	DisconnectPortal(ToNode, ToPortal);
	FMapForgeWorldLink Link;
	Link.FromNode = FromNode;
	Link.FromPortal = FromPortal;
	Link.ToNode = ToNode;
	Link.ToPortal = ToPortal;
	return Links.Add(MoveTemp(Link));
}

int32 UMapForgeWorldAsset::DisconnectPortal(FName Node, FName Portal)
{
	return Links.RemoveAll([&](const FMapForgeWorldLink& L)
	{
		return (L.FromNode == Node && L.FromPortal == Portal) || (L.ToNode == Node && L.ToPortal == Portal);
	});
}

void UMapForgeWorldAsset::GetNodePortalKeys(FName NodeId, TArray<FName>& OutKeys) const
{
	const FMapForgeWorldNode* Node = FindNode(NodeId);
	if (!Node || !Node->MapType)
	{
		return;
	}
	Node->MapType->GetPortalKeys(Node->VariableOverrides, OutKeys);
	if (const FMapForgeSideAreaRules* Rules = FindSideAreaRules(NodeId))
	{
		// Side slots: their keys exist only once rolled; show the slot itself.
		for (const FMapForgeSideAreaRule& Rule : Rules->Rules)
		{
			if (!Rule.PortalSlot.IsNone())
			{
				OutKeys.AddUnique(Rule.PortalSlot);
			}
		}
	}
	OutKeys.Sort(FNameLexicalLess());
}

#if WITH_EDITOR
EDataValidationResult UMapForgeWorldAsset::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	TArray<FString> Errors;
	TArray<FString> Warnings;
	Validate(Errors, Warnings);
	for (const FString& E : Errors)
	{
		Context.AddError(FText::FromString(E));
	}
	for (const FString& W : Warnings)
	{
		Context.AddWarning(FText::FromString(W));
	}
	return Errors.IsEmpty() ? Result : EDataValidationResult::Invalid;
}
#endif

#undef LOCTEXT_NAMESPACE
