#include "AgenUnLinkPaths.h"
#include "AgenUnLinkLog.h"
#include "Interfaces/IPluginManager.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

namespace
{
	FString Normalize(const FString& InPath)
	{
		FString Result = FPaths::ConvertRelativePathToFull(InPath);
		FPaths::NormalizeFilename(Result);
		FPaths::RemoveDuplicateSlashes(Result);
		while (Result.Len() > 1 && Result.EndsWith(TEXT("/")))
		{
			Result.LeftChopInline(1, EAllowShrinking::No);
		}
		return Result;
	}

	FString EnsureDir(const FString& Dir)
	{
		IFileManager& FileManager = IFileManager::Get();
		if (!FileManager.MakeDirectory(*Dir, true) && !FileManager.DirectoryExists(*Dir))
		{
			UE_LOG(LogAgenUnLink, Warning, TEXT("Could not create directory '%s'."), *Dir);
		}
		return Dir;
	}
}

FString AgenUnLink::PluginDir()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AgenUnLink"));
	if (!Plugin.IsValid())
	{
		UE_LOG(LogAgenUnLink, Warning, TEXT("Plugin 'AgenUnLink' was not found; the plugin directory is unknown."));
		return FString();
	}
	return Normalize(Plugin->GetBaseDir());
}

FString AgenUnLink::ProjectRoot()
{
	return Normalize(FPaths::ProjectDir());
}

FString AgenUnLink::ProjectDataDir()
{
	return EnsureDir(Normalize(FPaths::Combine(FPaths::ProjectDir(), TEXT(".agenunlink"))));
}

FString AgenUnLink::CacheDir()
{
	return EnsureDir(Normalize(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("AgenUnLink"))));
}
