#include "Nodes/MapForgeNodes_Cache.h"

#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNodeContext.h"

#define LOCTEXT_NAMESPACE "MapForgeNodes_Cache"

const FName UMapForgeNode_SaveCached::InputPinName = TEXT("In");
const FName UMapForgeNode_UseCached::OutputPinName = TEXT("Out");

const UMapForgeNode_SaveCached* UE::MapForge::FindSaveCached(const UMapForgeGraph& Graph, FName CacheName)
{
	if (CacheName.IsNone())
	{
		return nullptr;
	}
	for (const UMapForgeNode* Node : Graph.Nodes)
	{
		const UMapForgeNode_SaveCached* Save = Cast<UMapForgeNode_SaveCached>(Node);
		if (Save && Save->CacheName == CacheName)
		{
			return Save;
		}
	}
	return nullptr;
}

#if WITH_EDITOR
bool UE::MapForge::RefreshUseCachedTypes(UMapForgeGraph& Graph)
{
	bool bChanged = false;
	for (UMapForgeNode* Node : Graph.Nodes)
	{
		UMapForgeNode_UseCached* Use = Cast<UMapForgeNode_UseCached>(Node);
		if (!Use)
		{
			continue;
		}
		const UMapForgeNode_SaveCached* Save = FindSaveCached(Graph, Use->CacheName);
		const EMapForgeDataType Type = Save ? Save->Type : EMapForgeDataType::None;
		if (Use->Type != Type)
		{
			Use->Modify();
			Use->Type = Type;
			bChanged = true;
		}
	}
	return bChanged;
}
#endif

// Save Cached

void UMapForgeNode_SaveCached::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(InputPinName, Type);
}

EMapForgeNodeResult UMapForgeNode_SaveCached::Execute(FMapForgeNodeContext& Ctx) const
{
	// The compiler links every Use Cached straight to this node's source and drops this node.
	Ctx.Error(TEXT("Save Cached never runs: the compiler resolves it."));
	return EMapForgeNodeResult::Error;
}

#if WITH_EDITOR
FText UMapForgeNode_SaveCached::GetNodeDisplayName() const
{
	const FText Base = Super::GetNodeDisplayName();
	return HasAnyFlags(RF_ClassDefaultObject) || CacheName.IsNone() ? Base : FText::Format(LOCTEXT("SaveTitle", "Save Cached '{0}'"), FText::FromName(CacheName));
}

FText UMapForgeNode_SaveCached::GetNodeSubtitle() const
{
	return FText::FromString(UE::MapForge::DataTypeToString(Type));
}

void UMapForgeNode_SaveCached::PreEditChange(FProperty* PropertyAboutToChange)
{
	Super::PreEditChange(PropertyAboutToChange);
	NameBeforeEdit = CacheName;
}

void UMapForgeNode_SaveCached::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	UMapForgeGraph* Graph = GetTypedOuter<UMapForgeGraph>();
	if (!Graph)
	{
		return;
	}

	// A rename carries its users along, unless another Save Cached still holds the old name.
	if (CacheName != NameBeforeEdit && !NameBeforeEdit.IsNone() && !UE::MapForge::FindSaveCached(*Graph, NameBeforeEdit))
	{
		for (UMapForgeNode* Node : Graph->Nodes)
		{
			UMapForgeNode_UseCached* Use = Cast<UMapForgeNode_UseCached>(Node);
			if (Use && Use->CacheName == NameBeforeEdit)
			{
				Use->Modify();
				Use->CacheName = CacheName;
			}
		}
	}
	NameBeforeEdit = CacheName;
	UE::MapForge::RefreshUseCachedTypes(*Graph);
}
#endif

// Use Cached

void UMapForgeNode_UseCached::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddOutput(OutputPinName, Type);
}

EMapForgeNodeResult UMapForgeNode_UseCached::Execute(FMapForgeNodeContext& Ctx) const
{
	Ctx.Error(TEXT("Use Cached never runs: the compiler resolves it."));
	return EMapForgeNodeResult::Error;
}

TArray<FName> UMapForgeNode_UseCached::GetCacheNameOptions() const
{
	TArray<FName> Names;
	if (const UMapForgeGraph* Graph = GetTypedOuter<UMapForgeGraph>())
	{
		for (const UMapForgeNode* Node : Graph->Nodes)
		{
			if (const UMapForgeNode_SaveCached* Save = Cast<UMapForgeNode_SaveCached>(Node); Save && !Save->CacheName.IsNone())
			{
				Names.AddUnique(Save->CacheName);
			}
		}
	}
	Names.Sort(FNameLexicalLess());
	return Names;
}

#if WITH_EDITOR
FText UMapForgeNode_UseCached::GetNodeDisplayName() const
{
	const FText Base = Super::GetNodeDisplayName();
	return HasAnyFlags(RF_ClassDefaultObject) || CacheName.IsNone() ? Base : FText::Format(LOCTEXT("UseTitle", "Use Cached '{0}'"), FText::FromName(CacheName));
}

FText UMapForgeNode_UseCached::GetNodeSubtitle() const
{
	return CacheName.IsNone() ? LOCTEXT("NoCache", "Pick a cache name") : FText::FromString(UE::MapForge::DataTypeToString(Type));
}

void UMapForgeNode_UseCached::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (UMapForgeGraph* Graph = GetTypedOuter<UMapForgeGraph>())
	{
		UE::MapForge::RefreshUseCachedTypes(*Graph);
	}
}
#endif

#undef LOCTEXT_NAMESPACE
