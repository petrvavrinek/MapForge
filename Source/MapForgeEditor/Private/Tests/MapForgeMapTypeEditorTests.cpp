#include "MapForgeMapType.h"
#include "MapType/MapForgeMapTypeValidation.h"
#include "Misc/AutomationTest.h"
#include "Realization/MapForgeRealizer_Anchors.h"
#include "Realization/MapForgeRealizer_Cliffs.h"
#include "Realization/MapForgeRealizer_NavMesh.h"
#include "Realization/MapForgeRealizer_Portals.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "Realization/MapForgeTheme.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeMapTypeValidationTest, "MapForge.Editor.MapType.Validation", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
bool FMapForgeMapTypeValidationTest::RunTest(const FString& Parameters)
{
	using namespace UE::MapForge::Editor;

	const TStrongObjectPtr<UMapForgeMapType> MapType(NewObject<UMapForgeMapType>(GetTransientPackage()));
	auto Add = [&MapType](UClass* Class)
	{
		UMapForgeRealizer* Realizer = NewObject<UMapForgeRealizer>(MapType.Get(), Class);
		MapType->Realizers.Add(Realizer);
		return Realizer;
	};
	auto Has = [&MapType](EMapForgeSeverity Severity, const UObject* Target, const TCHAR* Text)
	{
		return ValidateMapType(*MapType).ContainsByPredicate([&](const FMapTypeProblem& P)
		{
			return P.Severity == Severity && P.Target.Get() == Target && P.Message.Contains(Text);
		});
	};

	TestTrue(TEXT("No graph is an error"), Has(EMapForgeSeverity::Error, MapType.Get(), TEXT("No graph")));
	TestTrue(TEXT("An empty stack is an error"), Has(EMapForgeSeverity::Error, MapType.Get(), TEXT("No realizer is enabled")));

	// Cliffs needs Terrain, but is listed first.
	UMapForgeRealizer* Cliffs = Add(UMapForgeRealizer_Cliffs::StaticClass());
	UMapForgeRealizer* Terrain = Add(UMapForgeRealizer_Terrain::StaticClass());
	TestTrue(TEXT("A dependency listed later is reported"), Has(EMapForgeSeverity::Warning, Cliffs, TEXT("listed before")));
	const TArray<const UMapForgeRealizer*> Stack = { Cliffs, Terrain };
	const TArray<int32> Order = UE::MapForge::GetRealizerApplyOrder(Stack);
	TestTrue(TEXT("It runs after its dependency"), Order == TArray<int32>{ 1, 0 });
	MapType->Realizers.Swap(0, 1);
	TestFalse(TEXT("Nothing to report in the right order"), Has(EMapForgeSeverity::Warning, Cliffs, TEXT("listed before")));

	TestTrue(TEXT("Cliffs needs a theme"), Has(EMapForgeSeverity::Warning, MapType.Get(), TEXT("No theme")));
	MapType->Theme = NewObject<UMapForgeTheme>(MapType.Get());
	TestTrue(TEXT("A missing mesh set is reported"), Has(EMapForgeSeverity::Warning, Cliffs, TEXT("no mesh set")));
	TestFalse(TEXT("A material with a fallback is no warning"), Has(EMapForgeSeverity::Warning, Terrain, TEXT("no material")));
	Cliffs->bEnabled = false;
	TestFalse(TEXT("A disabled realizer needs nothing"), Has(EMapForgeSeverity::Warning, Cliffs, TEXT("no mesh set")));
	Terrain->bEnabled = false;
	UMapForgeRealizer* Nav = Add(UMapForgeRealizer_NavMesh::StaticClass());
	TestTrue(TEXT("A stack without ground is reported"), Has(EMapForgeSeverity::Warning, MapType.Get(), TEXT("ground")));

	UMapForgeRealizer* Portals = Add(UMapForgeRealizer_Portals::StaticClass());
	UMapForgeRealizer* Anchors = Add(UMapForgeRealizer_Anchors::StaticClass());
	TestTrue(TEXT("Collision built after the navigation is reported"), Has(EMapForgeSeverity::Warning, Portals, TEXT("navigation ignores")));
	TestFalse(TEXT("Anchors belong after the navigation"), Has(EMapForgeSeverity::Warning, Anchors, TEXT("navigation ignores")));
	TestFalse(TEXT("The navigation itself is fine"), Has(EMapForgeSeverity::Warning, Nav, TEXT("navigation ignores")));

	const TArray<FMapTypeProblem> Problems = ValidateMapType(*MapType);
	TestTrue(TEXT("Errors come first"), !Problems.IsEmpty() && Problems[0].Severity == EMapForgeSeverity::Error);
	return true;
}

#endif
