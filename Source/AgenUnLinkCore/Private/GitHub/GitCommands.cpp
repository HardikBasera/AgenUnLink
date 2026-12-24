#include "GitHub/GitCommands.h"

namespace AgenUnLink
{
	// File-local helpers. A named namespace, not an anonymous one: in a unity build every .cpp of the
	// module is one translation unit, where anonymous namespaces merge and equal names would collide.
	namespace GitCommandsPrivate
	{
		/** The branch a builder uses: GitDefaultBranch for an empty name. False when it is not safe to pass to git. */
		bool EffectiveBranch(const FString& Branch, FString& OutBranch)
		{
			OutBranch = Branch.IsEmpty() ? FString(GitDefaultBranch) : Branch;
			return IsValidBranchName(OutBranch);
		}

		/** True when git or gh could read a positional argument as an option, or would get none at all. */
		bool IsEmptyOrOption(const FString& Value)
		{
			return Value.IsEmpty() || Value[0] == TEXT('-');
		}

		bool IsBlank(const FString& Text)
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

		/** The folder rule: appends "<Folder>\<Tail>" unless Folder is blank or holds a character no path may contain. */
		void AppendCandidate(const FString& Folder, const TCHAR* Tail, TArray<FString>& Out)
		{
			FString Candidate = Folder.TrimStartAndEnd();
			if (Candidate.IsEmpty())
			{
				return;
			}
			for (const TCHAR Ch : Candidate)
			{
				if (Ch == TEXT('"') || Ch == TEXT('<') || Ch == TEXT('>') || Ch == TEXT('|') || Ch < TCHAR(0x20))
				{
					return;
				}
			}
			const TCHAR Last = Candidate[Candidate.Len() - 1];
			if (Last != TEXT('\\') && Last != TEXT('/') && Last != TEXT(':'))
			{
				Candidate.AppendChar(TEXT('\\'));
			}
			Candidate.Append(Tail);
			Out.Add(MoveTemp(Candidate));
		}

		/** One candidate per usable ';'-separated piece of each PATH text, in order, duplicates kept. */
		void AppendPathCandidates(TConstArrayView<FString> PathValues, const TCHAR* ExeName, TArray<FString>& Out)
		{
			for (const FString& PathValue : PathValues)
			{
				int32 Start = 0;
				while (Start < PathValue.Len())
				{
					int32 End = PathValue.Find(TEXT(";"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
					if (End == INDEX_NONE)
					{
						End = PathValue.Len();
					}
					AppendCandidate(PathValue.Mid(Start, End - Start), ExeName, Out);
					Start = End + 1;
				}
			}
		}

		void AppendBackslashes(FString& Out, int32 Count)
		{
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Out.AppendChar(TEXT('\\'));
			}
		}

		bool NeedsQuotes(const FString& Arg)
		{
			if (Arg.IsEmpty())
			{
				return true;
			}
			for (const TCHAR Ch : Arg)
			{
				if (Ch == TEXT(' ') || Ch == TEXT('\t') || Ch == TEXT('\n') || Ch == TEXT('\v') || Ch == TEXT('"'))
				{
					return true;
				}
			}
			return false;
		}
	}

