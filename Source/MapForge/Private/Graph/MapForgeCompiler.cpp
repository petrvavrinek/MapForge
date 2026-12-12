#include "Graph/MapForgeCompiledGraph.h"

#include "Graph/MapForgeGraph.h"
#include "Hash/CityHash.h"
#include "Nodes/MapForgeNode_LayoutOutput.h"
#include "Nodes/MapForgeNodes_Cache.h"
#include "Nodes/MapForgeNodes_Subgraph.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

FGuid UE::MapForge::CombineGuids(const FGuid& A, const FGuid& B)
{
	if (!A.IsValid())
	{
		return B;
	}
	const uint32 Words[8] = { A.A, A.B, A.C, A.D, B.A, B.B, B.C, B.D };
	const char* Bytes = reinterpret_cast<const char*>(Words);
	const uint64 Hi = CityHash64WithSeed(Bytes, sizeof(Words), 0x4d6170466f726765ull); // "MapForge"
	const uint64 Lo = CityHash64WithSeed(Bytes, sizeof(Words), 0x5375626772617068ull); // "Subgraph"
	return FGuid(uint32(Hi >> 32), uint32(Hi), uint32(Lo >> 32), uint32(Lo));
}

int32 FMapForgeCompiledGraph::FindParameter(FName Name) const
{
	return Parameters.IndexOfByPredicate([Name](const FMapForgeParameter& P) { return P.Name == Name; });
}

TArray<double> FMapForgeCompiledGraph::ResolveParameters(TConstArrayView<FMapForgeParameter> Overrides, TArray<FMapForgeDiagnostic>& OutDiagnostics) const
{
	TArray<double> Values;
	Values.Reserve(Parameters.Num());
	for (const FMapForgeParameter& P : Parameters)
	{
		Values.Add(P.Value);
	}

	for (const FMapForgeParameter& Override : Overrides)
	{
		const int32 Index = FindParameter(Override.Name);
		if (Index == INDEX_NONE)
		{
			FMapForgeDiagnostic& D = OutDiagnostics.AddDefaulted_GetRef();
			D.Severity = EMapForgeSeverity::Warning;
			D.Message = FString::Printf(TEXT("Parameter override '%s' does not match any parameter of graph %s; ignored."), *Override.Name.ToString(), *GraphName);
			continue;
		}
		Values[Index] = Override.Value;
	}
	return Values;
}

namespace UE::MapForge::Private
{
	struct FCompileNode
	{
		const UMapForgeNode* Node = nullptr;
		FString Title;
		FMapForgePinDeclarations Pins;
		/** Per input pin: (source graph index, source output index), in link order. */
		TArray<TArray<TPair<int32, int32>>> InputLinks;
	};

	class FCompileContext
	{
	public:
		explicit FCompileContext(TArray<FMapForgeDiagnostic>& InDiagnostics) : Diagnostics(InDiagnostics) {}

		void Error(const FString& Message, const FCompileNode* Node = nullptr) { Add(EMapForgeSeverity::Error, Message, Node); }
		void Warning(const FString& Message, const FCompileNode* Node = nullptr) { Add(EMapForgeSeverity::Warning, Message, Node); }
		void Error(const FString& Message, const UMapForgeNode& Node) { Add(EMapForgeSeverity::Error, Message, Node.GetNodeGuid(), Node.GetNodeTitle()); }
		void Warning(const FString& Message, const UMapForgeNode& Node) { Add(EMapForgeSeverity::Warning, Message, Node.GetNodeGuid(), Node.GetNodeTitle()); }

		bool bHasErrors = false;

	private:
		void Add(EMapForgeSeverity Severity, const FString& Message, const FCompileNode* Node)
		{
			Add(Severity, Message, Node ? Node->Node->GetNodeGuid() : FGuid(), Node ? Node->Title : FString());
		}

		void Add(EMapForgeSeverity Severity, const FString& Message, const FGuid& NodeGuid, const FString& NodeTitle)
		{
			FMapForgeDiagnostic& D = Diagnostics.AddDefaulted_GetRef();
			D.Severity = Severity;
			D.Message = Message;
			D.NodeGuid = NodeGuid;
			D.NodeTitle = NodeTitle;
			bHasErrors |= Severity == EMapForgeSeverity::Error;
		}

		TArray<FMapForgeDiagnostic>& Diagnostics;
	};

	FString DescribeNode(const FCompileNode& N)
	{
		return FString::Printf(TEXT("'%s'"), *N.Title);
	}

	bool IsBindableProperty(const FProperty* Property)
	{
		return Property && (Property->IsA<FNumericProperty>() || Property->IsA<FBoolProperty>());
	}

