#include "AgenUnLinkLog.h"
#include "Interfaces/IPluginManager.h"
#include "Interfaces/IProjectManager.h"
#include "Modules/ModuleManager.h"
#include "ProjectDescriptor.h"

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
	if (Plugins.FindPlugin(Name).IsValid())
	{
		// One of another Unreal version was here when the editor started. This reads the files again.
		Plugins.RefreshPluginsList();
	}
	else if (!Plugins.AddToPluginsList(PluginFile))
	{
		return false;
	}
	// Unreal switches such a plugin off in the project's file. It would be gone again at the next start.
	IProjectManager& Projects = IProjectManager::Get();
	const FProjectDescriptor* const Project = Projects.GetCurrentProject();
	const int32 Entry = Project != nullptr ? Project->FindPluginReferenceIndex(Name) : INDEX_NONE;
	FText Reason;
	if (Entry != INDEX_NONE && !Project->Plugins[Entry].bEnabled && !(Projects.SetPluginEnabled(Name, true, Reason) && Projects.SaveCurrentProjectToDisk(Reason)))
	{
		UE_LOG(LogAgenUnLink, Warning, TEXT("AgenUnLink could not be switched on for the next start: %s"), *Reason.ToString());
	}
	Plugins.MountNewlyCreatedPlugin(Name);
	return FModuleManager::Get().IsModuleLoaded(TEXT("AgenUnLinkEditor"));
}
