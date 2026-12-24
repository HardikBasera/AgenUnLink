#include "History/HistoryList.h"
#include "Algo/Reverse.h"
#include "Analysis/AnalysisLog.h"
#include "Cli/CliProviders.h"
#include "History/SessionLog.h"
#include "History/TranscriptReader.h"
#include <ctime>

namespace AgenUnLink
{
	namespace
	{
		bool HistListUnknown(const FDateTime& When)
		{
			return When.GetTicks() == 0;
		}

		FString HistListDay(const FDateTime& When)
		{
			static const TCHAR* const Months[] = { TEXT("Jan"), TEXT("Feb"), TEXT("Mar"), TEXT("Apr"), TEXT("May"), TEXT("Jun"),
				TEXT("Jul"), TEXT("Aug"), TEXT("Sep"), TEXT("Oct"), TEXT("Nov"), TEXT("Dec") };
			return FString::Printf(TEXT("%s %d"), Months[When.GetMonth() - 1], When.GetDay());
		}

		int32 HistListDaysAgo(const FDateTime& When, const FDateTime& Now)
		{
			return int32((Now.GetDate() - When.GetDate()).GetTotalDays());
		}

		FString HistListCount(int32 Count, const TCHAR* One, const TCHAR* Many)
		{
			return FString::Printf(TEXT("%d %s"), Count, Count == 1 ? One : Many);
		}

		bool HistListFound(const FConversation& Conversation, const FString& Search)
		{
			return Search.IsEmpty() || Conversation.Title.Contains(Search, ESearchCase::IgnoreCase)
				|| Conversation.Turns.ContainsByPredicate([&Search](const FHistoryTurn& Turn) { return Turn.Text.Contains(Search, ESearchCase::IgnoreCase); });
		}

		bool HistListInDates(const FDateTime& StartedAt, EHistoryDates Dates, const FDateTime& NowUtc)
		{
			if (Dates == EHistoryDates::All)
			{
				return true;
			}
			if (HistListUnknown(StartedAt))
			{
				return false;
			}
			if (Dates == EHistoryDates::Today)
			{
				return HistoryDateGroup(HistoryLocalTime(StartedAt), HistoryLocalTime(NowUtc)) == TEXT("Today");
			}
			return StartedAt > NowUtc - FTimespan::FromDays(Dates == EHistoryDates::Last7Days ? 7.0 : 30.0);
		}

		// Looking for the partner of every mark takes the square of the line's length.
		constexpr int32 HistMarkMaxLine = 4000;

		void HistMarkRun(const FString& Text, const TCHAR* Style, FString& Out)
		{
			if (Text.IsEmpty())
			{
				return;
			}
			const FString Safe = Text.Replace(TEXT("&"), TEXT("&amp;")).Replace(TEXT("<"), TEXT("&lt;")).Replace(TEXT(">"), TEXT("&gt;"));
			Out += *Style == 0 ? Safe : FString::Printf(TEXT("<%s>"), Style) + Safe + TEXT("</>");
		}

		/** Where the mark of Width characters that opens at Open is closed, or INDEX_NONE. */
		int32 HistMarkClose(const FString& Line, int32 Open, int32 Width)
		{
			const TCHAR Mark = Line[Open];
			const auto Is = [&Line, Mark](int32 At) { return At >= 0 && At < Line.Len() && Line[At] == Mark; };
			const auto Word = [&Line](int32 At) { return At >= 0 && At < Line.Len() && FChar::IsAlnum(Line[At]); };
			const int32 First = Open + Width;
			if (First >= Line.Len() || FChar::IsWhitespace(Line[First]) || (Mark == TEXT('_') && Word(Open - 1)))
			{
				return INDEX_NONE;
			}
			for (int32 At = First + 1; At + Width <= Line.Len(); ++At)
			{
				if (!Is(At) || (Width == 2 && !Is(At + 1)) || FChar::IsWhitespace(Line[At - 1]))
				{
					continue;
				}
				int32 End = At;
				while (Is(End + Width))
				{
					++End;   // the outer mark of ***both*** is the last one
				}
				if (Width == 1 && End != At)
				{
					At = End;   // a double mark does not close a single one
					continue;
				}
				if (Mark != TEXT('_') || !Word(End + Width))
				{
					return End;
				}
			}
			return INDEX_NONE;
		}

