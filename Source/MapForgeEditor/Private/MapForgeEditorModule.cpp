#include "MapForgeEditorModule.h"

#include "Modules/ModuleManager.h"
#include "Preview/MapForgePreviewTools.h"

DEFINE_LOG_CATEGORY(LogMapForgeEditor);

void FMapForgeEditorModule::StartupModule()
{
	UE::MapForge::Editor::PreviewTools::Register();
}

void FMapForgeEditorModule::ShutdownModule()
{
	UE::MapForge::Editor::PreviewTools::Unregister();
}

IMPLEMENT_MODULE(FMapForgeEditorModule, MapForgeEditor)