	/** A link of the graph after cached values are resolved, with the index of the authored link it comes from. */
	struct FResolvedLink
	{
		FMapForgeGraphLink Link;
		int32 SourceIndex = INDEX_NONE;
	};

	/**
	 * Resolves Save Cached / Use Cached: each link out of a Use Cached node becomes a link from whatever feeds the Save Cached node of the same name, and both
	 * node kinds leave the compile.
	 * The compiled graph (and its version) is the same as with the links drawn directly.
	 * Fills OutCacheNodes with the nodes to skip.
	 */
	TArray<FResolvedLink> ResolveCachedValues(const UMapForgeGraph& Graph, FCompileContext& Ctx, TSet<const UMapForgeNode*>& OutCacheNodes)
	{
		TMap<FGuid, const UMapForgeNode_SaveCached*> SaveByGuid;
		TMap<FGuid, const UMapForgeNode_UseCached*> UseByGuid;
		TMap<FName, const UMapForgeNode_SaveCached*> SaveByName;
		for (const UMapForgeNode* Node : Graph.Nodes)
		{
			if (const UMapForgeNode_SaveCached* Save = Cast<UMapForgeNode_SaveCached>(Node))
			{
				OutCacheNodes.Add(Save);
				SaveByGuid.Add(Save->GetNodeGuid(), Save);
				if (Save->CacheName.IsNone())
				{
					Ctx.Error(TEXT("Save Cached has no cache name."), *Save);
				}
				else if (const UMapForgeNode_SaveCached* const* Existing = SaveByName.Find(Save->CacheName))
				{
					Ctx.Error(FString::Printf(TEXT("Cache name '%s' is also used by '%s'. Cache names must be unique."), *Save->CacheName.ToString(), *(*Existing)->GetNodeTitle()), *Save);
				}
				else
				{
					SaveByName.Add(Save->CacheName, Save);
				}
				if (Save->Type == EMapForgeDataType::None)
				{
					Ctx.Error(TEXT("Save Cached needs a data type."), *Save);
				}
			}
			else if (const UMapForgeNode_UseCached* Use = Cast<UMapForgeNode_UseCached>(Node))
			{
				OutCacheNodes.Add(Use);
				UseByGuid.Add(Use->GetNodeGuid(), Use);
			}
		}

		// What feeds each cache.
		TMap<FName, TArray<int32>> Sources;
		for (int32 LinkIndex = 0; LinkIndex < Graph.Links.Num(); ++LinkIndex)
		{
			if (const UMapForgeNode_SaveCached* const* Save = SaveByGuid.Find(Graph.Links[LinkIndex].ToNode))
			{
				if (UseByGuid.Contains(Graph.Links[LinkIndex].FromNode))
				{
					Ctx.Error(TEXT("Save Cached cannot read from a Use Cached node. Link the original output instead."), **Save);
					continue;
				}
				Sources.FindOrAdd((*Save)->CacheName).Add(LinkIndex);
			}
		}

		TArray<FResolvedLink> Resolved;
		TSet<const UMapForgeNode*> Reported;
		TSet<FName> UsedCaches;
		for (int32 LinkIndex = 0; LinkIndex < Graph.Links.Num(); ++LinkIndex)
		{
			const FMapForgeGraphLink& Link = Graph.Links[LinkIndex];
			if (SaveByGuid.Contains(Link.ToNode))
			{
				continue; // Consumed through the Use Cached nodes.
			}
			const UMapForgeNode_UseCached* const* UsePtr = UseByGuid.Find(Link.FromNode);
			if (!UsePtr)
			{
				Resolved.Add({ Link, LinkIndex });
				continue;
			}

			const UMapForgeNode_UseCached* Use = *UsePtr;
			const UMapForgeNode_SaveCached* const* Save = SaveByName.Find(Use->CacheName);
			const TArray<int32>* CacheSources = Sources.Find(Use->CacheName);
			bool bAlreadyReported = false;
			if (!Save)
			{
				Reported.Add(Use, &bAlreadyReported);
				if (!bAlreadyReported)
				{
					Ctx.Error(Use->CacheName.IsNone()
						? TEXT("Use Cached has no cache name. Pick one in the details panel.")
						: FString::Printf(TEXT("No Save Cached node is named '%s'."), *Use->CacheName.ToString()), *Use);
				}
				continue;
			}
			UsedCaches.Add(Use->CacheName);
			if (!CacheSources || CacheSources->Num() != 1)
			{
				Reported.Add(*Save, &bAlreadyReported);
				if (!bAlreadyReported)
				{
					Ctx.Error(!CacheSources
						? TEXT("Save Cached is used but nothing is connected to its input.")
						: TEXT("Save Cached input accepts one link."), **Save);
				}
				continue;
			}
			if (Use->Type != (*Save)->Type)
			{
				Reported.Add(Use, &bAlreadyReported);
				if (!bAlreadyReported)
				{
					Ctx.Warning(FString::Printf(TEXT("Shows type %s, but cache '%s' holds %s. Reopen the graph editor to refresh it."),
						*UE::MapForge::DataTypeToString(Use->Type), *Use->CacheName.ToString(), *UE::MapForge::DataTypeToString((*Save)->Type)), *Use);
				}
			}

			const FMapForgeGraphLink& Source = Graph.Links[(*CacheSources)[0]];
			FResolvedLink& Out = Resolved.AddDefaulted_GetRef();
			Out.Link = Link;
			Out.Link.FromNode = Source.FromNode;
			Out.Link.FromPin = Source.FromPin;
#if WITH_EDITORONLY_DATA
			Out.Link.FromNodeName = Source.FromNodeName;
#endif
			Out.SourceIndex = LinkIndex;
		}

		for (const TPair<FName, const UMapForgeNode_SaveCached*>& Pair : SaveByName)
		{
			if (!UsedCaches.Contains(Pair.Key))
			{
				Ctx.Warning(TEXT("No Use Cached node reads this cache."), *Pair.Value);
			}
		}
		return Resolved;
	}
}

