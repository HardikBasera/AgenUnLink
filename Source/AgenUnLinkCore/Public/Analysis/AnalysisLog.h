#pragma once

#include "CoreMinimal.h"
#include "History/Conversation.h"
#include "Templates/SharedPointer.h"

class FJsonObject;

namespace AgenUnLink
{
	struct FFixRequest
	{
		FString Type;     // a name of GetFixTypes()
		FString Target;   // actor, or asset path
		FString Value;    // empty = the usual value
	};

	struct FFixResult
	{
		FString Type;
		FString Target;
		bool bOk = false;
		bool bPermanent = false;   // asset fix: saved, no undo
		FString Text;              // what was done, or why not
	};

	/** {type,target,ok:true,result,permanent} or {type,target,ok:false,error}. Pure. */
	AGENUNLINKCORE_API TSharedRef<FJsonObject> FixResultToJson(const FFixResult& Result);

	/** ProjectDataDir / "analysis.jsonl". Pure. */
	AGENUNLINKCORE_API FString AnalysisLogPath(const FString& ProjectDataDir);

	/** Adds one line for one use of the fixer. Source is tab or bridge. Best effort: false when it cannot be written. */
	AGENUNLINKCORE_API bool AppendAnalysisLog(const FString& ProjectDataDir, const FString& Source, TConstArrayView<FFixResult> Results, bool bLevelDirty, const FDateTime& NowUtc);

	/** One history card for each line, in file order; lines that cannot be read are skipped. Pure. */
	AGENUNLINKCORE_API TArray<FConversation> ParseAnalysisLog(const FString& Text);
	AGENUNLINKCORE_API TArray<FConversation> LoadAnalysisLogFile(const FString& Path);
}
