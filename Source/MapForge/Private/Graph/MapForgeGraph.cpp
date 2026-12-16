#include "Graph/MapForgeGraph.h"

#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeNode.h"
#include "MapForgeModule.h"
#include "Nodes/MapForgeNodes_Cache.h"
#include "Nodes/MapForgeNodes_Subgraph.h"
#include "Nodes/MapForgeNodes_Values.h"

UMapForgeNode* UMapForgeGraph::AddNode(TSubclassOf<UMapForgeNode> NodeClass, FName NodeName)
{
	if (!NodeClass || NodeClass->HasAnyClassFlags(CLASS_Abstract))
	{
		UE_LOG(LogMapForge, Error, TEXT("%s: AddNode needs a non-abstract node class."), *GetName());
		return nullptr;
	}

	Modify();
	UMapForgeNode* Node = NewObject<UMapForgeNode>(this, NodeClass, NAME_None, RF_Transactional);
	Node->NodeName = NodeName;
	Nodes.Add(Node);
	return Node;
}

bool UMapForgeGraph::AddLink(FName FromNodeName, FName FromPin, FName ToNodeName, FName ToPin)
{
	const UMapForgeNode* From = FindNodeByName(FromNodeName);
	const UMapForgeNode* To = FindNodeByName(ToNodeName);
	if (!From || !To)
	{
		UE_LOG(LogMapForge, Error, TEXT("%s: AddLink could not find node '%s'."), *GetName(), *(From ? ToNodeName : FromNodeName).ToString());
		return false;
	}

	Modify();
	FMapForgeGraphLink& Link = Links.AddDefaulted_GetRef();
	Link.FromNode = From->GetNodeGuid();
	Link.FromPin = FromPin;
	Link.ToNode = To->GetNodeGuid();
	Link.ToPin = ToPin;
#if WITH_EDITORONLY_DATA
	Link.FromNodeName = FromNodeName;
	Link.ToNodeName = ToNodeName;
#endif
	return true;
}

TConstArrayView<FPropertyBagPropertyDesc> UMapForgeGraph::GetVariables() const
{
	const UPropertyBag* Struct = Variables.GetPropertyBagStruct();
	return Struct ? Struct->GetPropertyDescs() : TConstArrayView<FPropertyBagPropertyDesc>();
}

void UMapForgeGraph::EditVariables(TFunctionRef<void(TArray<FPropertyBagPropertyDesc>&)> Edit)
{
	TArray<FPropertyBagPropertyDesc> Descs(GetVariables());
	Edit(Descs);
	if (Descs.IsEmpty())
	{
		Variables.Reset();
		return;
	}
	for (FPropertyBagPropertyDesc& Desc : Descs)
	{
		Desc.CachedProperty = nullptr;
	}
	Variables.MigrateToNewBagStruct(UPropertyBag::GetOrCreateFromDescs(Descs));
}

FName UMapForgeGraph::MakeUniqueVariableName(FName Base, const FGuid& Ignore) const
{
	const FString Valid = Base.IsNone() ? FString(TEXT("NewVariable")) : FInstancedPropertyBag::SanitizePropertyName(Base).ToString();
	FName Candidate(*Valid);
	for (int32 Suffix = 2;; ++Suffix)
	{
		const FPropertyBagPropertyDesc* Existing = FindVariable(Candidate);
		if (!Existing || Existing->ID == Ignore)
		{
			return Candidate;
		}
		Candidate = FName(*FString::Printf(TEXT("%s%d"), *Valid, Suffix));
	}
}

FGuid UMapForgeGraph::AddVariable(FName VariableName, const FMapForgeValueType& Type, const FGuid& Id)
{
	if (!Type.IsSupported() || (Id.IsValid() && FindVariable(Id)))
	{
		return FGuid();
	}
	Modify();
	FPropertyBagPropertyDesc Desc(MakeUniqueVariableName(VariableName), Type.Type, Type.TypeObject);
	Desc.ID = Id.IsValid() ? Id : FGuid::NewGuid();
	EditVariables([&Desc](TArray<FPropertyBagPropertyDesc>& Descs) { Descs.Add(Desc); });
	return Desc.ID;
}