		void HistMarkInline(const FString& Line, bool bBold, bool bItalic, FString& Out)
		{
			const TCHAR* Style = bBold ? (bItalic ? TEXT("bi") : TEXT("b")) : (bItalic ? TEXT("i") : TEXT(""));
			FString Plain;
			for (int32 At = 0; At < Line.Len();)
			{
				const TCHAR Char = Line[At];
				if (Char == TEXT('`'))
				{
					const int32 Close = Line.Find(TEXT("`"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1);
					if (Close > At + 1)
					{
						HistMarkRun(Plain, Style, Out);
						Plain.Reset();
						HistMarkRun(Line.Mid(At + 1, Close - At - 1), TEXT("code"), Out);
						At = Close + 1;
						continue;
					}
				}
				else if (Char == TEXT('*') || Char == TEXT('_'))
				{
					const int32 Width = At + 1 < Line.Len() && Line[At + 1] == Char ? 2 : 1;
					const int32 Close = HistMarkClose(Line, At, Width);
					if (Close != INDEX_NONE)
					{
						HistMarkRun(Plain, Style, Out);
						Plain.Reset();
						HistMarkInline(Line.Mid(At + Width, Close - At - Width), bBold || Width == 2, bItalic || Width == 1, Out);
						At = Close + Width;
						continue;
					}
					Plain += Line.Mid(At, Width);
					At += Width;
					continue;
				}
				Plain.AppendChar(Char);
				++At;
			}
			HistMarkRun(Plain, Style, Out);
		}
	}

	FDateTime HistoryLocalTime(const FDateTime& Utc)
	{
		if (HistListUnknown(Utc))
		{
			return Utc;
		}
		const time_t Seconds = time_t(Utc.ToUnixTimestamp());
		tm Local = {};
		if (localtime_s(&Local, &Seconds) != 0)
		{
			return Utc;
		}
		return FDateTime(Local.tm_year + 1900, Local.tm_mon + 1, Local.tm_mday, Local.tm_hour, Local.tm_min, FMath::Min(Local.tm_sec, 59), Utc.GetMillisecond());
	}

	FString HistoryDateGroup(const FDateTime& When, const FDateTime& Now)
	{
		const int32 Days = HistListUnknown(When) ? MAX_int32 : HistListDaysAgo(When, Now);
		return Days <= 0 ? TEXT("Today") : Days == 1 ? TEXT("Yesterday") : Days < 7 ? TEXT("This week") : TEXT("Older");
	}

	FString HistoryRelativeTime(const FDateTime& When, const FDateTime& Now)
	{
		if (HistListUnknown(When))
		{
			return FString();
		}
		const FTimespan Age = Now - When;
		if (Age.GetTotalMinutes() < 1.0)
		{
			return TEXT("just now");
		}
		if (Age.GetTotalMinutes() < 60.0)
		{
			return FString::Printf(TEXT("%d min ago"), int32(Age.GetTotalMinutes()));
		}
		const int32 Days = HistListDaysAgo(When, Now);
		if (Days == 0)
		{
			return FString::Printf(TEXT("%d h ago"), int32(Age.GetTotalHours()));
		}
		return Days == 1 ? FString(TEXT("yesterday")) : Days < 7 ? FString::Printf(TEXT("%d days ago"), Days) : HistListDay(When);
	}

	FString HistoryTimeStamp(const FDateTime& When, const FDateTime& Now)
	{
		if (HistListUnknown(When))
		{
			return FString();
		}
		const FString Year = When.GetYear() == Now.GetYear() ? FString() : FString::Printf(TEXT(" %d"), When.GetYear());
		return FString::Printf(TEXT("%s%s, %d:%02d %s"), *HistListDay(When), *Year, When.GetHour12(), When.GetMinute(), When.IsAfternoon() ? TEXT("PM") : TEXT("AM"));
	}

	TArray<int32> FilterHistory(TConstArrayView<FConversation> NewestFirst, const FHistoryQuery& Query, const FDateTime& NowUtc)
	{
		const FString Search = Query.Search.TrimStartAndEnd();
		TArray<int32> Out;
		for (int32 Index = 0; Index < NewestFirst.Num(); ++Index)
		{
			const FConversation& Conversation = NewestFirst[Index];
			if ((Query.Agent.IsEmpty() || Conversation.Agent == Query.Agent) && HistListInDates(Conversation.StartedAt, Query.Dates, NowUtc) && HistListFound(Conversation, Search))
			{
				Out.Add(Index);
			}
		}
		if (!Query.bNewestFirst)
		{
			Algo::Reverse(Out);
		}
		return Out;
	}

	FString HistoryMetaText(const FConversation& Conversation)
	{
		if (Conversation.Agent == HistoryAgent::Analysis)
		{
			return HistListCount(Conversation.Turns.Num(), TEXT("fix"), TEXT("fixes")) + (Conversation.SourceNote.IsEmpty() ? FString() : TEXT(", ") + Conversation.SourceNote);
		}
		if (Conversation.bMetaOnly)
		{
			return TEXT("ran in AgenUnLink");
		}
		const FString Prompts = HistListCount(CountTurns(Conversation, EHistoryTurnKind::You), TEXT("prompt"), TEXT("prompts"));
		const FCliProviderInfo* Provider = FindCliProvider(Conversation.Agent);
		if (Provider != nullptr && Conversation.Agent != HistoryAgent::Claude)
		{
			return Prompts + TEXT(", replies in ") + Provider->DisplayName;
		}
		return Prompts + TEXT(", ") + HistListCount(CountTurns(Conversation, EHistoryTurnKind::Action), TEXT("action"), TEXT("actions"));
	}

