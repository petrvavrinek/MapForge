#include "MapForgeModule.h"

#include "Modules/ModuleManager.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU
#include "Debug/GameplayDebuggerCategory_MapForge.h"
#include "GameplayDebugger.h"
#endif

DEFINE_LOG_CATEGORY(LogMapForge);

void FMapForgeModule::StartupModule()
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	IGameplayDebugger& GameplayDebugger = IGameplayDebugger::Get();
	GameplayDebugger.RegisterCategory(TEXT("MapForge"), IGameplayDebugger::FOnGetCategory::CreateStatic(&FGameplayDebuggerCategory_MapForge::MakeInstance),
		EGameplayDebuggerCategoryState::EnabledInGameAndSimulate);
	GameplayDebugger.NotifyCategoriesChanged();
#endif
}

void FMapForgeModule::ShutdownModule()
{
#if WITH_GAMEPLAY_DEBUGGER_MENU
	if (IGameplayDebugger::IsAvailable())
	{
		IGameplayDebugger& GameplayDebugger = IGameplayDebugger::Get();
		GameplayDebugger.UnregisterCategory(TEXT("MapForge"));
		GameplayDebugger.NotifyCategoriesChanged();
	}
#endif
}

IMPLEMENT_MODULE(FMapForgeModule, MapForge)
