#include "MapForgeMapType.h"

#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "Realization/MapForgeRealizer.h"
#include "Engine/DataAsset.h"
#include "GameFramework/Actor.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectIterator.h"

void UMapForgeMapType::ResetToDefaultRealizers()
{
	Modify();
	Realizers.Reset();

	// Every realizer class that declares a default stack position, so optional modules (MapForgePCG) take part without the core depending on them.
	TArray<const UMapForgeRealizer*> Defaults;
	for (TObjectIterator<UClass> It; It; ++It)
	{
		UClass* Class = *It;
		if (!Class->IsChildOf<UMapForgeRealizer>() || Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists)
			|| Class->GetName().StartsWith(TEXT("SKEL_")) || Class->GetName().StartsWith(TEXT("REINST_")))
		{
			continue;
		}
		const UMapForgeRealizer* CDO = Class->GetDefaultObject<UMapForgeRealizer>();
		if (CDO && CDO->GetDefaultStackOrder() != INDEX_NONE)
		{
			Defaults.Add(CDO);
		}
	}
	Defaults.Sort([](const UMapForgeRealizer& A, const UMapForgeRealizer& B)
	{
		const int32 OA = A.GetDefaultStackOrder();
		const int32 OB = B.GetDefaultStackOrder();
		return OA != OB ? OA < OB : A.GetClass()->GetName() < B.GetClass()->GetName();
	});

	// Instanced subobjects of this asset: public + transactional like ones created in the details panel.
	const EObjectFlags Flags = GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional;
	for (const UMapForgeRealizer* CDO : Defaults)
	{
		Realizers.Add(NewObject<UMapForgeRealizer>(this, CDO->GetClass(), NAME_None, Flags));
	}
}

FMapForgeVariableOverrides UMapForgeMapType::CombineOverrides(const FMapForgeVariableOverrides& Extra) const
{
	FMapForgeVariableOverrides Combined = VariableOverrides;
	Combined.Append(Extra);
	return Combined;
}

TSharedPtr<const FMapForgeCompiledGraph> UMapForgeMapType::Compile(TArray<FMapForgeDiagnostic>& OutDiagnostics, const FMapForgeVariableOverrides& Extra) const
{
	return Graph ? Graph->Compile(OutDiagnostics, CombineOverrides(Extra)) : nullptr;
}

void UMapForgeMapType::GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots, const FMapForgeVariableOverrides& Extra) const
{
	if (Graph)
	{
		Graph->GetPortalSlots(OutSlots, CombineOverrides(Extra));
	}
}

void UMapForgeMapType::GetPortalKeys(const FMapForgeVariableOverrides& Extra, TArray<FName>& OutKeys) const
{
	TArray<FMapForgePortalSlotInfo> Slots;
	GetPortalSlots(Slots, Extra);
	for (const FMapForgePortalSlotInfo& Slot : Slots)
	{
		for (int32 I = 0; I < Slot.Count; ++I)
		{
			OutKeys.AddUnique(Slot.GetPortalKey(I, Slot.Count));
		}
	}
	OutKeys.Sort(FNameLexicalLess());
}

namespace UE::MapForge::MapTypePrivate
{
	/** Objects whose references the pre-warm walk follows: MapForge assets, data assets and their subobjects. */
	bool ShouldWalkInto(const UObject* Object, const UObject* From)
	{
		if (!Object || Object->IsA<UClass>() || Object->IsA<AActor>())
		{
			return false;
		}
		return Object->IsA<UDataAsset>() || Object->IsA<UMapForgeGraph>() || (From && Object->IsIn(From->GetOutermost()));
	}

	void Walk(const UObject* Object, TSet<const UObject*>& Visited, TArray<FSoftObjectPath>& OutPaths);

	/** Follows the references among the properties of an object or struct. */
	void WalkProperties(const UStruct* Type, const void* Container, const UObject* Object, TSet<const UObject*>& Visited, TArray<FSoftObjectPath>& OutPaths);

	void Walk(const UObject* Object, TSet<const UObject*>& Visited, TArray<FSoftObjectPath>& OutPaths)
	{
		bool bAlready = false;
		Visited.Add(Object, &bAlready);
		if (!bAlready)
		{
			WalkProperties(Object->GetClass(), Object, Object, Visited, OutPaths);
		}
	}

	void WalkProperties(const UStruct* Type, const void* Container, const UObject* Object, TSet<const UObject*>& Visited, TArray<FSoftObjectPath>& OutPaths)
	{
		for (TPropertyValueIterator<FProperty> It(Type, Container); It; ++It)
		{
			const FProperty* Property = It.Key();
			const void* Value = It.Value();
			if (const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(Property))
			{
				const FSoftObjectPath Path = static_cast<const FSoftObjectPtr*>(Value)->ToSoftObjectPath();
				if (Path.IsValid())
				{
					OutPaths.AddUnique(Path);
				}
			}
			else if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
			{
				if (Struct->Struct == TBaseStructure<FSoftObjectPath>::Get() || Struct->Struct == TBaseStructure<FSoftClassPath>::Get())
				{
					const FSoftObjectPath& Path = *static_cast<const FSoftObjectPath*>(Value);
					if (Path.IsValid())
					{
						OutPaths.AddUnique(Path);
					}
					It.SkipRecursiveProperty();
				}
				else if (Struct->Struct == FInstancedStruct::StaticStruct())
				{
					// Not reflected: values of graph variables and their overrides are in one.
					const FInstancedStruct& Instance = *static_cast<const FInstancedStruct*>(Value);
					if (Instance.IsValid())
					{
						WalkProperties(Instance.GetScriptStruct(), Instance.GetMemory(), Object, Visited, OutPaths);
					}
				}
			}
			else if (const FObjectPropertyBase* Hard = CastField<FObjectPropertyBase>(Property))
			{
				const UObject* Referenced = Hard->GetObjectPropertyValue(Value);
				if (ShouldWalkInto(Referenced, Object))
				{
					// A separate asset (e.g. a room kit a node holds): realizers may request it by path (from the layout).
					if (Referenced->IsAsset() && Referenced->GetOutermost() != Object->GetOutermost())
					{
						OutPaths.AddUnique(FSoftObjectPath(Referenced));
					}
					Walk(Referenced, Visited, OutPaths);
				}
			}
		}
	}
}

void UMapForgeMapType::GatherPrewarmAssets(TArray<FSoftObjectPath>& OutPaths) const
{
	using namespace UE::MapForge::MapTypePrivate;
	TSet<const UObject*> Visited;
	Walk(this, Visited, OutPaths);
	// Soft-referenced data assets that are already loaded (e.g. a room kit from an earlier round): walk them too.
	for (int32 I = 0; I < OutPaths.Num(); ++I)
	{
		const UObject* Loaded = OutPaths[I].ResolveObject();
		if (Loaded && ShouldWalkInto(Loaded, nullptr))
		{
			Walk(Loaded, Visited, OutPaths);
		}
	}
	for (const UMapForgeRealizer* Realizer : Realizers)
	{
		if (Realizer && Realizer->bEnabled)
		{
			Realizer->GatherPrewarmAssets(OutPaths);
		}
	}
	OutPaths.Sort([](const FSoftObjectPath& A, const FSoftObjectPath& B) { return A.LexicalLess(B); });
}
