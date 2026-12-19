#pragma once
#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** Marker line that opens the rules block. Its presence anywhere in AGENTS.md means "rules already there". */
	inline constexpr const TCHAR* AgentsRulesMarker = TEXT("<!-- agenunlink:rules:v2 -->");

	/** Largest existing file EnsureProjectMemoryFiles will read and extend, in bytes (4 MiB). */
	inline constexpr int64 MaxMemoryFileBytes = 4 * 1024 * 1024;

	/** Project facts for the AGENTS.md seed, gathered by the caller. Plain text; any field may be empty. */
	struct FProjectFacts
	{
		FString EngineVersion;   // e.g. "5.8.4"
		FString ProjectName;     // e.g. "MyGame"
		FString RendererNotes;   // e.g. "Lumen GI and reflections, Virtual Shadow Maps, TSR"
	};

	/** The hard-rules block and tool cheat sheet. Starts with the marker line, LF line endings, ends with one LF. Constant text. */
	AGENUNLINKCORE_API FString BuildAgentsRulesBlock();

	/** Full content of a new AGENTS.md: title, facts, rules block, memory guidance, notes. LF line endings, ends with one LF. */
	AGENUNLINKCORE_API FString BuildAgentsSeed(const FProjectFacts& Facts);

	/** Existing unchanged when it contains AgentsRulesMarker; otherwise Existing + "\n" + BuildAgentsRulesBlock(). */
	AGENUNLINKCORE_API FString UpgradeAgentsFile(const FString& Existing);

	/** Header text of a new CLAUDE.md / GEMINI.md (everything before the "@AGENTS.md" line). Constant text. */
	AGENUNLINKCORE_API FString ProjectMemoryIncludeHeader();

	/**
	 * Empty Existing (a new file): HeaderForNewFile + "@AGENTS.md\n".
	 * Existing that contains "AGENTS.md": unchanged. Otherwise Existing + "\n@AGENTS.md\n".
	 */
	AGENUNLINKCORE_API FString EnsureIncludeLine(const FString& Existing, const FString& HeaderForNewFile);

	/** Existing plus the AgenUnLink header line and every ignore entry not already present as a whole line, in Existing's line-ending style. */
	AGENUNLINKCORE_API FString MergeGitignoreBlock(const FString& Existing);

	/**
	 * Applies the four transforms to AGENTS.md, CLAUDE.md, GEMINI.md and .gitignore in ProjectRoot.
	 * Existing bytes are never rewritten: a missing file is created, an existing file is only appended to,
	 * and a file whose content would not change is not opened for writing. New bytes are UTF-8 without a byte-order mark.
	 * Returns true when all four files are in their target state; otherwise false with OutError naming each
	 * file that was skipped or failed (messages joined with "; "). One file failing does not stop the others.
	 * OutError is emptied first. Blocking file I/O; touches no engine objects; logs nothing; callable from any thread.
	 */
	AGENUNLINKCORE_API bool EnsureProjectMemoryFiles(const FString& ProjectRoot, const FProjectFacts& Facts, FString& OutError);
}
