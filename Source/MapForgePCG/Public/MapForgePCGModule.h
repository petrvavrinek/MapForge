#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

MAPFORGEPCG_API DECLARE_LOG_CATEGORY_EXTERN(LogMapForgePCG, Log, All);

class FMapForgePCGModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