bool UMapForgeGraph::RemoveVariable(const FGuid& Id)
{
	if (!FindVariable(Id))
	{
		return false;
	}
	Modify();
	for (UMapForgeNode* Node : Nodes)
	{
		if (Node && Node->Bindings.ContainsByPredicate([&Id](const FMapForgeBinding& B) { return B.Variable == Id; }))
		{
			Node->Modify();
			Node->Bindings.RemoveAll([&Id](const FMapForgeBinding& B) { return B.Variable == Id; });
		}
	}
	EditVariables([&Id](TArray<FPropertyBagPropertyDesc>& Descs) { Descs.RemoveAll([&Id](const FPropertyBagPropertyDesc& D) { return D.ID == Id; }); });
	PrivateVariables.Remove(Id);
	return true;
}

bool UMapForgeGraph::RenameVariable(const FGuid& Id, FName NewName)
{
	const FPropertyBagPropertyDesc* Variable = FindVariable(Id);
	const FPropertyBagPropertyDesc* Taken = FindVariable(NewName);
	if (!Variable || NewName.IsNone() || (Taken && Taken->ID != Id) || !FInstancedPropertyBag::IsPropertyNameValid(NewName))
	{
		return false;
	}
	Modify();
	EditVariables([&](TArray<FPropertyBagPropertyDesc>& Descs) { Descs.FindByPredicate([&Id](const FPropertyBagPropertyDesc& D) { return D.ID == Id; })->Name = NewName; });
	return true;
}

bool UMapForgeGraph::SetVariableType(const FGuid& Id, const FMapForgeValueType& Type)
{
	if (!FindVariable(Id) || !Type.IsSupported())
	{
		return false;
	}
	Modify();
	const FInstancedPropertyBag Old = Variables;
	EditVariables([&](TArray<FPropertyBagPropertyDesc>& Descs)
	{
		FPropertyBagPropertyDesc* Desc = Descs.FindByPredicate([&Id](const FPropertyBagPropertyDesc& D) { return D.ID == Id; });
		Desc->ValueType = Type.Type;
		Desc->ValueTypeObject = Type.TypeObject;
	});
	UE::MapForge::SetBagValue(Variables, Id, UE::MapForge::GetBagValue(Old, Id));
	return true;
}

bool UMapForgeGraph::SetVariableDefault(const FGuid& Id, const FMapForgeValueRef& Value)
{
	Modify();
	return UE::MapForge::SetBagValue(Variables, Id, Value);
}

void UMapForgeGraph::SetVariableExposed(const FGuid& Id, bool bExposed)
{
	Modify();
	if (bExposed)
	{
		PrivateVariables.Remove(Id);
	}
	else if (FindVariable(Id))
	{
		PrivateVariables.AddUnique(Id);
	}
}

bool UMapForgeGraph::MoveVariable(const FGuid& Id, int32 NewIndex)
{
	if (!FindVariable(Id))
	{
		return false;
	}
	Modify();
	EditVariables([&](TArray<FPropertyBagPropertyDesc>& Descs)
	{
		const int32 OldIndex = Descs.IndexOfByPredicate([&Id](const FPropertyBagPropertyDesc& D) { return D.ID == Id; });
		const FPropertyBagPropertyDesc Desc = Descs[OldIndex];
		Descs.RemoveAt(OldIndex);
		Descs.Insert(Desc, FMath::Clamp(NewIndex, 0, Descs.Num()));
	});
	return true;
}

void UMapForgeGraph::ResetVariables()
{
	Modify();
	Variables.Reset();
	PrivateVariables.Reset();
}

