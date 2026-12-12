#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

MAPFORGEEDITOR_API DECLARE_LOG_CATEGORY_EXTERN(LogMapForgeEditor, Log, All);

class FMapForgeEditorModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