	FString HistoryConversationText(const FConversation& Conversation)
	{
		const FCliProviderInfo* Provider = FindCliProvider(Conversation.Agent);
		const FString Name = Provider != nullptr ? Provider->DisplayName : FString(TEXT("Analysis"));
		TArray<FString> Parts;
		for (const FHistoryTurn& Turn : Conversation.Turns)
		{
			switch (Turn.Kind)
			{
			case EHistoryTurnKind::You: Parts.Add(TEXT("You:\n") + Turn.Text); break;
			case EHistoryTurnKind::Reply: Parts.Add(Name + TEXT(":\n") + Turn.Text); break;
			case EHistoryTurnKind::Action: Parts.Add(Turn.Detail.IsEmpty() ? Turn.Text : Turn.Text + TEXT("\n") + Turn.Detail); break;
			}
		}
		return FString::Join(Parts, TEXT("\n\n"));
	}

	bool ClampHistoryReply(const FString& Text, FString& OutShort)
	{
		int32 Lines = 1;
		for (int32 At = 0; At < Text.Len(); ++At)
		{
			if (Text[At] == TEXT('\n') && ++Lines > HistoryClampLines)
			{
				OutShort = Text.Left(At) + TEXT("\n\u2026");
				return true;
			}
		}
		return false;
	}

	TArray<FString> HistoryResumeArgs(TConstArrayView<FConversation> NewestFirst, int32 Index)
	{
		if (!NewestFirst.IsValidIndex(Index))
		{
			return {};
		}
		const FConversation& Conversation = NewestFirst[Index];
		if (Conversation.Agent == HistoryAgent::Antigravity
			&& Index != NewestFirst.IndexOfByPredicate([](const FConversation& Other) { return Other.Agent == HistoryAgent::Antigravity; }))
		{
			return {};
		}
		return CliResumeArgs(Conversation.Agent, Conversation.SessionId);
	}

	FString HistoryRichText(const FString& Markdown)
	{
		TArray<FString> Lines;
		Markdown.Replace(TEXT("\r\n"), TEXT("\n")).ParseIntoArray(Lines, TEXT("\n"), false);
		TArray<FString> Out;
		bool bFence = false;
		for (const FString& Line : Lines)
		{
			const FString Trimmed = Line.TrimStart();
			if (Trimmed.StartsWith(TEXT("```"), ESearchCase::CaseSensitive))
			{
				bFence = !bFence;
				continue;
			}
			FString& Rich = Out.AddDefaulted_GetRef();
			if (bFence || Line.Len() > HistMarkMaxLine)
			{
				HistMarkRun(Line, bFence ? TEXT("code") : TEXT(""), Rich);
				continue;
			}
			int32 Hashes = 0;
			while (Hashes < Trimmed.Len() && Trimmed[Hashes] == TEXT('#'))
			{
				++Hashes;
			}
			if (Hashes > 0 && Hashes <= 6 && Hashes < Trimmed.Len() && Trimmed[Hashes] == TEXT(' '))
			{
				HistMarkInline(Trimmed.Mid(Hashes + 1), true, false, Rich);
			}
			else if (Trimmed.StartsWith(TEXT("- "), ESearchCase::CaseSensitive) || Trimmed.StartsWith(TEXT("* "), ESearchCase::CaseSensitive))
			{
				Rich = Line.Left(Line.Len() - Trimmed.Len()) + TEXT("  \u2022 ");
				HistMarkInline(Trimmed.Mid(2), false, false, Rich);
			}
			else
			{
				HistMarkInline(Line, false, false, Rich);
			}
		}
		return FString::Join(Out, TEXT("\n")).TrimEnd();
	}

	TArray<FConversation> LoadHistory(const FString& HomeDir, const FString& ProjectRoot, const FString& ProjectDataDir)
	{
		const FString Log = SessionLogPath(ProjectDataDir);
		TArray<FConversation> Out = LoadClaudeHistory(HomeDir, ProjectRoot);
		TArray<FConversation> Antigravity = LoadAntigravityHistoryFile(AntigravityHistoryPath(HomeDir), ProjectRoot);
		Out.Append(Antigravity.Num() > 0 ? MoveTemp(Antigravity) : LoadSessionLogFile(Log, HistoryAgent::Antigravity, TEXT("Antigravity session")));
		Out.Append(LoadSessionLogFile(Log, HistoryAgent::Codex, TEXT("Codex session")));
		Out.Append(LoadAnalysisLogFile(AnalysisLogPath(ProjectDataDir)));
		Out.StableSort([](const FConversation& A, const FConversation& B) { return A.StartedAt > B.StartedAt; });
		return Out;
	}
}
