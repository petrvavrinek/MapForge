#include "Graph/MapForgeGraph.h"

#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeNode.h"
#include "MapForgeModule.h"
#include "Nodes/MapForgeNodes_Cache.h"
#include "Nodes/MapForgeNodes_Subgraph.h"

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

bool UMapForgeGraph::BindParameter(FName NodeName, FName PropertyName, FName ParameterName, double DefaultValue)
{
	UMapForgeNode* Node = FindNodeByName(NodeName);
	if (!Node)
	{
		UE_LOG(LogMapForge, Error, TEXT("%s: BindParameter could not find node '%s'."), *GetName(), *NodeName.ToString());
		return false;
	}

	Modify();
	Node->Modify();

	FMapForgeParameter* Param = Parameters.FindByPredicate([ParameterName](const FMapForgeParameter& P) { return P.Name == ParameterName; });
	if (!Param)
	{
		Param = &Parameters.AddDefaulted_GetRef();
		Param->Name = ParameterName;
	}
	Param->Value = DefaultValue;

	FMapForgeParameterBinding* Binding = Node->ParameterBindings.FindByPredicate([PropertyName](const FMapForgeParameterBinding& B) { return B.PropertyName == PropertyName; });
	if (!Binding)
	{
		Binding = &Node->ParameterBindings.AddDefaulted_GetRef();
		Binding->PropertyName = PropertyName;
	}
	Binding->ParameterName = ParameterName;
	return true;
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

TSharedPtr<const FMapForgeCompiledGraph> UMapForgeGraph::Compile(TArray<FMapForgeDiagnostic>& OutDiagnostics) const
{
	return FMapForgeCompiler::Compile(*this, OutDiagnostics);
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

void UMapForgeGraph::GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots) const
{
	TSet<const UMapForgeGraph*> Visited;
	TFunction<void(const UMapForgeGraph&)> Visit = [&](const UMapForgeGraph& Graph)
	{
		bool bAlready = false;
		Visited.Add(&Graph, &bAlready);
		if (bAlready)
		{
			return; // Recursive subgraphs are a compile error; just stop here.
		}
		for (const UMapForgeNode* Node : Graph.Nodes)
		{
			if (Node)
			{
				Node->GetPortalSlots(OutSlots);
				if (const UMapForgeGraph* Sub = Node->GetSubgraph())
				{
					Visit(*Sub);
				}
			}
		}
	};
	Visit(*this);
	OutSlots.StableSort([](const FMapForgePortalSlotInfo& A, const FMapForgePortalSlotInfo& B) { return A.Key.LexicalLess(B.Key); });
}