void UMapForgeGraph::FindVariableUses(const FGuid& Id, TArray<FMapForgeVariableUse>& OutUses) const
{
	for (const UMapForgeNode* Node : Nodes)
	{
		if (!Node)
		{
			continue;
		}
		if (const UMapForgeNode_GetVariable* Get = Cast<UMapForgeNode_GetVariable>(Node); Get && Get->Variable == Id)
		{
			OutUses.Add({ Node });
		}
		for (const FMapForgeBinding& Binding : Node->Bindings)
		{
			if (!Binding.bShowAsPin && Binding.Variable == Id)
			{
				OutUses.Add({ Node, Binding.Setting });
			}
		}
	}
}

#if WITH_EDITOR
FString UMapForgeGraph::GetVariableMetaData(const FGuid& Id, FName Key) const
{
	const FPropertyBagPropertyDesc* Variable = FindVariable(Id);
	return Variable ? Variable->GetMetaData(Key) : FString();
}

void UMapForgeGraph::SetVariableMetaData(const FGuid& Id, FName Key, const FString& Value)
{
	if (!FindVariable(Id) || GetVariableMetaData(Id, Key) == Value)
	{
		return;
	}
	Modify();
	EditVariables([&](TArray<FPropertyBagPropertyDesc>& Descs)
	{
		FPropertyBagPropertyDesc* Desc = Descs.FindByPredicate([&Id](const FPropertyBagPropertyDesc& D) { return D.ID == Id; });
		if (Value.IsEmpty())
		{
			Desc->RemoveMetadata(Key);
		}
		else
		{
			Desc->SetMetaData(Key, Value);
		}
	});
}
#endif

bool UMapForgeGraph::AddVariableByTypeName(FName VariableName, const FString& TypeName, const FString& DefaultValue, bool bExposed)
{
	FMapForgeValueType Type;
	if (TypeName == TEXT("Bool")) { Type.Type = EPropertyBagPropertyType::Bool; }
	else if (TypeName == TEXT("Int")) { Type.Type = EPropertyBagPropertyType::Int32; }
	else if (TypeName == TEXT("Float")) { Type.Type = EPropertyBagPropertyType::Double; }
	else if (TypeName == TEXT("Name")) { Type.Type = EPropertyBagPropertyType::Name; }
	else if (TypeName == TEXT("Vector2D")) { Type = { EPropertyBagPropertyType::Struct, TBaseStructure<FVector2D>::Get() }; }
	else if (TypeName == TEXT("GameplayTag")) { Type = { EPropertyBagPropertyType::Struct, FGameplayTag::StaticStruct() }; }
	else if (TypeName == TEXT("GameplayTagContainer")) { Type = { EPropertyBagPropertyType::Struct, FGameplayTagContainer::StaticStruct() }; }
	else if (const UObject* TypeObject = FSoftObjectPath(TypeName).TryLoad())
	{
		Type = { TypeObject->IsA<UEnum>() ? EPropertyBagPropertyType::Enum : EPropertyBagPropertyType::Object, TypeObject };
	}
	if (!Type.IsSupported() || VariableName.IsNone() || !FInstancedPropertyBag::IsPropertyNameValid(VariableName))
	{
		UE_LOG(LogMapForge, Error, TEXT("%s: AddVariable cannot add '%s' of type '%s'."), *GetName(), *VariableName.ToString(), *TypeName);
		return false;
	}
	const FPropertyBagPropertyDesc* Existing = FindVariable(VariableName);
	FGuid Id = Existing ? Existing->ID : FGuid();
	if (Existing)
	{
		SetVariableType(Id, Type);
	}
	else
	{
		const FGuid NamedId = UE::MapForge::MakeVariableId(VariableName);
		Id = AddVariable(VariableName, Type, FindVariable(NamedId) ? FGuid() : NamedId);
	}
	SetVariableExposed(Id, bExposed);
	if (DefaultValue.IsEmpty())
	{
		return true;
	}
	FMapForgeVariableOverrides Parsed;
	return Parsed.SetText(this, VariableName, DefaultValue) && SetVariableDefault(Id, Parsed.Find(Id));
}

