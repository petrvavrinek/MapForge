#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

MAPFORGE_API DECLARE_LOG_CATEGORY_EXTERN(LogMapForge, Log, All);

class FMapForgeModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
