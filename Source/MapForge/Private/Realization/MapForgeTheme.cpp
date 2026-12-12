#include "Realization/MapForgeTheme.h"

#include "MapForgeGameplayTags.h"
#include "Misc/DataValidation.h"

#define LOCTEXT_NAMESPACE "MapForgeTheme"

namespace UE::MapForge::Private
{
	/** Index of the entry whose tag is the deepest one Tag matches (Tag == entry tag or a child of it). */
	template <typename EntryType, typename PredicateType>
	int32 FindMostSpecific(TConstArrayView<EntryType> Entries, const FGameplayTag& Tag, PredicateType&& IsUsable)
	{
		int32 Best = INDEX_NONE;
		int32 BestDepth = -1;
		for (int32 I = 0; I < Entries.Num(); ++I)
		{
			const FGameplayTag& EntryTag = Entries[I].Tag;
			if (!EntryTag.IsValid() || !Tag.MatchesTag(EntryTag) || !IsUsable(Entries[I]))
			{
				continue;
			}
			int32 Depth = 0;
			for (const TCHAR C : EntryTag.ToString())
			{
				Depth += C == TEXT('.') ? 1 : 0;
			}
			if (Depth > BestDepth)
			{
				Best = I;
				BestDepth = Depth;
			}
		}
		return Best;
	}
}

int32 FMapForgeThemeMeshSet::PickVariant(float Random01) const
{
	double Total = 0.0;
	for (const FMapForgeThemeMesh& M : Meshes)
	{
		Total += M.Mesh.IsNull() ? 0.0 : FMath::Max(M.Weight, 0.f);
	}
	if (Total <= 0.0)
	{
		// All weights zero: first usable mesh.
		return Meshes.IndexOfByPredicate([](const FMapForgeThemeMesh& M) { return !M.Mesh.IsNull(); });
	}
	double Pick = FMath::Clamp(double(Random01), 0.0, 0.999999) * Total;
	int32 Last = INDEX_NONE;
	for (int32 I = 0; I < Meshes.Num(); ++I)
	{
		const FMapForgeThemeMesh& M = Meshes[I];
		const double W = M.Mesh.IsNull() ? 0.0 : FMath::Max(M.Weight, 0.f);
		if (W <= 0.0)
		{
			continue;
		}
		Last = I;
		if (Pick < W)
		{
			return I;
		}
		Pick -= W;
	}
	return Last;
}

int32 FMapForgeThemePrefabSet::PickVariant(float Random01) const
{
	double Total = 0.0;
	for (const FMapForgeThemePrefab& V : Variants)
	{
		Total += V.HasContent() ? FMath::Max(V.Weight, 0.f) : 0.0;
	}
	if (Total <= 0.0)
	{
		return Variants.IndexOfByPredicate([](const FMapForgeThemePrefab& V) { return V.HasContent(); });
	}
	double Pick = FMath::Clamp(double(Random01), 0.0, 0.999999) * Total;
	int32 Last = INDEX_NONE;
	for (int32 I = 0; I < Variants.Num(); ++I)
	{
		const double W = Variants[I].HasContent() ? FMath::Max(Variants[I].Weight, 0.f) : 0.0;
		if (W <= 0.0)
		{
			continue;
		}
		Last = I;
		if (Pick < W)
		{
			return I;
		}
		Pick -= W;
	}
	return Last;
}

const FMapForgeThemeMaterial* UMapForgeTheme::FindMaterial(const FGameplayTag& Tag) const
{
	const int32 Index = UE::MapForge::Private::FindMostSpecific<FMapForgeThemeMaterial>(Materials, Tag,
		[](const FMapForgeThemeMaterial& E) { return !E.Material.IsNull(); });
	return Index != INDEX_NONE ? &Materials[Index] : nullptr;
}

