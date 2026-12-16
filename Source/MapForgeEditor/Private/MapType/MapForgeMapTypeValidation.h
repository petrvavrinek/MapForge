#pragma once

#include "CoreMinimal.h"
#include "Graph/MapForgeDiagnostics.h"

class UMapForgeMapType;

namespace UE::MapForge::Editor
{
	/** Something wrong, or worth knowing, about a Map Type. */
	struct FMapTypeProblem
	{
		EMapForgeSeverity Severity = EMapForgeSeverity::Warning;
		FString Message;
		/** What it is about: a realizer of the Map Type, its graph, theme or anchor handlers. */
		TWeakObjectPtr<const UObject> Target;
	};

	/**
	 * Problems that show without generating a map: graph errors, a missing graph or theme, theme entries the enabled realizers look up but the theme does not
	 * have, and realizers in an order that does not work.
	 * Errors first.
	 * Game thread.
	 */
	TArray<FMapTypeProblem> ValidateMapType(const UMapForgeMapType& MapType);

	void SortProblems(TArray<FMapTypeProblem>& Problems);
}
