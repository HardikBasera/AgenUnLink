#include "AgenUnLinkLog.h"
#include "Interfaces/IPluginManager.h"
#include "Modules/ModuleManager.h"

DEFINE_LOG_CATEGORY(LogAgenUnLink);

IMPLEMENT_MODULE(FDefaultModuleImpl, AgenUnLinkCore)

/**
 * For install.py: Unreal lets no script load a plugin that has just been copied into the project, so the script opens this DLL and calls this.
 * Game thread.
 */
extern "C" DLLEXPORT bool AgenUnLinkLoadIntoEditor(const TCHAR* PluginFile)
{
	const TCHAR* const Name = TEXT("AgenUnLink");
	IPluginManager& Plugins = IPluginManager::Get();
	if (!Plugins.AddToPluginsList(PluginFile))
	{
		return false;
	}
	Plugins.MountNewlyCreatedPlugin(Name);
	return FModuleManager::Get().IsModuleLoaded(TEXT("AgenUnLinkEditor"));
}