	bool IsValidBranchName(const FString& Branch)
	{
		const int32 Len = Branch.Len();
		if (Len < 1 || Len > 255)
		{
			return false;
		}
		const TCHAR* S = *Branch;
		// git allows a leading '+', but in a push argument it means "force": such a name is refused as well.
		if (S[0] == TEXT('-') || S[0] == TEXT('+') || S[0] == TEXT('/') || S[Len - 1] == TEXT('/') || S[Len - 1] == TEXT('.'))
		{
			return false;
		}
		if (Len == 1 && S[0] == TEXT('@'))
		{
			return false;
		}

		int32 ComponentStart = 0;
		for (int32 Index = 0; Index < Len; ++Index)
		{
			const TCHAR Ch = S[Index];
			if (Ch < TCHAR(0x21) || Ch == TCHAR(0x7F))
			{
				return false;
			}
			switch (Ch)
			{
			case TEXT('~'): case TEXT('^'): case TEXT(':'): case TEXT('?'): case TEXT('*'): case TEXT('['): case TEXT('\\'):
				return false;
			default:
				break;
			}
			if (Index + 1 < Len)
			{
				const TCHAR Next = S[Index + 1];
				if ((Ch == TEXT('.') && Next == TEXT('.')) || (Ch == TEXT('@') && Next == TEXT('{')) || (Ch == TEXT('/') && Next == TEXT('/')))
				{
					return false;
				}
			}

			// A component ends before a '/' and at the end of the name.
			const bool bLastOfComponent = (Index + 1 == Len) || (S[Index + 1] == TEXT('/'));
			if (Ch != TEXT('/') && bLastOfComponent)
			{
				const int32 ComponentLen = Index + 1 - ComponentStart;
				if (S[ComponentStart] == TEXT('.'))
				{
					return false;
				}
				if (ComponentLen >= 5 && FCString::Strncmp(S + Index + 1 - 5, TEXT(".lock"), 5) == 0)
				{
					return false;
				}
			}
			if (Ch == TEXT('/'))
			{
				ComponentStart = Index + 1;
			}
		}
		return true;
	}

	FString NormalizeCommitMessage(const FString& Message)
	{
		if (GitCommandsPrivate::IsBlank(Message))
		{
			return FString(GitFallbackCommitMessage);
		}
		FString Out = Message;
		Out.ReplaceCharInline(TEXT('\r'), TEXT(' '), ESearchCase::CaseSensitive);
		Out.ReplaceCharInline(TEXT('\n'), TEXT(' '), ESearchCase::CaseSensitive);
		Out.TrimStartAndEndInline();
		if (Out.Len() > GitMaxCommitMessageChars)
		{
			Out.LeftInline(GitMaxCommitMessageChars);
			// Never leave the first half of a surrogate pair at the cut.
			const TCHAR Last = Out[Out.Len() - 1];
			if (Last >= TCHAR(0xD800) && Last <= TCHAR(0xDBFF))
			{
				Out.LeftChopInline(1);
			}
		}
		return Out;
	}

	FString GitHubRemoteUrl(const FString& Owner, const FString& Repo)
	{
		return FString(TEXT("https://")) + GitHubHost + TEXT("/") + Owner + TEXT("/") + Repo + TEXT(".git");
	}

	void SplitNameWithOwner(const FString& NameWithOwner, FString& OutOwner, FString& OutRepo)
	{
		// Built in locals first: an output may be the same object as the input.
		FString Owner;
		FString Repo = NameWithOwner;
		int32 SlashAt = INDEX_NONE;
		if (NameWithOwner.FindChar(TEXT('/'), SlashAt) && SlashAt > 0)
		{
			Owner = NameWithOwner.Left(SlashAt);
			Repo = NameWithOwner.Mid(SlashAt + 1);
		}
		OutOwner = MoveTemp(Owner);
		OutRepo = MoveTemp(Repo);
	}

	FString SanitizeRepoName(const FString& Text)
	{
		FString Out = Text.TrimStartAndEnd();
		for (TCHAR& Char : Out)
		{
			const bool bKept = (Char >= 'a' && Char <= 'z') || (Char >= 'A' && Char <= 'Z') || (Char >= '0' && Char <= '9') || Char == '-' || Char == '_' || Char == '.';
			Char = bKept ? Char : TCHAR('-');
		}
		return Out.IsEmpty() ? FString(TEXT("my-unreal-project")) : Out.Left(100);
	}

	TArray<FString> GitExeCandidates(TConstArrayView<FString> PathValues)
	{
		TArray<FString> Out;
		Out.Add(TEXT("C:\\Program Files\\Git\\cmd\\git.exe"));
		Out.Add(TEXT("C:\\Program Files\\Git\\bin\\git.exe"));
		GitCommandsPrivate::AppendPathCandidates(PathValues, TEXT("git.exe"), Out);
		Out.Add(TEXT("git.exe"));
		return Out;
	}

