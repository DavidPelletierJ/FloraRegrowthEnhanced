#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

FLORAREGROWTHENHANCED_API DECLARE_LOG_CATEGORY_EXTERN(LogFloraRegrowth, Log, All);

class FFloraRegrowthEnhancedModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
