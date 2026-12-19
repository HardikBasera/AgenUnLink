#pragma once

#include "CoreMinimal.h"
#include "Misc/DateTime.h"

namespace AgenUnLink
{
	enum class EHistoryTurnKind : uint8 { You, Reply, Action };
	enum class EHistoryActionKind : uint8 { None, FileWrite, FileEdit, ShellCommand, Fix };

	/** One row of a conversation. ActionKind is None unless Kind is Action. Detail is used by Action rows only; empty = nothing to expand. */
	struct FHistoryTurn
	{
		EHistoryTurnKind Kind = EHistoryTurnKind::You;
		EHistoryActionKind ActionKind = EHistoryActionKind::None;
		FString Text;
		FString Detail;
	};

	/** One history card. Plain data; copyable; no UObject. */
	struct FConversation
	{
		FString Title;
		FDateTime StartedAt;              // UTC. Ticks 0 (default-constructed) = unknown.
		FString FilePath;                 // Claude transcripts loaded from disk only; else empty.
		FString SessionId;                // Claude: transcript file base name. Antigravity: conversationId. Else empty.
		FString Agent = TEXT("claude");   // "claude" | "antigravity" | "codex" | "analysis"
		bool bMetaOnly = false;           // true for session-log stubs
		FString SourceNote;               // analysis cards only: "Analysis tab" | "Terminal/MCP"
		TArray<FHistoryTurn> Turns;
	};

	namespace HistoryAgent
	{
		inline constexpr const TCHAR* Claude = TEXT("claude");
		inline constexpr const TCHAR* Antigravity = TEXT("antigravity");
		inline constexpr const TCHAR* Codex = TEXT("codex");
		inline constexpr const TCHAR* Analysis = TEXT("analysis");
	}
	inline constexpr const TCHAR* UntitledSessionTitle = TEXT("(untitled session)");

	/**
	 * Single-line title of at most 60 UTF-16 code units: CR and LF each become a space, the text is trimmed,
	 * and a longer text is cut to 59 units (58 when the 59th is the first half of a surrogate pair) plus U+2026. Pure.
	 */
	AGENUNLINKCORE_API FString ClipTitle(const FString& Text);

	/**
	 * ISO 8601 text to UTC; a text without a zone designator is UTC, and the precision is one millisecond.
	 * False for anything else and for a result outside the FDateTime range (ticks 0, which means "unknown",
	 * is refused too); OutUtc is then left unchanged. Pure.
	 */
	AGENUNLINKCORE_API bool ParseHistoryTimestamp(const FString& Text, FDateTime& OutUtc);

	/**
	 * Comparison key for project paths: '/' becomes '\', trailing '\' are removed, and the ASCII letters
	 * A-Z are lower-cased. Non-ASCII characters are unchanged. Pure.
	 */
	AGENUNLINKCORE_API FString NormalizeProjectPath(const FString& Path);

	/** Number of turns of the given kind. Pure. */
	AGENUNLINKCORE_API int32 CountTurns(const FConversation& Conversation, EHistoryTurnKind Kind);

	/** Largest transcript or log file, in bytes, that the Load...File functions read: 256 MiB. */
	inline constexpr int64 MaxHistoryFileBytes = 268435456;

	/** True exactly when 0 <= SizeBytes <= MaxHistoryFileBytes. Pure. */
	AGENUNLINKCORE_API bool IsHistoryFileSizeAllowed(int64 SizeBytes);
}
