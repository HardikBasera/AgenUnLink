#include "AgenLinkPaths.h"
#include "AgenLinkLog.h"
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
			UE_LOG(LogAgenLink, Warning, TEXT("Could not create directory '%s'."), *Dir);
		}
		return Dir;
	}
}

FString AgenLink::PluginDir()
{
	const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AgenLink"));
	if (!Plugin.IsValid())
	{
		UE_LOG(LogAgenLink, Warning, TEXT("Plugin 'AgenLink' was not found; the plugin directory is unknown."));
		return FString();
	}
	return Normalize(Plugin->GetBaseDir());
}

FString AgenLink::ProjectRoot()
{
	return Normalize(FPaths::ProjectDir());
}

FString AgenLink::ProjectDataDir()
{
	return EnsureDir(Normalize(FPaths::Combine(FPaths::ProjectDir(), TEXT(".agenlink"))));
}

FString AgenLink::CacheDir()
{
	return EnsureDir(Normalize(FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("AgenLink"))));
}
