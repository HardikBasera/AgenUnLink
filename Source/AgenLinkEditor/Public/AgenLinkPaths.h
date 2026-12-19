#pragma once

#include "CoreMinimal.h"

namespace AgenLink
{
	/** Absolute plugin base directory, forward slashes, no trailing slash. */
	AGENLINKEDITOR_API FString PluginDir();
	/** Absolute project directory, forward slashes, no trailing slash. */
	AGENLINKEDITOR_API FString ProjectRoot();
	/** <Project>/.agenlink, created on demand. */
	AGENLINKEDITOR_API FString ProjectDataDir();
	/** <Project>/Saved/AgenLink, created on demand. */
	AGENLINKEDITOR_API FString CacheDir();
}
