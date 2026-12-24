#pragma once
#include "CoreMinimal.h"

namespace AgenUnLink
{
	inline const TCHAR* const GitHubHost                 = TEXT("github.com");
	inline const TCHAR* const GitDefaultBranch           = TEXT("main");
	inline const TCHAR* const GitCheckpointCommitMessage = TEXT("Manual checkpoint (AgenUnLink)");
	inline const TCHAR* const GitInitialCommitMessage    = TEXT("Initial commit (AgenUnLink)");
	inline const TCHAR* const GitFallbackCommitMessage   = TEXT("AgenUnLink change");
	inline constexpr int32 GitMaxCommitMessageChars = 200;
	inline constexpr int32 GitRecentCommitCount     = 8;
	inline constexpr int32 GhMaxRepoListCount       = 200;

	/** True when Branch is safe to pass to git as a branch name (Behaviour A2). Pure. */
	AGENUNLINKCORE_API bool IsValidBranchName(const FString& Branch);

	/** Text as a repository name: everything GitHub does not take becomes a dash. Pure. */
	AGENUNLINKCORE_API FString SanitizeRepoName(const FString& Text);

	/** The text git receives after `commit -m` (Behaviour A3). Never empty. Pure. */
	AGENUNLINKCORE_API FString NormalizeCommitMessage(const FString& Message);

	/** "https://github.com/<Owner>/<Repo>.git". No validation, no trimming. Pure. */
	AGENUNLINKCORE_API FString GitHubRemoteUrl(const FString& Owner, const FString& Repo);

	/** Splits "owner/repo" at the first '/' (Behaviour A5). Both outputs are always assigned. Pure. */
	AGENUNLINKCORE_API void SplitNameWithOwner(const FString& NameWithOwner, FString& OutOwner, FString& OutRepo);

	/**
	 * Ordered paths to try for git.exe / gh.exe (Behaviour A6). PathValues are PATH texts in search order:
	 * the PATH of the editor process, then the User PATH, then the Machine PATH, each with its %VARS%
	 * already expanded by the caller; a value the caller could not read is passed empty or left out.
	 * LocalAppData is the %LOCALAPPDATA% folder; blank when unknown.
	 * The caller uses the first entry that exists as a file; the last entry is the bare file name and is
	 * used without a check. Never empty. Pure: no file-system, environment or registry access.
	 */
	AGENUNLINKCORE_API TArray<FString> GitExeCandidates(TConstArrayView<FString> PathValues);
	AGENUNLINKCORE_API TArray<FString> GhExeCandidates(TConstArrayView<FString> PathValues, const FString& LocalAppData);

	/**
	 * Joins Args into one Windows command-line string that CommandLineToArgvW (and the C runtime of git
	 * and gh) splits back into exactly Args (Behaviour A7). Empty Args gives an empty string. Pure.
	 */
	AGENUNLINKCORE_API FString BuildWindowsCommandLine(TConstArrayView<FString> Args);

	/**
	 * Arguments for git.exe, without the executable. Each element is one argv entry, unquoted.
	 * An EMPTY array means "do not run": an input failed its guard (Behaviour A1, A2). Pure.
	 */
	namespace GitArgs
	{
		AGENUNLINKCORE_API TArray<FString> CurrentBranch();
		AGENUNLINKCORE_API TArray<FString> RemoteGetUrl();
		AGENUNLINKCORE_API TArray<FString> RemoteSetUrl(const FString& Url);
		AGENUNLINKCORE_API TArray<FString> RemoteAdd(const FString& Url);
		AGENUNLINKCORE_API TArray<FString> RecentLog();
		AGENUNLINKCORE_API TArray<FString> Init(const FString& Branch);
		AGENUNLINKCORE_API TArray<FString> InitLegacy();
		AGENUNLINKCORE_API TArray<FString> SymbolicRefHead(const FString& Branch);
		AGENUNLINKCORE_API TArray<FString> AddAll();
		AGENUNLINKCORE_API TArray<FString> Commit(const FString& Message);
		AGENUNLINKCORE_API TArray<FString> FetchOrigin();
		AGENUNLINKCORE_API TArray<FString> VerifyHead();
		AGENUNLINKCORE_API TArray<FString> VerifyRemoteBranch(const FString& Branch);
		AGENUNLINKCORE_API TArray<FString> RemoteIsAncestorOfHead(const FString& Branch);
		AGENUNLINKCORE_API TArray<FString> HeadIsAncestorOfRemote(const FString& Branch);
		AGENUNLINKCORE_API TArray<FString> AheadBehind(const FString& Branch);
		AGENUNLINKCORE_API TArray<FString> Push(const FString& Branch);
		AGENUNLINKCORE_API TArray<FString> LfsVersion();
		AGENUNLINKCORE_API TArray<FString> LfsInstallLocal();
		AGENUNLINKCORE_API TArray<FString> ListFiles();
	}

	/** Arguments for gh.exe, without the executable. Same conventions as GitArgs. Pure. */
	namespace GhArgs
	{
		AGENUNLINKCORE_API TArray<FString> Version();
		AGENUNLINKCORE_API TArray<FString> ApiUserLogin();
		AGENUNLINKCORE_API TArray<FString> AuthStatus();
		AGENUNLINKCORE_API TArray<FString> AuthLoginWeb();
		AGENUNLINKCORE_API TArray<FString> AuthSwitch(const FString& User);
		AGENUNLINKCORE_API TArray<FString> AuthSetupGit();
		AGENUNLINKCORE_API TArray<FString> AuthLogout(const FString& User = FString());
		AGENUNLINKCORE_API TArray<FString> RepoList();
		AGENUNLINKCORE_API TArray<FString> RepoCreate(const FString& Owner, const FString& Repo, bool bPrivate, const FString& Description, bool bPush);
	}
}
