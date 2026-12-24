#pragma once

#include "CoreMinimal.h"
#include "History/Conversation.h"

namespace AgenUnLink
{
	enum class EHistoryDates : uint8 { All, Today, Last7Days, Last30Days };

	/** What the History tab shows. Agent and Search empty = everything. */
	struct FHistoryQuery
	{
		EHistoryDates Dates = EHistoryDates::All;
		bool bNewestFirst = false;
		FString Agent;    // HistoryAgent id
		FString Search;   // part of the title or of any row's text; letter case does not matter
	};

	/** The machine's local time for a UTC time, with the summer time of that day. Unknown (ticks 0) stays unknown. */
	AGENUNLINKCORE_API FDateTime HistoryLocalTime(const FDateTime& Utc);

	/** "Today", "Yesterday", "This week" (the five days before) or "Older". Both local. A time in the future is "Today", an unknown one "Older". Pure. */
	AGENUNLINKCORE_API FString HistoryDateGroup(const FDateTime& When, const FDateTime& Now);

	/** "just now", "5 min ago", "2 h ago", "yesterday", "3 days ago", then "Jun 4". Both local. Empty for an unknown time. Pure. */
	AGENUNLINKCORE_API FString HistoryRelativeTime(const FDateTime& When, const FDateTime& Now);

	/** "Jun 4, 2:07 PM", with the year when it is not Now's. Both local. Empty for an unknown time. Pure. */
	AGENUNLINKCORE_API FString HistoryTimeStamp(const FDateTime& When, const FDateTime& Now);

	/** Indices of the conversations that pass, in the order to show them. NewestFirst is sorted as LoadHistory returns it. */
	AGENUNLINKCORE_API TArray<int32> FilterHistory(TConstArrayView<FConversation> NewestFirst, const FHistoryQuery& Query, const FDateTime& NowUtc);

	/** The small text of a card: "3 prompts, 1 action" and the like. Pure. */
	AGENUNLINKCORE_API FString HistoryMetaText(const FConversation& Conversation);

	/** The conversation as plain text for the clipboard. Pure. */
	AGENUNLINKCORE_API FString HistoryConversationText(const FConversation& Conversation);

	/** Replies of more lines than this are folded. */
	inline constexpr int32 HistoryClampLines = 14;

	/** True, with the first HistoryClampLines lines and an ellipsis in OutShort, when Text has more lines. Pure. */
	AGENUNLINKCORE_API bool ClampHistoryReply(const FString& Text, FString& OutShort);

	/**
	 * The extra arguments that reopen a conversation; empty = it cannot be reopened from here. Antigravity can only go on
	 * with its latest conversation, so only the newest of its cards has any. Pure.
	 */
	AGENUNLINKCORE_API TArray<FString> HistoryResumeArgs(TConstArrayView<FConversation> NewestFirst, int32 Index);

	/**
	 * The usual Markdown of AI replies as Slate rich text with the styles b, i, bi and code: headings, bold, italic, code,
	 * bullets. A mark without its partner, and an underscore inside a word, stay as they are. Pure.
	 */
	AGENUNLINKCORE_API FString HistoryRichText(const FString& Markdown);

	/** The conversations of all CLIs for one project, newest first; those without a time last. Reads files; any thread. */
	AGENUNLINKCORE_API TArray<FConversation> LoadHistory(const FString& HomeDir, const FString& ProjectRoot, const FString& ProjectDataDir);
}
