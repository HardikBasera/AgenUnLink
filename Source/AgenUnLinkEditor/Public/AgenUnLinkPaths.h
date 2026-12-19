#pragma once

#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** Absolute plugin base directory, forward slashes, no trailing slash. */
	AGENUNLINKEDITOR_API FString PluginDir();
	/** Absolute project directory, forward slashes, no trailing slash. */
	AGENUNLINKEDITOR_API FString ProjectRoot();
	/** <Project>/.agenunlink, created on demand. */
	AGENUNLINKEDITOR_API FString ProjectDataDir();
	/** <Project>/Saved/AgenUnLink, created on demand. */
	AGENUNLINKEDITOR_API FString CacheDir();
}
