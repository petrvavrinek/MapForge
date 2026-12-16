#include "MapForgeEditorModule.h"

#include "Modules/ModuleManager.h"
#include "Preview/MapForgePreviewTools.h"
#include "Variables/MapForgeVariableEditing.h"

DEFINE_LOG_CATEGORY(LogMapForgeEditor);

void FMapForgeEditorModule::StartupModule()
{
	UE::MapForge::Editor::PreviewTools::Register();
	UE::MapForge::Editor::FVariableOverridesCustomization::Register();
}

void FMapForgeEditorModule::ShutdownModule()
{
	UE::MapForge::Editor::FVariableOverridesCustomization::Unregister();
	UE::MapForge::Editor::PreviewTools::Unregister();
}

IMPLEMENT_MODULE(FMapForgeEditorModule, MapForgeEditor)