TSharedPtr<const FMapForgeCompiledGraph> FMapForgeCompiler::Compile(const UMapForgeGraph& Graph, TArray<FMapForgeDiagnostic>& OutDiagnostics)
{
	return Compile(Graph, OutDiagnostics, FMapForgeCompileOptions());
}

TSharedPtr<const FMapForgeCompiledGraph> FMapForgeCompiler::Compile(const UMapForgeGraph& Graph, TArray<FMapForgeDiagnostic>& OutDiagnostics, const FMapForgeCompileOptions& Options)
{
	using namespace UE::MapForge::Private;
	check(IsInGameThread());

	FCompileContext Ctx(OutDiagnostics);
	const FString GraphName = Graph.GetPathName();
	const bool bAsSubgraph = Graph.IsSubgraph();

	// 0. Cached values become direct links.
	TSet<const UMapForgeNode*> CacheNodes;
	const TArray<FResolvedLink> ResolvedLinks = ResolveCachedValues(Graph, Ctx, CacheNodes);

	// 1. Nodes, identity, pins.
	TArray<FCompileNode> Nodes;
	TMap<FGuid, int32> GuidToIndex;
	TMap<FName, int32> NameToIndex;
	for (int32 Slot = 0; Slot < Graph.Nodes.Num(); ++Slot)
	{
		const UMapForgeNode* Node = Graph.Nodes[Slot];
		if (!Node)
		{
			Ctx.Warning(FString::Printf(TEXT("Node entry %d is empty and is ignored."), Slot));
			continue;
		}
		if (CacheNodes.Contains(Node))
		{
			continue;
		}

		FCompileNode& N = Nodes.AddDefaulted_GetRef();
		const int32 Index = Nodes.Num() - 1;
		N.Node = Node;
		N.Title = Node->GetNodeTitle();
		Node->DeclarePins(N.Pins);
		N.InputLinks.SetNum(N.Pins.Inputs.Num());

		if (!Node->GetNodeGuid().IsValid())
		{
			Ctx.Error(TEXT("Node has no GUID."), &N);
		}
		else if (const int32* Existing = GuidToIndex.Find(Node->GetNodeGuid()))
		{
			Ctx.Error(FString::Printf(TEXT("Node has the same GUID as %s (duplicated node). Re-save the graph in the editor to fix it."), *DescribeNode(Nodes[*Existing])), &N);
		}
		else
		{
			GuidToIndex.Add(Node->GetNodeGuid(), Index);
		}

		if (!Node->GetNodeName().IsNone())
		{
			if (const int32* Existing = NameToIndex.Find(Node->GetNodeName()))
			{
				Ctx.Error(FString::Printf(TEXT("Node name '%s' is also used by %s. Node names must be unique."), *Node->GetNodeName().ToString(), *DescribeNode(Nodes[*Existing])), &N);
			}
			else
			{
				NameToIndex.Add(Node->GetNodeName(), Index);
			}
		}

		/**
		 * Reported here, before the link checks: such a Subgraph node has no pins, so its links would fail with messages that hide the cause.
		 * The full subgraph checks (recursion, inner errors) run in step 6.
		 */
		if (const UMapForgeGraph* SubgraphAsset = Node->GetSubgraph(); SubgraphAsset && !SubgraphAsset->IsSubgraph())
		{
			Ctx.Error(FString::Printf(TEXT("Graph %s has no Subgraph Output nodes, so it cannot run as a subgraph."), *SubgraphAsset->GetName()), &N);
		}

		TSet<FName> PinNames;
		for (const FMapForgePinDesc& Pin : N.Pins.Inputs)
		{
			bool bDuplicate = false;
			PinNames.Add(Pin.Name, &bDuplicate);
			if (bDuplicate) { Ctx.Error(FString::Printf(TEXT("Pin name '%s' is declared twice."), *Pin.Name.ToString()), &N); }
		}
		PinNames.Reset();
		for (const FMapForgePinDesc& Pin : N.Pins.Outputs)
		{
			bool bDuplicate = false;
			PinNames.Add(Pin.Name, &bDuplicate);
			if (bDuplicate) { Ctx.Error(FString::Printf(TEXT("Pin name '%s' is declared twice."), *Pin.Name.ToString()), &N); }
		}
	}

	// 2. Links: existence and pin types.
	TSet<FString> SeenLinks;
	for (const FResolvedLink& Resolved : ResolvedLinks)
	{
		const FMapForgeGraphLink& Link = Resolved.Link;
		const int32 LinkIndex = Resolved.SourceIndex;
		const int32* FromIndex = GuidToIndex.Find(Link.FromNode);
		const int32* ToIndex = GuidToIndex.Find(Link.ToNode);
		if (!FromIndex || !ToIndex)
		{
			FString Which = !FromIndex ? TEXT("source") : TEXT("target");
#if WITH_EDITORONLY_DATA
			const FName Typed = !FromIndex ? Link.FromNodeName : Link.ToNodeName;
			Which += FString::Printf(TEXT(" node '%s'"), *Typed.ToString());
#endif
			Ctx.Error(FString::Printf(TEXT("Link %d (%s -> %s): %s does not exist in the graph."), LinkIndex, *Link.FromPin.ToString(), *Link.ToPin.ToString(), *Which));
			continue;
		}

		FCompileNode& From = Nodes[*FromIndex];
		FCompileNode& To = Nodes[*ToIndex];
		const int32 OutputIndex = From.Pins.Outputs.IndexOfByPredicate([&Link](const FMapForgePinDesc& P) { return P.Name == Link.FromPin; });
		const int32 InputIndex = To.Pins.Inputs.IndexOfByPredicate([&Link](const FMapForgePinDesc& P) { return P.Name == Link.ToPin; });
		if (OutputIndex == INDEX_NONE)
		{
			Ctx.Error(FString::Printf(TEXT("Link %d: node has no output pin '%s'."), LinkIndex, *Link.FromPin.ToString()), &From);
			continue;
		}
		if (InputIndex == INDEX_NONE)
		{
			Ctx.Error(FString::Printf(TEXT("Link %d: node has no input pin '%s'."), LinkIndex, *Link.ToPin.ToString()), &To);
			continue;
		}

		const FMapForgePinDesc& OutPin = From.Pins.Outputs[OutputIndex];
		const FMapForgePinDesc& InPin = To.Pins.Inputs[InputIndex];
		if (OutPin.Type != InPin.Type)
		{
			Ctx.Error(FString::Printf(TEXT("Pin type mismatch: input '%s' expects %s, but the link from %s.%s provides %s."),
				*InPin.Name.ToString(), *UE::MapForge::DataTypeToString(InPin.Type),
				*DescribeNode(From), *OutPin.Name.ToString(), *UE::MapForge::DataTypeToString(OutPin.Type)), &To);
			continue;
		}

		const FString Key = FString::Printf(TEXT("%d.%d>%d.%d"), *FromIndex, OutputIndex, *ToIndex, InputIndex);
		if (SeenLinks.Contains(Key))
		{
			Ctx.Warning(FString::Printf(TEXT("Link %d duplicates an earlier link and is ignored."), LinkIndex), &To);
			continue;
		}
		SeenLinks.Add(Key);
		To.InputLinks[InputIndex].Emplace(*FromIndex, OutputIndex);
	}

	// 3. Input arity.
	for (FCompileNode& N : Nodes)
	{
		for (int32 InputIndex = 0; InputIndex < N.Pins.Inputs.Num(); ++InputIndex)
		{
			const FMapForgePinDesc& Pin = N.Pins.Inputs[InputIndex];
			const int32 NumLinks = N.InputLinks[InputIndex].Num();
			if (NumLinks == 0 && !Pin.bOptional)
			{
				Ctx.Error(FString::Printf(TEXT("Required input '%s' (%s) is not connected."), *Pin.Name.ToString(), *UE::MapForge::DataTypeToString(Pin.Type)), &N);
			}
			else if (NumLinks > 1 && !Pin.bMulti)
			{
				Ctx.Error(FString::Printf(TEXT("Input '%s' accepts one link but has %d."), *Pin.Name.ToString(), NumLinks), &N);
			}
		}
	}

	// 4. Exactly one Layout Output, or (subgraph mode) uniquely named Subgraph Inputs/Outputs.
	int32 OutputNode = INDEX_NONE;
	TArray<int32> InterfaceInputNodes;
	TArray<int32> InterfaceOutputNodes;
	for (int32 Index = 0; Index < Nodes.Num(); ++Index)
	{
		const UMapForgeNode* Node = Nodes[Index].Node;
		if (Node->IsA<UMapForgeNode_LayoutOutput>())
		{
			if (bAsSubgraph)
			{
				Ctx.Error(TEXT("A subgraph (a graph with Subgraph Output nodes) cannot also have a Layout Output."), &Nodes[Index]);
			}
			else if (OutputNode != INDEX_NONE)
			{
				Ctx.Error(FString::Printf(TEXT("Graph has more than one Layout Output (also %s)."), *DescribeNode(Nodes[OutputNode])), &Nodes[Index]);
			}
			else
			{
				OutputNode = Index;
			}
		}
		else if (Node->IsA<UMapForgeNode_SubgraphInput>())
		{
			if (!bAsSubgraph)
			{
				Ctx.Error(TEXT("Subgraph Input in a graph without Subgraph Output nodes. Add a Subgraph Output, or remove this node."), &Nodes[Index]);
			}
			InterfaceInputNodes.Add(Index);
		}
		else if (Node->IsA<UMapForgeNode_SubgraphOutput>())
		{
			InterfaceOutputNodes.Add(Index);
		}
	}
	if (!bAsSubgraph && OutputNode == INDEX_NONE)
	{
		Ctx.Error(FString::Printf(TEXT("Graph %s has no Layout Output node."), *GraphName));
	}

	auto CheckInterface = [&Ctx, &Nodes](const TArray<int32>& Indices, const TCHAR* Kind)
	{
		TMap<FName, int32> Names;
		for (const int32 Index : Indices)
		{
			const UMapForgeNode* Node = Nodes[Index].Node;
			FName PinName;
			EMapForgeDataType Type = EMapForgeDataType::None;
			if (const UMapForgeNode_SubgraphInput* In = Cast<UMapForgeNode_SubgraphInput>(Node)) { PinName = In->PinName; Type = In->Type; }
			if (const UMapForgeNode_SubgraphOutput* Out = Cast<UMapForgeNode_SubgraphOutput>(Node)) { PinName = Out->PinName; Type = Out->Type; }
			if (PinName.IsNone())
			{
				Ctx.Error(FString::Printf(TEXT("%s has no pin name."), Kind), &Nodes[Index]);
			}
			else if (const int32* Existing = Names.Find(PinName))
			{
				Ctx.Error(FString::Printf(TEXT("%s pin name '%s' is also used by %s."), Kind, *PinName.ToString(), *DescribeNode(Nodes[*Existing])), &Nodes[Index]);
			}
			else
			{
				Names.Add(PinName, Index);
			}
			if (Type == EMapForgeDataType::None || Type == EMapForgeDataType::Layout)
			{
				Ctx.Error(FString::Printf(TEXT("%s needs a data type (None and Layout are not allowed)."), Kind), &Nodes[Index]);
			}
		}
	};
	CheckInterface(InterfaceInputNodes, TEXT("Subgraph Input"));
	CheckInterface(InterfaceOutputNodes, TEXT("Subgraph Output"));

	// An optional Subgraph Input may deliver no data: everything it feeds must tolerate that.
	for (const int32 InputNode : InterfaceInputNodes)
	{
		const UMapForgeNode_SubgraphInput* In = CastChecked<UMapForgeNode_SubgraphInput>(Nodes[InputNode].Node);
		if (!In->bOptional)
		{
			continue;
		}
		for (const FCompileNode& Consumer : Nodes)
		{
			for (int32 Pin = 0; Pin < Consumer.InputLinks.Num(); ++Pin)
			{
				const bool bFromThis = Consumer.InputLinks[Pin].ContainsByPredicate([InputNode](const TPair<int32, int32>& L) { return L.Key == InputNode; });
				if (bFromThis && !Consumer.Pins.Inputs[Pin].bOptional)
				{
					Ctx.Error(FString::Printf(TEXT("Optional Subgraph Input '%s' feeds the required input '%s' of %s. Make the Subgraph Input required."),
						*In->PinName.ToString(), *Consumer.Pins.Inputs[Pin].Name.ToString(), *DescribeNode(Consumer)), &Nodes[InputNode]);
				}
			}
		}
	}

	// 5. Cycle detection + deterministic topological sort (Kahn, lowest graph index first).
	const int32 NumNodes = Nodes.Num();
	TArray<TArray<int32>> Downstream;
	Downstream.SetNum(NumNodes);
	TArray<int32> InDegree;
	InDegree.SetNumZeroed(NumNodes);
	for (int32 Index = 0; Index < NumNodes; ++Index)
	{
		TSet<int32> Sources;
		for (const TArray<TPair<int32, int32>>& Links : Nodes[Index].InputLinks)
		{
			for (const TPair<int32, int32>& L : Links)
			{
				Sources.Add(L.Key);
			}
		}
		TArray<int32> SortedSources = Sources.Array();
		SortedSources.Sort();
		for (const int32 Source : SortedSources)
		{
			Downstream[Source].Add(Index);
			++InDegree[Index];
		}
	}

	TArray<int32> Order;
	{
		TArray<int32> Ready;
		for (int32 Index = 0; Index < NumNodes; ++Index)
		{
			if (InDegree[Index] == 0) { Ready.Add(Index); }
		}
		while (Ready.Num() > 0)
		{
			Ready.Sort();
			const int32 Current = Ready[0];
			Ready.RemoveAt(0);
			Order.Add(Current);
			for (const int32 Next : Downstream[Current])
			{
				if (--InDegree[Next] == 0) { Ready.Add(Next); }
			}
		}
	}

	if (Order.Num() != NumNodes)
	{
		TArray<FString> CycleNodes;
		for (int32 Index = 0; Index < NumNodes; ++Index)
		{
			if (InDegree[Index] > 0) { CycleNodes.Add(DescribeNode(Nodes[Index])); }
		}
		Ctx.Error(FString::Printf(TEXT("Cycle detected between nodes: %s."), *FString::Join(CycleNodes, TEXT(", "))));
	}

	if (Ctx.bHasErrors)
	{
		return nullptr;
	}

	// 6. Prune nodes that feed neither the output(s) nor a validation node.
	TArray<bool> Used;
	Used.SetNumZeroed(NumNodes);
	{
		TArray<int32> Stack = bAsSubgraph ? InterfaceOutputNodes : TArray<int32>{ OutputNode };
		for (int32 Index = 0; Index < NumNodes; ++Index)
		{
			if (Nodes[Index].Node->IsValidationNode())
			{
				Stack.Add(Index);
			}
		}
		while (Stack.Num() > 0)
		{
			const int32 Current = Stack.Pop(EAllowShrinking::No);
			if (Used[Current]) { continue; }
			Used[Current] = true;
			for (const TArray<TPair<int32, int32>>& Links : Nodes[Current].InputLinks)
			{
				for (const TPair<int32, int32>& L : Links) { Stack.Add(L.Key); }
			}
		}
	}
	for (int32 Index = 0; Index < NumNodes; ++Index)
	{
		if (!Used[Index])
		{
			Ctx.Warning(bAsSubgraph
				? TEXT("Node feeds neither a Subgraph Output nor a validation node and is skipped.")
				: TEXT("Node feeds neither the Layout Output nor a validation node and is skipped."), &Nodes[Index]);
		}
	}

	// 7. Parameters and bindings.
	TSharedRef<FMapForgeCompiledGraph> Compiled = MakeShared<FMapForgeCompiledGraph>();
	Compiled->GraphName = GraphName;
	Compiled->bIsSubgraph = bAsSubgraph;
	for (const FMapForgeParameter& Param : Graph.Parameters)
	{
		if (Param.Name.IsNone())
		{
			Ctx.Error(TEXT("Graph parameter with an empty name."));
		}
		else if (Compiled->FindParameter(Param.Name) != INDEX_NONE)
		{
			Ctx.Error(FString::Printf(TEXT("Graph parameter '%s' is declared twice."), *Param.Name.ToString()));
		}
		else
		{
			Compiled->Parameters.Add(Param);
		}
	}

	// 8. Emit compiled nodes in topological order.
	TArray<int32> GraphToCompiled;
	GraphToCompiled.Init(INDEX_NONE, NumNodes);
	TArray<TArray<int32>> OutputSlots;
	OutputSlots.SetNum(NumNodes);
	for (const int32 GraphIndex : Order)
	{
		if (!Used[GraphIndex])
		{
			continue;
		}

		const FCompileNode& N = Nodes[GraphIndex];
		const int32 CompiledIndex = Compiled->Nodes.Num();
		GraphToCompiled[GraphIndex] = CompiledIndex;

		FMapForgeCompiledNode& C = Compiled->Nodes.AddDefaulted_GetRef();
		C.Guid = UE::MapForge::CombineGuids(Options.GuidSalt, N.Node->GetNodeGuid());
		C.Title = N.Title;
		C.bIsSubgraphInput = N.Node->IsA<UMapForgeNode_SubgraphInput>();

		for (const FMapForgePinDesc& Pin : N.Pins.Outputs)
		{
			OutputSlots[GraphIndex].Add(Compiled->NumSlots);
			C.Outputs.Add({ Pin.Name, Pin.Type, Compiled->NumSlots++ });
		}

		TSet<int32> Upstream;
		for (int32 InputIndex = 0; InputIndex < N.Pins.Inputs.Num(); ++InputIndex)
		{
			const FMapForgePinDesc& Pin = N.Pins.Inputs[InputIndex];
			FMapForgeCompiledInput& In = C.Inputs.AddDefaulted_GetRef();
			In.Name = Pin.Name;
			In.Type = Pin.Type;
			In.bOptional = Pin.bOptional;
			In.bMulti = Pin.bMulti;
			for (const TPair<int32, int32>& L : N.InputLinks[InputIndex])
			{
				// Sources precede this node in Order, so their slots exist.
				In.Slots.Add(OutputSlots[L.Key][L.Value]);
				Upstream.Add(GraphToCompiled[L.Key]);
			}
		}
		C.Upstream = Upstream.Array();
		C.Upstream.Sort();

		for (const FMapForgeParameterBinding& Binding : N.Node->ParameterBindings)
		{
			const FProperty* Property = FindFProperty<FProperty>(N.Node->GetClass(), Binding.PropertyName);
			if (!UE::MapForge::Private::IsBindableProperty(Property))
			{
				Ctx.Error(FString::Printf(TEXT("Parameter binding: '%s' is not a numeric or bool property of this node."), *Binding.PropertyName.ToString()), &N);
				continue;
			}
			const int32 ParamIndex = Compiled->FindParameter(Binding.ParameterName);
			if (ParamIndex == INDEX_NONE)
			{
				Ctx.Error(FString::Printf(TEXT("Parameter binding: graph has no parameter '%s'."), *Binding.ParameterName.ToString()), &N);
				continue;
			}
			C.Bindings.Emplace(Binding.PropertyName, ParamIndex);
		}

		// Subgraph: compile the referenced graph now, so execution never touches UObjects or recompiles.
		if (const UMapForgeGraph* SubgraphAsset = N.Node->GetSubgraph())
		{
			TArray<FString> Chain;
			for (const UMapForgeGraph* Caller : Options.CallStack) { Chain.Add(Caller->GetName()); }
			Chain.Add(Graph.GetName());
			Chain.Add(SubgraphAsset->GetName());

			if (SubgraphAsset == &Graph || Options.CallStack.Contains(SubgraphAsset))
			{
				Ctx.Error(FString::Printf(TEXT("Subgraph recursion: %s."), *FString::Join(Chain, TEXT(" -> "))), &N);
			}
			else if (Options.CallStack.Num() + 1 >= MaxSubgraphDepth)
			{
				Ctx.Error(FString::Printf(TEXT("Subgraphs nested deeper than %d levels: %s."), MaxSubgraphDepth, *FString::Join(Chain, TEXT(" -> "))), &N);
			}
			else if (SubgraphAsset->IsSubgraph()) // Otherwise already reported in step 1.
			{
				FMapForgeCompileOptions InnerOptions;
				InnerOptions.GuidSalt = C.Guid;
				InnerOptions.CallStack = Options.CallStack;
				InnerOptions.CallStack.Add(&Graph);

				TArray<FMapForgeDiagnostic> InnerDiagnostics;
				C.Subgraph = Compile(*SubgraphAsset, InnerDiagnostics, InnerOptions);
				for (const FMapForgeDiagnostic& Inner : InnerDiagnostics)
				{
					if (Inner.Severity == EMapForgeSeverity::Error)
					{
						Ctx.Error(FString::Printf(TEXT("Subgraph %s: %s"), *SubgraphAsset->GetName(), *Inner.ToString()), &N);
					}
					else if (Inner.Severity == EMapForgeSeverity::Warning)
					{
						Ctx.Warning(FString::Printf(TEXT("Subgraph %s: %s"), *SubgraphAsset->GetName(), *Inner.ToString()), &N);
					}
				}
				if (!C.Subgraph.IsValid() && !UE::MapForge::HasErrors(InnerDiagnostics))
				{
					Ctx.Error(FString::Printf(TEXT("Subgraph %s failed to compile."), *SubgraphAsset->GetName()), &N);
				}
			}
		}

		// Snapshot. The duplicate keeps the authored GUID (it is a serialized property); C.Guid may be salted.
		UMapForgeNode* Snapshot = DuplicateObject<UMapForgeNode>(N.Node, GetTransientPackage());
		Snapshot->SetFlags(RF_Transient);
		check(Snapshot->GetNodeGuid() == N.Node->GetNodeGuid());
		C.Node = TStrongObjectPtr<UMapForgeNode>(Snapshot);
		{
			TArray<FString> AssetErrors;
			TArray<FString> AssetWarnings;
			Snapshot->SnapshotReferencedAssets(C.AssetVersion, AssetErrors, AssetWarnings);
			for (const FString& Message : AssetErrors) { Ctx.Error(Message, &N); }
			for (const FString& Message : AssetWarnings) { Ctx.Warning(Message, &N); }
		}

		if (GraphIndex == OutputNode)
		{
			Compiled->OutputNodeIndex = CompiledIndex;
			const int32 LayoutPin = C.Outputs.IndexOfByPredicate([](const FMapForgeCompiledOutput& O) { return O.Type == EMapForgeDataType::Layout; });
			if (LayoutPin == INDEX_NONE)
			{
				Ctx.Error(TEXT("Layout Output declares no Layout pin."), &N);
			}
			else
			{
				Compiled->OutputSlot = C.Outputs[LayoutPin].Slot;
			}
		}
	}

	// Subgraph interface, in graph order (matches UMapForgeNode_Subgraph::DeclarePins).
	if (bAsSubgraph)
	{
		for (int32 GraphIndex = 0; GraphIndex < NumNodes; ++GraphIndex)
		{
			const UMapForgeNode* Node = Nodes[GraphIndex].Node;
			if (const UMapForgeNode_SubgraphInput* In = Cast<UMapForgeNode_SubgraphInput>(Node))
			{
				// A pruned (unused) input keeps its place in the interface without a slot.
				const int32 Slot = Used[GraphIndex] && OutputSlots[GraphIndex].Num() > 0 ? OutputSlots[GraphIndex][0] : INDEX_NONE;
				Compiled->SubgraphInputs.Add({ In->PinName, In->Type, In->bOptional, Slot });
			}
			else if (const UMapForgeNode_SubgraphOutput* Out = Cast<UMapForgeNode_SubgraphOutput>(Node))
			{
				const TArray<TPair<int32, int32>>& Links = Nodes[GraphIndex].InputLinks.Num() > 0 ? Nodes[GraphIndex].InputLinks[0] : TArray<TPair<int32, int32>>();
				const int32 Slot = Links.Num() > 0 ? OutputSlots[Links[0].Key][Links[0].Value] : INDEX_NONE;
				Compiled->SubgraphOutputs.Add({ Out->PinName, Out->Type, false, Slot });
			}
		}
	}

	if (Ctx.bHasErrors)
	{
		return nullptr;
	}

	// 9. Graph version: content hash of everything that affects the layout.
	{
		FString Canon;
		for (const FMapForgeCompiledNode& C : Compiled->Nodes)
		{
			const UMapForgeNode* Node = C.Node.Get();
			Canon += Node->GetClass()->GetPathName();
			Canon += C.Guid.ToString();
			for (TFieldIterator<FProperty> It(Node->GetClass()); It; ++It)
			{
				// Editor-only data (e.g. the node's editor position) never affects the layout and is absent in cooked builds.
				if (It->IsEditorOnlyProperty())
				{
					continue;
				}
				FString Value;
				It->ExportText_InContainer(0, Value, Node, nullptr, nullptr, PPF_None);
				Canon += It->GetName() + TEXT("=") + Value + TEXT(";");
			}
			for (const FMapForgeCompiledInput& In : C.Inputs)
			{
				Canon += In.Name.ToString();
				for (const int32 Slot : In.Slots) { Canon += FString::Printf(TEXT(",%d"), Slot); }
			}
			if (C.Subgraph.IsValid())
			{
				Canon += FString::Printf(TEXT("sub=%016llx;"), C.Subgraph->GraphVersion);
			}
			if (!C.AssetVersion.IsEmpty())
			{
				Canon += TEXT("assets=") + C.AssetVersion + TEXT(";");
			}
			Canon += TEXT("|");
		}
		for (const FMapForgeParameter& P : Compiled->Parameters)
		{
			Canon += FString::Printf(TEXT("%s=%.17g;"), *P.Name.ToString(), P.Value);
		}
		const FTCHARToUTF8 Utf8(*Canon);
		Compiled->GraphVersion = CityHash64(Utf8.Get(), uint32(Utf8.Length()));
	}

	return Compiled;
}
