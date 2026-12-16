#include "MapType/MapForgeMapTypeValidation.h"

#include "Anchors/MapForgeAnchorHandler.h"
#include "Graph/MapForgeGraph.h"
#include "MapForgeMapType.h"
#include "Realization/MapForgeRealizer.h"
#include "Realization/MapForgeRealizer_Anchors.h"
#include "Realization/MapForgeRealizer_NavMesh.h"
#include "Realization/MapForgeTheme.h"

namespace UE::MapForge::Editor
{
	namespace MapTypeValidationPrivate
	{
		FString GetTitle(const UMapForgeRealizer& Realizer)
		{
			return Realizer.GetClass()->GetDisplayNameText().ToString();
		}

		bool HasThemeEntry(const UMapForgeTheme& Theme, const FMapForgeThemeEntryUse& Use)
		{
			switch (Use.Kind)
			{
			case EMapForgeThemeEntryKind::Material: return Theme.FindMaterial(Use.Tag) != nullptr;
			case EMapForgeThemeEntryKind::MeshSet: return Theme.FindMeshSet(Use.Tag) != nullptr;
			case EMapForgeThemeEntryKind::PrefabSet: return Theme.FindPrefabSet(Use.Tag) != nullptr;
			// The default entry only serves regions without their own graph: any graph will do.
			case EMapForgeThemeEntryKind::ScatterGraph: return Theme.ScatterGraphs.ContainsByPredicate([](const FMapForgeThemeScatterGraph& E) { return !E.Graph.IsNull(); });
			}
			return true;
		}

		const TCHAR* GetKindText(EMapForgeThemeEntryKind Kind)
		{
			switch (Kind)
			{
			case EMapForgeThemeEntryKind::Material: return TEXT("material");
			case EMapForgeThemeEntryKind::MeshSet: return TEXT("mesh set");
			case EMapForgeThemeEntryKind::PrefabSet: return TEXT("prefab set");
			case EMapForgeThemeEntryKind::ScatterGraph: return TEXT("scatter graph");
			}
			return TEXT("entry");
		}
	}

	void SortProblems(TArray<FMapTypeProblem>& Problems)
	{
		Problems.StableSort([](const FMapTypeProblem& A, const FMapTypeProblem& B) { return A.Severity > B.Severity; });
	}

