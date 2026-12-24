#pragma once

#include "Analysis/AnalysisLog.h"
#include "CoreMinimal.h"

class UWorld;

namespace AgenUnLink
{
	/**
	 * Applies the fixes one after the other; one that fails does not stop the rest. Each level fix is one entry in the undo
	 * history and is not saved. Asset fixes are saved at once and have no undo; an asset with unsaved changes is refused.
	 * Source and LogDir are for AppendAnalysisLog; an empty LogDir writes nothing. Game thread, not during play.
	 */
	AGENUNLINKEDITOR_API TArray<FFixResult> ApplyFixes(UWorld& World, TConstArrayView<FFixRequest> Fixes, const FString& Source, const FString& LogDir, bool& bOutLevelDirty);
}