bool UMapForgeGraph::BindVariable(FName NodeName, const FString& Setting, FName VariableName)
{
	UMapForgeNode* Node = FindNodeByName(NodeName);
	const FPropertyBagPropertyDesc* Variable = FindVariable(VariableName);
	if (!Node || !Variable)
	{
		UE_LOG(LogMapForge, Error, TEXT("%s: BindVariable could not find %s '%s'."), *GetName(), Node ? TEXT("variable") : TEXT("node"), *(Node ? VariableName : NodeName).ToString());
		return false;
	}
	const FMapForgeSettingPath Path = UE::MapForge::ParseSettingPath(*Node, Setting);
	const FMapForgeValueType SettingType = UE::MapForge::GetSettingType(*Node, Path);
	if (!SettingType.CanAssignFrom(FMapForgeValueType::FromVariable(*Variable)))
	{
		UE_LOG(LogMapForge, Error, TEXT("%s: BindVariable cannot bind '%s' (%s) of node '%s' to variable '%s' (%s)."), *GetName(), *Setting, *SettingType.ToString(),
			*NodeName.ToString(), *VariableName.ToString(), *FMapForgeValueType::FromVariable(*Variable).ToString());
		return false;
	}
	Modify();
	Node->BindToVariable(Path, Variable->ID);
	return true;
}

bool UMapForgeGraph::BindNumber(FName NodeName, const FString& Setting, FName VariableName, double DefaultValue)
{
	UMapForgeNode* Node = FindNodeByName(NodeName);
	if (Node && !FindVariable(VariableName))
	{
		const FMapForgeValueType Type = UE::MapForge::GetSettingType(*Node, UE::MapForge::ParseSettingPath(*Node, Setting));
		if (Type.IsNumeric())
		{
			// A renamed variable keeps the id made from its old name.
			const FGuid NamedId = UE::MapForge::MakeVariableId(VariableName);
			AddVariable(VariableName, Type, FindVariable(NamedId) ? FGuid() : NamedId);
		}
	}
	if (!BindVariable(NodeName, Setting, VariableName))
	{
		return false;
	}
	return SetVariableDefault(FindVariable(VariableName)->ID, FMapForgeValueRef(DefaultValue));
}

UMapForgeNode* UMapForgeGraph::FindNodeByName(FName NodeName) const
{
	for (UMapForgeNode* Node : Nodes)
	{
		if (Node && Node->GetNodeName() == NodeName)
		{
			return Node;
		}
	}
	return nullptr;
}

UMapForgeNode* UMapForgeGraph::FindNodeByGuid(const FGuid& Guid) const
{
	for (UMapForgeNode* Node : Nodes)
	{
		if (Node && Node->GetNodeGuid() == Guid)
		{
			return Node;
		}
	}
	return nullptr;
}

bool UMapForgeGraph::Validate()
{
	TArray<FMapForgeDiagnostic> Diagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Compile(Diagnostics);
	UE::MapForge::LogDiagnostics(Diagnostics, FString::Printf(TEXT("%s: "), *GetName()));
	if (Compiled)
	{
		UE_LOG(LogMapForge, Log, TEXT("%s: compiled OK (%d nodes, version %016llx)."), *GetName(), Compiled->Nodes.Num(), Compiled->GraphVersion);
	}
	return Compiled.IsValid();
}

bool UMapForgeGraph::IsSubgraph() const
{
	return Nodes.ContainsByPredicate([](const UMapForgeNode* Node) { return Node && Node->IsA<UMapForgeNode_SubgraphOutput>(); });
}

TSharedPtr<const FMapForgeCompiledGraph> UMapForgeGraph::Compile(TArray<FMapForgeDiagnostic>& OutDiagnostics, const FMapForgeVariableOverrides& Overrides) const
{
	TSharedPtr<const FMapForgeCompiledGraph> Compiled = FMapForgeCompiler::Compile(*this, OutDiagnostics);
	return Compiled && !Overrides.IsEmpty() ? FMapForgeCompiler::ApplyOverrides(Compiled.ToSharedRef(), Overrides, OutDiagnostics) : Compiled;
}

