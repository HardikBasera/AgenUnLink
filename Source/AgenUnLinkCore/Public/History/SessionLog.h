#pragma once

#include "CoreMinimal.h"
#include "History/Conversation.h"

namespace AgenUnLink
{
	/** ProjectDataDir / "sessions.jsonl". ProjectDataDir is the project's ".agenunlink" directory. Pure. */
	AGENUNLINKCORE_API FString SessionLogPath(const FString& ProjectDataDir);

	/** One compact JSON object, no trailing newline: {"cli":<CliId>,"ts":"<NowUtc as ISO 8601 with milliseconds>"}. Pure. */
	AGENUNLINKCORE_API FString MakeSessionLogLine(const FString& CliId, const FDateTime& NowUtc);

	/**
	 * Appends MakeSessionLogLine + "\n" to SessionLogPath(ProjectDataDir), creating the directory.
	 * Best effort, so that a failed write never stops a terminal launch: false, with nothing written, when
	 * ProjectDataDir is empty or the file cannot be opened or written. Never asserts; does not log itself.
	 */
	AGENUNLINKCORE_API bool AppendSessionStart(const FString& ProjectDataDir, const FString& CliId, const FDateTime& NowUtc);

	/**
	 * Metadata-only stubs for one CLI, in file order: one per line whose "cli" equals CliId (case-sensitive)
	 * and whose "ts" is an ISO 8601 time. Each stub has the given Title, Agent = CliId, bMetaOnly and no turns. Pure.
	 */
	AGENUNLINKCORE_API TArray<FConversation> ParseSessionLog(const FString& Text, const FString& CliId, const FString& Title);

	/** Reads Path and calls ParseSessionLog. Empty when the file is missing, unreadable or larger than MaxHistoryFileBytes. */
	AGENUNLINKCORE_API TArray<FConversation> LoadSessionLogFile(const FString& Path, const FString& CliId, const FString& Title);
}