	TArray<FString> GhExeCandidates(TConstArrayView<FString> PathValues, const FString& LocalAppData)
	{
		TArray<FString> Out;
		Out.Add(TEXT("C:\\Program Files\\GitHub CLI\\gh.exe"));
		Out.Add(TEXT("C:\\Program Files (x86)\\GitHub CLI\\gh.exe"));
		GitCommandsPrivate::AppendCandidate(LocalAppData, TEXT("Microsoft\\WinGet\\Links\\gh.exe"), Out);
		GitCommandsPrivate::AppendPathCandidates(PathValues, TEXT("gh.exe"), Out);
		Out.Add(TEXT("gh.exe"));
		return Out;
	}

	FString BuildWindowsCommandLine(TConstArrayView<FString> Args)
	{
		FString Out;
		bool bFirst = true;
		for (const FString& Arg : Args)
		{
			if (!bFirst)
			{
				Out.AppendChar(TEXT(' '));
			}
			bFirst = false;

			if (!GitCommandsPrivate::NeedsQuotes(Arg))
			{
				Out.Append(Arg);
				continue;
			}

			// The rules CommandLineToArgvW and the C runtime undo: backslashes are literal unless a
			// quote follows them, so only the runs before a quote and before the closing quote double.
			Out.AppendChar(TEXT('"'));
			int32 PendingBackslashes = 0;
			for (const TCHAR Ch : Arg)
			{
				if (Ch == TEXT('\\'))
				{
					++PendingBackslashes;
					continue;
				}
				if (Ch == TEXT('"'))
				{
					GitCommandsPrivate::AppendBackslashes(Out, PendingBackslashes * 2 + 1);
				}
				else
				{
					GitCommandsPrivate::AppendBackslashes(Out, PendingBackslashes);
				}
				PendingBackslashes = 0;
				Out.AppendChar(Ch);
			}
			GitCommandsPrivate::AppendBackslashes(Out, PendingBackslashes * 2);
			Out.AppendChar(TEXT('"'));
		}
		return Out;
	}

	namespace GitArgs
	{
		TArray<FString> CurrentBranch()
		{
			return { TEXT("rev-parse"), TEXT("--abbrev-ref"), TEXT("HEAD") };
		}

		TArray<FString> RemoteGetUrl()
		{
			return { TEXT("remote"), TEXT("get-url"), TEXT("origin") };
		}

		TArray<FString> RemoteSetUrl(const FString& Url)
		{
			if (GitCommandsPrivate::IsEmptyOrOption(Url))
			{
				return {};
			}
			return { TEXT("remote"), TEXT("set-url"), TEXT("origin"), Url };
		}

		TArray<FString> RemoteAdd(const FString& Url)
		{
			if (GitCommandsPrivate::IsEmptyOrOption(Url))
			{
				return {};
			}
			return { TEXT("remote"), TEXT("add"), TEXT("origin"), Url };
		}

		TArray<FString> RecentLog()
		{
			return { TEXT("log"), FString::Printf(TEXT("-%d"), GitRecentCommitCount), TEXT("--pretty=format:%h  %ad  %s"), TEXT("--date=short") };
		}

		TArray<FString> Init(const FString& Branch)
		{
			FString B;
			if (!GitCommandsPrivate::EffectiveBranch(Branch, B))
			{
				return {};
			}
			return { TEXT("init"), TEXT("-b"), B };
		}

		TArray<FString> InitLegacy()
		{
			return { TEXT("init") };
		}

		TArray<FString> SymbolicRefHead(const FString& Branch)
		{
			FString B;
			if (!GitCommandsPrivate::EffectiveBranch(Branch, B))
			{
				return {};
			}
			return { TEXT("symbolic-ref"), TEXT("HEAD"), TEXT("refs/heads/") + B };
		}

		TArray<FString> AddAll()
		{
			return { TEXT("add"), TEXT("-A") };
		}

		TArray<FString> Commit(const FString& Message)
		{
			return { TEXT("commit"), TEXT("-m"), NormalizeCommitMessage(Message) };
		}

		TArray<FString> FetchOrigin()
		{
			return { TEXT("fetch"), TEXT("origin") };
		}

		TArray<FString> VerifyHead()
		{
			return { TEXT("rev-parse"), TEXT("--verify"), TEXT("HEAD") };
		}

		TArray<FString> VerifyRemoteBranch(const FString& Branch)
		{
			FString B;
			if (!GitCommandsPrivate::EffectiveBranch(Branch, B))
			{
				return {};
			}
			return { TEXT("rev-parse"), TEXT("--verify"), TEXT("origin/") + B };
		}