const FMapForgeThemeMeshSet* UMapForgeTheme::FindMeshSet(const FGameplayTag& Tag) const
{
	const int32 Index = UE::MapForge::Private::FindMostSpecific<FMapForgeThemeMeshSet>(MeshSets, Tag,
		[](const FMapForgeThemeMeshSet& E) { return E.Meshes.ContainsByPredicate([](const FMapForgeThemeMesh& M) { return !M.Mesh.IsNull(); }); });
	return Index != INDEX_NONE ? &MeshSets[Index] : nullptr;
}

const FMapForgeThemePrefabSet* UMapForgeTheme::FindPrefabSet(const FGameplayTag& Tag) const
{
	const int32 Index = UE::MapForge::Private::FindMostSpecific<FMapForgeThemePrefabSet>(Prefabs, Tag,
		[](const FMapForgeThemePrefabSet& E) { return E.Variants.ContainsByPredicate([](const FMapForgeThemePrefab& V) { return V.HasContent(); }); });
	return Index != INDEX_NONE ? &Prefabs[Index] : nullptr;
}

const FMapForgeThemeScatterGraph* UMapForgeTheme::FindScatterGraph(const FGameplayTagContainer& RegionTags) const
{
	const FMapForgeThemeScatterGraph* Best = nullptr;
	int32 BestDepth = -1;
	for (const FMapForgeThemeScatterGraph& Entry : ScatterGraphs)
	{
		if (!Entry.Tag.IsValid() || !RegionTags.HasTag(Entry.Tag))
		{
			continue;
		}
		int32 Depth = 0;
		for (const TCHAR C : Entry.Tag.ToString())
		{
			Depth += C == TEXT('.') ? 1 : 0;
		}
		if (Depth > BestDepth)
		{
			Best = &Entry;
			BestDepth = Depth;
		}
	}
	if (!Best)
	{
		Best = ScatterGraphs.FindByPredicate([](const FMapForgeThemeScatterGraph& E) { return E.Tag == MapForgeTags::Theme_Scatter; });
	}
	return Best;
}

bool UMapForgeTheme::ResolvePOIContent(const UMapForgeTheme* Theme, const FMapPOI& POI, FMapPOIContent& OutContent)
{
	OutContent = POI.Content;
	const bool bHasPrefab = !OutContent.PrefabActor.IsNull() || !OutContent.PrefabLevel.IsNull();
	if (!bHasPrefab && Theme)
	{
		const FGameplayTag Key = OutContent.ThemeKey.IsValid() ? OutContent.ThemeKey : POI.Type;
		if (const FMapForgeThemePrefabSet* Set = Key.IsValid() ? Theme->FindPrefabSet(Key) : nullptr)
		{
			// Deterministic per POI: the id already depends on the seed.
			uint64 H = POI.Id.Value * 0x9e3779b97f4a7c15ull;
			H ^= H >> 29;
			H *= 0xbf58476d1ce4e5b9ull;
			H ^= H >> 32;
			const float Random01 = float(H >> 40) / float(1 << 24);
			const int32 Variant = Set->PickVariant(Random01);
			if (Set->Variants.IsValidIndex(Variant))
			{
				const FMapForgeThemePrefab& Prefab = Set->Variants[Variant];
				OutContent.PrefabActor = Prefab.PrefabActor;
				OutContent.PrefabLevel = Prefab.PrefabLevel;
				if (OutContent.PCGGraph.IsNull())
				{
					OutContent.PCGGraph = Prefab.PCGGraph;
				}
			}
		}
	}
	return !OutContent.PrefabActor.IsNull() || !OutContent.PrefabLevel.IsNull() || !OutContent.PCGGraph.IsNull();
}

#if WITH_EDITOR
EDataValidationResult UMapForgeTheme::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	if (TerrainRegionLayers.Num() > MaxTerrainRegionLayers)
	{
		Context.AddWarning(FText::Format(LOCTEXT("TooManyRegionLayers", "Only the first {0} terrain region layers are used."), MaxTerrainRegionLayers));
	}
	return Result;
}
#endif

#undef LOCTEXT_NAMESPACE