#if WITH_EDITOR
int32 UMapForgeGraph::RemoveDanglingLinks()
{
	TSet<FGuid> Guids;
	for (const UMapForgeNode* Node : Nodes)
	{
		if (Node)
		{
			Guids.Add(Node->GetNodeGuid());
		}
	}
	auto IsDangling = [&Guids](const FMapForgeGraphLink& Link)
	{
		return (Link.FromNode.IsValid() && !Guids.Contains(Link.FromNode)) || (Link.ToNode.IsValid() && !Guids.Contains(Link.ToNode));
	};
	if (!Links.ContainsByPredicate(IsDangling))
	{
		return 0;
	}
	Modify();
	return Links.RemoveAll(IsDangling);
}

void UMapForgeGraph::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	FixupAfterEdit();
	UE::MapForge::RefreshUseCachedTypes(*this);
}

void UMapForgeGraph::FixupAfterEdit()
{
	// Duplicated array entries copy the GUID: the later copy gets a new one.
	TSet<FGuid> Seen;
	for (UMapForgeNode* Node : Nodes)
	{
		if (!Node)
		{
			continue;
		}
		if (!Node->NodeGuid.IsValid() || Seen.Contains(Node->NodeGuid))
		{
			Node->RegenerateGuid();
		}
		Seen.Add(Node->NodeGuid);
		Node->FixupElementIds();
		Node->RemoveStaleBindings();
	}

	// Names typed by the user win when they resolve; otherwise refresh names from GUIDs (handles renames).
	for (FMapForgeGraphLink& Link : Links)
	{
		auto Sync = [this](FName& Name, FGuid& Guid)
		{
			if (const UMapForgeNode* ByName = Name.IsNone() ? nullptr : FindNodeByName(Name))
			{
				Guid = ByName->GetNodeGuid();
			}
			else if (const UMapForgeNode* ByGuid = FindNodeByGuid(Guid))
			{
				Name = ByGuid->GetNodeName();
			}
		};
		Sync(Link.FromNodeName, Link.FromNode);
		Sync(Link.ToNodeName, Link.ToNode);
	}
}
#endif

namespace UE::MapForge::GraphPrivate
{
	/** Works out setting values of an authored graph without compiling it. */
	class FValueResolver
	{
	public:
		FValueResolver(const UMapForgeGraph& InGraph, const FMapForgeVariableOverrides& Overrides) : Graph(InGraph), Values(InGraph.GetVariableBag())
		{
			for (const FPropertyBagPropertyDesc& Entry : Overrides.GetEntries())
			{
				if (Graph.IsVariableExposed(Entry.ID))
				{
					SetBagValue(Values, Entry.ID, Overrides.Find(Entry.ID));
				}
			}
		}

		/**
		 * The value a generation would use; unset for an inner variable of a Subgraph node that keeps its default.
		 * OutVariable is set if the setting takes it directly from a variable.
		 */
		TOptional<FMapForgeValueRef> Resolve(const UMapForgeNode& Node, const FMapForgeSettingPath& Setting, FGuid& OutVariable, int32 Depth = 0) const
		{
			const FMapForgeBinding* Binding = Node.FindBinding(Setting);
			FMapForgeValueRef Value;
			if (Binding && !Binding->bShowAsPin)
			{
				Value = GetBagValue(Values, Binding->Variable);
				OutVariable = Value.Property ? Binding->Variable : FGuid();
			}
			else if (Binding || Node.IsA<UMapForgeValueNode>())
			{
				const FName PinName = Setting.GetPinName();
				const FMapForgeGraphLink* Link = Graph.Links.FindByPredicate([&](const FMapForgeGraphLink& L) { return L.ToNode == Node.GetNodeGuid() && L.ToPin == PinName; });
				const UMapForgeValueNode* Source = Link ? Cast<UMapForgeValueNode>(Graph.FindNodeByGuid(Link->FromNode)) : nullptr;
				if (const UMapForgeNode_GetVariable* Get = Cast<UMapForgeNode_GetVariable>(Source))
				{
					Value = GetBagValue(Values, Get->Variable);
					OutVariable = Value.Property ? Get->Variable : FGuid();
				}
				else if (Source && Depth < 64) // Deeper: a cycle, which the compiler reports.
				{
					return FMapForgeValueRef(Source->Evaluate([&](FName Property)
					{
						FGuid Ignored;
						return Resolve(*Source, FMapForgeSettingPath(Property), Ignored, Depth + 1).Get(FMapForgeValueRef()).ToNumber();
					}));
				}
			}
			Value = Value.Property ? Value : GetSettingValue(Node, Setting);
			return Value.Property ? TOptional<FMapForgeValueRef>(Value) : TOptional<FMapForgeValueRef>();
		}