	TArray<FMapTypeProblem> ValidateMapType(const UMapForgeMapType& MapType)
	{
		using namespace MapTypeValidationPrivate;
		TArray<FMapTypeProblem> Problems;
		auto Add = [&Problems](EMapForgeSeverity Severity, const UObject* Target, FString Message)
		{
			Problems.Add({ Severity, MoveTemp(Message), Target });
		};

		// Graph
		if (!MapType.Graph)
		{
			Add(EMapForgeSeverity::Error, &MapType, TEXT("No graph is set, so nothing can be generated."));
		}
		else if (MapType.Graph->IsSubgraph())
		{
			Add(EMapForgeSeverity::Error, MapType.Graph, FString::Printf(TEXT("%s is a subgraph: it only runs inside a Subgraph node."), *MapType.Graph->GetName()));
		}
		else
		{
			TArray<FMapForgeDiagnostic> Diagnostics;
			MapType.Compile(Diagnostics);
			for (const FMapForgeDiagnostic& Diagnostic : Diagnostics)
			{
				if (Diagnostic.Severity != EMapForgeSeverity::Info)
				{
					Add(Diagnostic.Severity, MapType.Graph, FString::Printf(TEXT("Graph: %s%s%s"), *Diagnostic.NodeTitle,
						Diagnostic.NodeTitle.IsEmpty() ? TEXT("") : TEXT(": "), *Diagnostic.Message));
				}
			}
		}

		// Stack
		TArray<const UMapForgeRealizer*> Enabled;
		TArray<int32> StackIndex;
		for (int32 I = 0; I < MapType.Realizers.Num(); ++I)
		{
			const UMapForgeRealizer* Realizer = MapType.Realizers[I];
			if (!Realizer)
			{
				Add(EMapForgeSeverity::Warning, &MapType, FString::Printf(TEXT("Realizer %d is empty. Remove it."), I + 1));
			}
			else if (Realizer->bEnabled)
			{
				Enabled.Add(Realizer);
				StackIndex.Add(I);
			}
		}
		if (Enabled.IsEmpty())
		{
			Add(EMapForgeSeverity::Error, &MapType, TEXT("No realizer is enabled: a layout is generated, but nothing is built from it."));
		}
		else if (!Enabled.ContainsByPredicate([](const UMapForgeRealizer* R) { return R->GetStage() == EMapForgeRealizerStage::Terrain; }))
		{
			Add(EMapForgeSeverity::Warning, &MapType, TEXT("Nothing builds the ground: enable Terrain or Room Kit."));
		}

		TArray<int32> Cycles;
		const TArray<int32> Order = GetRealizerApplyOrder(Enabled, &Cycles);
		for (const int32 Index : Cycles)
		{
			Add(EMapForgeSeverity::Error, Enabled[Index], FString::Printf(TEXT("%s is in a dependency cycle: it runs before something it needs."), *GetTitle(*Enabled[Index])));
		}
		for (int32 I = 0; I < Enabled.Num(); ++I)
		{
			TArray<TSubclassOf<UMapForgeRealizer>> Dependencies;
			Enabled[I]->GetDependencies(Dependencies);
			for (int32 J = I + 1; J < Enabled.Num(); ++J)
			{
				if (!Cycles.Contains(I) && Dependencies.ContainsByPredicate([&](const TSubclassOf<UMapForgeRealizer>& C) { return C && Enabled[J]->IsA(C); }))
				{
					Add(EMapForgeSeverity::Warning, Enabled[I], FString::Printf(TEXT("%s is listed before %s but needs it, so it runs later than shown. Move it below."),
						*GetTitle(*Enabled[I]), *GetTitle(*Enabled[J])));
				}
			}
		}
		const int32 NavPlace = Order.IndexOfByPredicate([&Enabled](int32 I) { return Enabled[I]->IsA<UMapForgeRealizer_NavMesh>(); });
		for (int32 Place = NavPlace + 1; NavPlace != INDEX_NONE && Place < Order.Num(); ++Place)
		{
			const UMapForgeRealizer* Realizer = Enabled[Order[Place]];
			if (!Realizer->IsCosmetic() && !Realizer->IsA<UMapForgeRealizer_NavMesh>() && !Realizer->IsA<UMapForgeRealizer_Anchors>())
			{
				Add(EMapForgeSeverity::Warning, Realizer, FString::Printf(TEXT("%s runs after %s, so the navigation ignores what it builds. Move it above."),
					*GetTitle(*Realizer), *GetTitle(*Enabled[Order[NavPlace]])));
			}
		}

		// Theme
		bool bNeedsTheme = false;
		for (const UMapForgeRealizer* Realizer : Enabled)
		{
			TArray<FMapForgeThemeEntryUse> Uses;
			Realizer->GetThemeEntries(Uses);
			TSet<FGameplayTag> Seen;
			for (const FMapForgeThemeEntryUse& Use : Uses)
			{
				bool bSeen = false;
				Seen.Add(Use.Tag, &bSeen);
				if (bSeen || !Use.Tag.IsValid())
				{
					continue;
				}
				bNeedsTheme |= !Use.bOptional;
				if (MapType.Theme && !HasThemeEntry(*MapType.Theme, Use))
				{
					Add(Use.bOptional ? EMapForgeSeverity::Info : EMapForgeSeverity::Warning, Realizer, FString::Printf(TEXT("%s: the theme has no %s for %s%s"),
						*GetTitle(*Realizer), GetKindText(Use.Kind), *Use.Tag.ToString(), Use.bOptional ? TEXT(" (optional).") : TEXT(", so it builds nothing.")));
				}
			}
		}
		if (!MapType.Theme)
		{
			Add(bNeedsTheme ? EMapForgeSeverity::Warning : EMapForgeSeverity::Info, &MapType,
				bNeedsTheme ? TEXT("No theme is set. Some enabled realizers build nothing without one.") : TEXT("No theme is set. Realizers use their fallback assets."));
		}

		// Anchors
		const bool bAnchors = Enabled.ContainsByPredicate([](const UMapForgeRealizer* R) { return R->IsA<UMapForgeRealizer_Anchors>(); });
		if (MapType.AnchorHandlers && !bAnchors)
		{
			Add(EMapForgeSeverity::Warning, MapType.AnchorHandlers, TEXT("Anchor handlers are set, but no enabled Anchors realizer runs them."));
		}
		if (MapType.AnchorHandlers)
		{
			for (const FMapForgeAnchorHandlerEntry& Entry : MapType.AnchorHandlers->Handlers)
			{
				if (!Entry.Handler || !Entry.Tag.IsValid())
				{
					Add(EMapForgeSeverity::Warning, MapType.AnchorHandlers, FString::Printf(TEXT("%s: the entry for %s has no %s."), *MapType.AnchorHandlers->GetName(),
						Entry.Tag.IsValid() ? *Entry.Tag.ToString() : TEXT("an empty tag"), Entry.Handler ? TEXT("tag") : TEXT("handler")));
				}
			}
		}

		SortProblems(Problems);
		return Problems;
	}
}
