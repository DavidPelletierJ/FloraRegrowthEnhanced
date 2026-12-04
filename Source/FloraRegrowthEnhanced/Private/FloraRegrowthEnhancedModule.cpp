#include "FloraRegrowthEnhancedModule.h"
#include "FRECore.h"

DEFINE_LOG_CATEGORY(LogFloraRegrowth);

void FFloraRegrowthEnhancedModule::StartupModule()
{
	// SML native hooks only work in the packaged game, not in the editor.
#if !WITH_EDITOR
	FFRECore::InstallHooks();
#endif
}

void FFloraRegrowthEnhancedModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FFloraRegrowthEnhancedModule, FloraRegrowthEnhanced)