	private:
		const UMapForgeGraph& Graph;
		FInstancedPropertyBag Values;
	};

	void GatherPortalSlots(const UMapForgeGraph& Graph, const FMapForgeVariableOverrides& Overrides, TArray<const UMapForgeGraph*>& CallStack, TArray<FMapForgePortalSlotInfo>& OutSlots)
	{
		if (CallStack.Contains(&Graph))
		{
			return; // Recursive subgraphs are a compile error; just stop here.
		}
		CallStack.Add(&Graph);
		const FValueResolver Resolver(Graph, Overrides);
		for (const UMapForgeNode* Node : Graph.Nodes)
		{
			if (!Node)
			{
				continue;
			}
			const int32 FirstOwn = OutSlots.Num();
			Node->GetPortalSlots(OutSlots);
			for (int32 Index = FirstOwn; Index < OutSlots.Num(); ++Index)
			{
				FMapForgePortalSlotInfo& Slot = OutSlots[Index];
				if (Slot.CountSetting.IsValid())
				{
					FGuid Variable;
					const TOptional<FMapForgeValueRef> Count = Resolver.Resolve(*Node, Slot.CountSetting, Variable);
					Slot.Count = Count ? FMath::Max(FMath::RoundToInt32(Count->ToNumber()), 0) : Slot.Count;
					Slot.CountVariable = Graph.IsVariableExposed(Variable) ? Variable : FGuid();
				}
			}

			const UMapForgeGraph* Inner = Node->GetSubgraph();
			if (!Inner)
			{
				continue;
			}
			FMapForgeVariableOverrides InnerOverrides = Node->GetSubgraphOverrides() ? *Node->GetSubgraphOverrides() : FMapForgeVariableOverrides();
			TMap<FGuid, FGuid> InnerToOuter;
			for (const FMapForgeBinding& Binding : Node->GetBindings())
			{
				if (const FPropertyBagPropertyDesc* Variable = Binding.Setting.Property == UMapForgeNode::SubgraphOverridesName ? Inner->FindVariable(Binding.Setting.Element) : nullptr)
				{
					FGuid Outer;
					if (const TOptional<FMapForgeValueRef> Value = Resolver.Resolve(*Node, Binding.Setting, Outer))
					{
						InnerOverrides.Set(*Variable, *Value);
					}
					InnerToOuter.Add(Variable->ID, Outer);
				}
			}
			const int32 FirstInner = OutSlots.Num();
			GatherPortalSlots(*Inner, InnerOverrides, CallStack, OutSlots);
			for (int32 Index = FirstInner; Index < OutSlots.Num(); ++Index)
			{
				const FGuid Outer = InnerToOuter.FindRef(OutSlots[Index].CountVariable);
				OutSlots[Index].CountVariable = Graph.IsVariableExposed(Outer) ? Outer : FGuid();
			}
		}
		CallStack.Pop();
	}
}

void UMapForgeGraph::GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots, const FMapForgeVariableOverrides& Overrides) const
{
	TArray<const UMapForgeGraph*> CallStack;
	UE::MapForge::GraphPrivate::GatherPortalSlots(*this, Overrides, CallStack, OutSlots);
	OutSlots.StableSort([](const FMapForgePortalSlotInfo& A, const FMapForgePortalSlotInfo& B) { return A.Key.LexicalLess(B.Key); });
}
