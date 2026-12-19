#include "GitHub/GitParsers.h"
#include "GitHub/GitCommands.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace AgenUnLink
{
	// File-local helpers. A named namespace, not an anonymous one: in a unity build every .cpp of the
	// module is one translation unit, where anonymous namespaces merge and equal names would collide.
	namespace GitParsersPrivate
	{
		bool IsBlankText(const FString& Text)
		{
			for (const TCHAR Ch : Text)
			{
				if (!FChar::IsWhitespace(Ch))
				{
					return false;
				}
			}
			return true;
		}

		/** StdOut trimmed when the run succeeded, else "". */
		FString TrimmedOutputOfOkRun(const FGitRunResult& Result)
		{
			return Result.bOk ? Result.StdOut.TrimStartAndEnd() : FString();
		}

		/** The field's text when it is a JSON string, else "". Numbers and booleans are not converted. */
		FString StringFieldOrEmpty(const FJsonObject& Object, FStringView FieldName)
		{
			const TSharedPtr<FJsonValue> Field = Object.TryGetField(FieldName);
			return (Field.IsValid() && Field->Type == EJson::String) ? Field->AsString() : FString();
		}

		/** Removes every "ESC [ ... final" colour sequence; an unterminated one takes the rest of the line with it. */
		FString StripColourSequences(const FString& Line)
		{
			FString Out;
			Out.Reserve(Line.Len());
			const int32 Len = Line.Len();
			int32 Index = 0;
			while (Index < Len)
			{
				const TCHAR Ch = Line[Index];
				if (Ch == TCHAR(0x1B) && Index + 1 < Len && Line[Index + 1] == TEXT('['))
				{
					Index += 2;
					while (Index < Len && !(Line[Index] >= TCHAR(0x40) && Line[Index] <= TCHAR(0x7E)))
					{
						++Index;
					}
					++Index; // the final character, or one past the end
					continue;
				}
				Out.AppendChar(Ch);
				++Index;
			}
			return Out;
		}

		bool IsCodeChar(TCHAR Ch)
		{
			return (Ch >= TEXT('A') && Ch <= TEXT('Z')) || (Ch >= TEXT('0') && Ch <= TEXT('9'));
		}

		bool IsWordChar(TCHAR Ch)
		{
			return FChar::IsAlnum(Ch) || Ch == TEXT('_');
		}

		bool IsUrlTrailingChar(TCHAR Ch)
		{
			switch (Ch)
			{
			case TEXT('.'): case TEXT(','): case TEXT(';'): case TEXT(':'): case TEXT('!'): case TEXT('?'):
			case TEXT(')'): case TEXT(']'): case TEXT('}'): case TEXT('>'): case TEXT('\''): case TEXT('"'):
				return true;
			default:
				return false;
			}
		}

		/** The first "XXXX-XXXX" in Line that is not part of a longer word, else "". */
		FString FindDeviceCode(const FString& Line)
		{
			const int32 CodeLen = 9;
			const int32 Len = Line.Len();
			for (int32 Start = 0; Start + CodeLen <= Len; ++Start)
			{
				bool bMatch = Line[Start + 4] == TEXT('-');
				for (int32 Offset = 0; bMatch && Offset < CodeLen; ++Offset)
				{
					bMatch = (Offset == 4) || IsCodeChar(Line[Start + Offset]);
				}
				if (!bMatch)
				{
					continue;
				}
				if (Start > 0 && IsWordChar(Line[Start - 1]))
				{
					continue;
				}
				if (Start + CodeLen < Len && IsWordChar(Line[Start + CodeLen]))
				{
					continue;
				}
				return Line.Mid(Start, CodeLen);
			}
			return FString();
		}

		/** The first github.com URL in Line, without trailing punctuation; "" when there is none or it is too long. */
		FString FindDeviceUrl(const FString& Line)
		{
			const int32 MaxUrlChars = 200;
			const FString Prefix = FString(TEXT("https://")) + GitHubHost + TEXT("/");
			const int32 Start = Line.Find(Prefix, ESearchCase::CaseSensitive);
			if (Start == INDEX_NONE)
			{
				return FString();
			}
			int32 End = Start;
			while (End < Line.Len() && !FChar::IsWhitespace(Line[End]))
			{
				++End;
			}
			while (End > Start && IsUrlTrailingChar(Line[End - 1]))
			{
				--End;
			}
			// Only this first occurrence counts: a later one in the same line is not tried.
			return (End - Start <= MaxUrlChars) ? Line.Mid(Start, End - Start) : FString();
		}

		/** True when Token is 1 to 9 ASCII digits; OutValue is then its value. */
		bool ParseSmallCount(FStringView Token, int32& OutValue)
		{
			if (Token.Len() < 1 || Token.Len() > 9)
			{
				return false;
			}
			int32 Value = 0;
			for (const TCHAR Ch : Token)
			{
				if (Ch < TEXT('0') || Ch > TEXT('9'))
				{
					return false;
				}
				Value = Value * 10 + static_cast<int32>(Ch - TEXT('0'));
			}
			OutValue = Value;
			return true;
		}
	}

	FString FGitRunResult::Message() const
	{
		return GitParsersPrivate::IsBlankText(StdErr) ? StdOut : StdErr.TrimStartAndEnd();
	}

	FGitRunResult FGitRunResult::StartFailed(const FString& Reason, const FString& File)
	{
		FGitRunResult Result;
		Result.bOk = false;
		Result.ExitCode = -1;
		Result.StdErr = Reason + TEXT(" (is '") + File + TEXT("' installed and on PATH?)");
		return Result;
	}

	FString ParseGitBranch(const FGitRunResult& RevParse)
	{
		return GitParsersPrivate::TrimmedOutputOfOkRun(RevParse);
	}

	FString ParseGitRemoteUrl(const FGitRunResult& RemoteGetUrl)
	{
		return GitParsersPrivate::TrimmedOutputOfOkRun(RemoteGetUrl);
	}

	TArray<FString> ParseGitRecentCommits(const FGitRunResult& Log)
	{
		TArray<FString> Out;
		if (!Log.bOk)
		{
			return Out;
		}
		const FString& Text = Log.StdOut;
		int32 Start = 0;
		while (Start < Text.Len() && Out.Num() < GitRecentCommitCount)
		{
			int32 End = Text.Find(TEXT("\n"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
			if (End == INDEX_NONE)
			{
				End = Text.Len();
			}
			FString Line = Text.Mid(Start, End - Start).TrimStartAndEnd();
			if (!Line.IsEmpty())
			{
				Out.Add(MoveTemp(Line));
			}
			Start = End + 1;
		}
		return Out;
	}

	FGitRepoState MakeGitRepoState(bool bGitDirExists, const FGitRunResult& RevParse, const FGitRunResult& RemoteGetUrl, const FGitRunResult& Log)
	{
		FGitRepoState State;
		State.bIsRepo = bGitDirExists;
		if (bGitDirExists)
		{
			State.Branch = ParseGitBranch(RevParse);
			State.RemoteUrl = ParseGitRemoteUrl(RemoteGetUrl);
			State.RecentCommits = ParseGitRecentCommits(Log);
		}
		return State;
	}

	bool LooksLikeNothingToCommit(const FGitRunResult& Commit)
	{
		const FString Text = Commit.StdOut + Commit.StdErr;
		return Text.Contains(TEXT("nothing to commit"), ESearchCase::IgnoreCase)
			|| Text.Contains(TEXT("nothing added to commit"), ESearchCase::IgnoreCase);
	}

	FString ParseGhLogin(const FGitRunResult& ApiUser)
	{
		return GitParsersPrivate::TrimmedOutputOfOkRun(ApiUser);
	}

	TArray<FString> ParseGhAccounts(const FGitRunResult& AuthStatus)
	{
		static const TCHAR* const Word = TEXT("account");
		const int32 WordLen = 7;

		TArray<FString> Out;
		const FString Text = AuthStatus.StdOut + TEXT("\n") + AuthStatus.StdErr;
		const int32 Len = Text.Len();
		int32 Pos = 0;
		while (Pos < Len)
		{
			const int32 WordAt = Text.Find(Word, ESearchCase::CaseSensitive, ESearchDir::FromStart, Pos);
			if (WordAt == INDEX_NONE)
			{
				break;
			}
			int32 NameStart = WordAt + WordLen;
			while (NameStart < Len && FChar::IsWhitespace(Text[NameStart]))
			{
				++NameStart;
			}
			if (NameStart == WordAt + WordLen || NameStart == Len)
			{
				// No whitespace after the word, or nothing after the whitespace.
				Pos = WordAt + 1;
				continue;
			}
			int32 NameEnd = NameStart;
			while (NameEnd < Len && !FChar::IsWhitespace(Text[NameEnd]))
			{
				++NameEnd;
			}
			const FString Name = Text.Mid(NameStart, NameEnd - NameStart);
			if (!Out.ContainsByPredicate([&Name](const FString& Known) { return Known.Equals(Name, ESearchCase::CaseSensitive); }))
			{
				Out.Add(Name);
			}
			Pos = NameEnd;
		}
		return Out;
	}

	FGhAccountState MakeGhAccountState(const FGitRunResult& Version, const FGitRunResult& ApiUser, const FGitRunResult& AuthStatus)
	{
		FGhAccountState State;
		State.bGhInstalled = Version.bOk;
		if (!State.bGhInstalled)
		{
			return State;
		}
		State.ActiveLogin = ParseGhLogin(ApiUser);
		State.Accounts = ParseGhAccounts(AuthStatus);
		const int32 Found = State.Accounts.IndexOfByPredicate(
			[&State](const FString& Account) { return Account.Equals(State.ActiveLogin, ESearchCase::CaseSensitive); });
		State.ActiveIndex = (Found == INDEX_NONE) ? 0 : Found;
		return State;
	}

	FString FGitHubRepo::DisplayLabel() const
	{
		return NameWithOwner + TEXT("  (") + Visibility.ToLower() + TEXT(")");
	}

	TArray<FGitHubRepo> ParseGhRepoList(const FString& Json)
	{
		TArray<FGitHubRepo> Out;
		const FString Trimmed = Json.TrimStartAndEnd();
		if (Trimmed.IsEmpty())
		{
			return Out;
		}

		TArray<TSharedPtr<FJsonValue>> Elements;
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Trimmed);
		if (!FJsonSerializer::Deserialize(Reader, Elements))
		{
			return Out;
		}

		for (const TSharedPtr<FJsonValue>& Element : Elements)
		{
			if (Out.Num() >= GhMaxRepoListCount)
			{
				break;
			}
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (!Element.IsValid() || Element->Type != EJson::Object || !Element->TryGetObject(Object) || Object == nullptr || !Object->IsValid())
			{
				continue;
			}
			FGitHubRepo Repo;
			Repo.NameWithOwner = GitParsersPrivate::StringFieldOrEmpty(**Object, TEXTVIEW("nameWithOwner"));
			if (Repo.NameWithOwner.IsEmpty())
			{
				continue;
			}
			Repo.Visibility = GitParsersPrivate::StringFieldOrEmpty(**Object, TEXTVIEW("visibility"));
			Repo.UpdatedAt = GitParsersPrivate::StringFieldOrEmpty(**Object, TEXTVIEW("updatedAt"));
			Out.Add(MoveTemp(Repo));
		}
		return Out;
	}

	TArray<FGitHubRepo> ParseGhRepoList(const FGitRunResult& RepoList)
	{
		return RepoList.bOk ? ParseGhRepoList(RepoList.StdOut) : TArray<FGitHubRepo>();
	}

	bool FGhDeviceFlowParser::PushLine(const FString& Line)
	{
		const FString Plain = GitParsersPrivate::StripColourSequences(Line);
		if (UrlValue.IsEmpty())
		{
			UrlValue = GitParsersPrivate::FindDeviceUrl(Plain);
		}
		if (CodeValue.IsEmpty())
		{
			CodeValue = GitParsersPrivate::FindDeviceCode(Plain);
			return !CodeValue.IsEmpty();
		}
		return false;
	}

	FString FGhDeviceFlowParser::Url() const
	{
		return UrlValue.IsEmpty() ? FString(GitHubDeviceLoginUrl) : UrlValue;
	}

	EGitLinkOutcome ClassifyHistoryFromAncestry(bool bLocalHasHead, bool bRemoteHasBranch, bool bRemoteIsAncestorOfHead, bool bHeadIsAncestorOfRemote)
	{
		if (!bRemoteHasBranch || !bLocalHasHead)
		{
			return EGitLinkOutcome::LinkedClean;
		}
		if (bHeadIsAncestorOfRemote && !bRemoteIsAncestorOfHead)
		{
			return EGitLinkOutcome::LinkedRemoteAhead;
		}
		if (bRemoteIsAncestorOfHead && !bHeadIsAncestorOfRemote)
		{
			return EGitLinkOutcome::LinkedLocalAhead;
		}
		return (bRemoteIsAncestorOfHead && bHeadIsAncestorOfRemote) ? EGitLinkOutcome::LinkedClean : EGitLinkOutcome::LinkedDiverged;
	}

	bool ParseAheadBehind(const FString& StdOut, int32& OutAhead, int32& OutBehind)
	{
		int32 Values[2] = { 0, 0 };
		int32 TokenCount = 0;
		const int32 Len = StdOut.Len();
		int32 Index = 0;
		while (Index < Len)
		{
			const TCHAR Ch = StdOut[Index];
			if (Ch == TEXT(' ') || Ch == TEXT('\t') || Ch == TEXT('\r') || Ch == TEXT('\n'))
			{
				++Index;
				continue;
			}
			int32 End = Index;
			while (End < Len && StdOut[End] != TEXT(' ') && StdOut[End] != TEXT('\t') && StdOut[End] != TEXT('\r') && StdOut[End] != TEXT('\n'))
			{
				++End;
			}
			if (TokenCount == 2 || !GitParsersPrivate::ParseSmallCount(FStringView(*StdOut + Index, End - Index), Values[TokenCount]))
			{
				return false;
			}
			++TokenCount;
			Index = End;
		}
		if (TokenCount != 2)
		{
			return false;
		}
		OutAhead = Values[0];
		OutBehind = Values[1];
		return true;
	}

	EGitLinkOutcome ClassifyHistoryFromCounts(bool bLocalHasHead, bool bRemoteHasBranch, int32 Ahead, int32 Behind)
	{
		// A negative count is no count: it is treated as 0.
		return ClassifyHistoryFromAncestry(bLocalHasHead, bRemoteHasBranch, Behind <= 0, Ahead <= 0);
	}

	FString LinkOutcomeMessage(EGitLinkOutcome Outcome)
	{
		switch (Outcome)
		{
		case EGitLinkOutcome::LinkedClean:
			return TEXT("Linked. origin set; histories compatible.");
		case EGitLinkOutcome::LinkedRemoteAhead:
			return TEXT("Linked. Remote has commits you don't \u2014 pull before pushing.");
		case EGitLinkOutcome::LinkedLocalAhead:
			return TEXT("Linked. You have local commits to push.");
		case EGitLinkOutcome::LinkedDiverged:
			return TEXT("Linked, but local and remote have DIVERGED. Reconcile manually (pull/rebase) before pushing \u2014 no auto-merge performed.");
		case EGitLinkOutcome::Failed:
		default:
			return TEXT("Link failed.");
		}
	}

	bool ParseLfsVersion(const FGitRunResult& LfsVersion, FString& OutVersion)
	{
		static const TCHAR* const Prefix = TEXT("git-lfs/");
		const int32 PrefixLen = 8;

		// Worked out before OutVersion is written: it may be the same object as a field of LfsVersion.
		FString Version;
		if (LfsVersion.bOk)
		{
			const FString Trimmed = LfsVersion.StdOut.TrimStartAndEnd();
			if (Trimmed.StartsWith(Prefix, ESearchCase::CaseSensitive))
			{
				int32 End = PrefixLen;
				while (End < Trimmed.Len() && !FChar::IsWhitespace(Trimmed[End]))
				{
					++End;
				}
				Version = Trimmed.Mid(PrefixLen, End - PrefixLen);
			}
		}
		OutVersion = MoveTemp(Version);
		return !OutVersion.IsEmpty();
	}
}
