#pragma once

#include "CoreMinimal.h"
#include "History/Conversation.h"

namespace AgenUnLink
{
	/**
	 * Folder name Claude Code uses for a working directory: every UTF-16 code unit other than A-Z, a-z
	 * and 0-9 becomes '-', so the result has the length of the input. No normalisation: pass exactly the
	 * directory string the CLI is started in. Pure.
	 */
	AGENUNLINKCORE_API FString EncodeClaudeProjectDir(const FString& ProjectRoot);

	/** HomeDir / ".claude" / "projects" / EncodeClaudeProjectDir(ProjectRoot), joined with '/'. HomeDir separators are kept as given. Pure. */
	AGENUNLINKCORE_API FString ClaudeProjectDir(const FString& HomeDir, const FString& ProjectRoot);

	/**
	 * Text of one Claude Code .jsonl transcript to a conversation: prompts, replies and the file and shell
	 * actions; thinking, tool results and other tools are dropped. Never fails: bad lines are skipped;
	 * no turns = empty Turns. Agent is "claude"; FilePath and SessionId stay empty. Pure.
	 */
	AGENUNLINKCORE_API FConversation ParseClaudeTranscript(const FString& Text);

	/**
	 * Reads and parses one transcript file, then sets FilePath, SessionId (the file's base name) and, when
	 * the transcript has no timestamp, StartedAt (the file's time stamp). False when the file is missing,
	 * unreadable, larger than MaxHistoryFileBytes or yields no turns; Out is then untouched.
	 */
	AGENUNLINKCORE_API bool LoadClaudeTranscriptFile(const FString& Path, FConversation& Out);

	/**
	 * Every transcript directly inside ClaudeProjectDir(HomeDir, ProjectRoot), newest first; equal start
	 * times are ordered by FilePath, case-sensitively. Empty when the folder is missing or either argument is empty.
	 */
	AGENUNLINKCORE_API TArray<FConversation> LoadClaudeHistory(const FString& HomeDir, const FString& ProjectRoot);

	/** HomeDir / ".gemini" / "antigravity-cli" / "history.jsonl", joined with '/'. Pure. */
	AGENUNLINKCORE_API FString AntigravityHistoryPath(const FString& HomeDir);

	/**
	 * Text of Antigravity's global history.jsonl to the conversations of one project, prompts only, in
	 * first-seen order. Records are matched by NormalizeProjectPath of their workspace and grouped by
	 * conversationId, case-sensitively. An empty ProjectRoot matches nothing. Pure.
	 */
	AGENUNLINKCORE_API TArray<FConversation> ParseAntigravityHistory(const FString& Text, const FString& ProjectRoot);

	/** Reads Path and calls ParseAntigravityHistory. Empty when the file is missing, unreadable or larger than MaxHistoryFileBytes. */
	AGENUNLINKCORE_API TArray<FConversation> LoadAntigravityHistoryFile(const FString& Path, const FString& ProjectRoot);
}