		TArray<FString> RemoteIsAncestorOfHead(const FString& Branch)
		{
			FString B;
			if (!GitCommandsPrivate::EffectiveBranch(Branch, B))
			{
				return {};
			}
			return { TEXT("merge-base"), TEXT("--is-ancestor"), TEXT("origin/") + B, TEXT("HEAD") };
		}

		TArray<FString> HeadIsAncestorOfRemote(const FString& Branch)
		{
			FString B;
			if (!GitCommandsPrivate::EffectiveBranch(Branch, B))
			{
				return {};
			}
			return { TEXT("merge-base"), TEXT("--is-ancestor"), TEXT("HEAD"), TEXT("origin/") + B };
		}

		TArray<FString> AheadBehind(const FString& Branch)
		{
			FString B;
			if (!GitCommandsPrivate::EffectiveBranch(Branch, B))
			{
				return {};
			}
			return { TEXT("rev-list"), TEXT("--left-right"), TEXT("--count"), TEXT("HEAD...origin/") + B };
		}

		TArray<FString> Push(const FString& Branch)
		{
			FString B;
			if (!GitCommandsPrivate::EffectiveBranch(Branch, B))
			{
				return {};
			}
			return { TEXT("push"), TEXT("-u"), TEXT("origin"), B };
		}

		TArray<FString> LfsVersion()
		{
			return { TEXT("lfs"), TEXT("version") };
		}

		TArray<FString> LfsInstallLocal()
		{
			return { TEXT("lfs"), TEXT("install"), TEXT("--local") };
		}

		TArray<FString> ListFiles()
		{
			return { TEXT("ls-files"), TEXT("-z") };
		}
	}

	namespace GhArgs
	{
		TArray<FString> Version()
		{
			return { TEXT("--version") };
		}

		TArray<FString> ApiUserLogin()
		{
			return { TEXT("api"), TEXT("user"), TEXT("--jq"), TEXT(".login") };
		}

		TArray<FString> AuthStatus()
		{
			return { TEXT("auth"), TEXT("status") };
		}

		TArray<FString> AuthLoginWeb()
		{
			return { TEXT("auth"), TEXT("login"), TEXT("--hostname"), GitHubHost, TEXT("--git-protocol"), TEXT("https"), TEXT("--web") };
		}

		TArray<FString> AuthSwitch(const FString& User)
		{
			return { TEXT("auth"), TEXT("switch"), TEXT("--hostname"), GitHubHost, TEXT("--user"), User };
		}

		TArray<FString> AuthSetupGit()
		{
			return { TEXT("auth"), TEXT("setup-git") };
		}

		TArray<FString> AuthLogout(const FString& User)
		{
			TArray<FString> Out = { TEXT("auth"), TEXT("logout"), TEXT("--hostname"), GitHubHost };
			if (!User.IsEmpty())
			{
				Out.Add(TEXT("--user"));
				Out.Add(User);
			}
			return Out;
		}

		TArray<FString> RepoList()
		{
			return { TEXT("repo"), TEXT("list"), TEXT("--limit"), FString::FromInt(GhMaxRepoListCount), TEXT("--json"), TEXT("nameWithOwner,visibility,updatedAt") };
		}

		TArray<FString> RepoCreate(const FString& Owner, const FString& Repo, bool bPrivate, const FString& Description, bool bPush)
		{
			const FString Target = GitCommandsPrivate::IsBlank(Owner) ? Repo : Owner + TEXT("/") + Repo;
			if (Repo.IsEmpty() || GitCommandsPrivate::IsEmptyOrOption(Target))
			{
				return {};
			}
			TArray<FString> Out = { TEXT("repo"), TEXT("create"), Target, TEXT("--source"), TEXT("."), TEXT("--remote"), TEXT("origin"), bPrivate ? TEXT("--private") : TEXT("--public") };
			if (!GitCommandsPrivate::IsBlank(Description))
			{
				Out.Add(TEXT("--description"));
				Out.Add(Description);
			}
			if (bPush)
			{
				Out.Add(TEXT("--push"));
			}
			return Out;
		}
	}
}
