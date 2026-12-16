#pragma once

#include "Graph/MapForgeCompiledGraph.h"

namespace UE::MapForge::Tests
{
	/** A compiled graph with these values for its numeric variables. Null if one does not exist. */
	inline TSharedPtr<const FMapForgeCompiledGraph> WithValues(const TSharedPtr<const FMapForgeCompiledGraph>& Compiled, const TMap<FName, double>& Numbers)
	{
		FMapForgeVariableOverrides Overrides;
		for (const TPair<FName, double>& Number : Numbers)
		{
			const FPropertyBagPropertyDesc* Variable = Compiled ? Compiled->Variables.FindPropertyDescByName(Number.Key) : nullptr;
			if (!Variable || !Overrides.Set(*Variable, FMapForgeValueRef(Number.Value)))
			{
				return nullptr;
			}
		}
		TArray<FMapForgeDiagnostic> Diagnostics;
		return Compiled ? FMapForgeCompiler::ApplyOverrides(Compiled.ToSharedRef(), Overrides, Diagnostics) : nullptr;
	}
}
