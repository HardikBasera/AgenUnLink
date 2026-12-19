#pragma once
#include "CoreMinimal.h"

namespace AgenLink
{
	inline const TCHAR* const GitHubHost                 = TEXT("github.com");
	inline const TCHAR* const GitDefaultBranch           = TEXT("main");
	inline const TCHAR* const GitCheckpointCommitMessage = TEXT("Manual checkpoint (Agen-Link)");
	inline const TCHAR* const GitInitialCommitMessage    = TEXT("Initial commit (Agen-Link)");
	inline const TCHAR* const GitFallbackCommitMessage   = TEXT("Agen-Link change");
	inline constexpr int32 GitMaxCommitMessageChars = 200;
	inline constexpr int32 GitRecentCommitCount     = 8;
	inline constexpr int32 GhMaxRepoListCount       = 200;

	/** True when Branch is safe to pass to git as a branch name (Behaviour A2). Pure. */
	AGENLINKCORE_API bool IsValidBranchName(const FString& Branch);

	/** The text git receives after `commit -m` (Behaviour A3). Never empty. Pure. */
	AGENLINKCORE_API FString NormalizeCommitMessage(const FString& Message);

	/** "https://github.com/<Owner>/<Repo>.git". No validation, no trimming. Pure. */
	AGENLINKCORE_API FString GitHubRemoteUrl(const FString& Owner, const FString& Repo);

	/** Splits "owner/repo" at the first '/' (Behaviour A5). Both outputs are always assigned. Pure. */
	AGENLINKCORE_API void SplitNameWithOwner(const FString& NameWithOwner, FString& OutOwner, FString& OutRepo);

	/**
	 * Ordered paths to try for git.exe / gh.exe (Behaviour A6). PathValues are PATH texts in search order:
	 * the PATH of the editor process, then the User PATH, then the Machine PATH, each with its %VARS%
	 * already expanded by the caller; a value the caller could not read is passed empty or left out.
	 * LocalAppData is the %LOCALAPPDATA% folder; blank when unknown.
	 * The caller uses the first entry that exists as a file; the last entry is the bare file name and is
	 * used without a check. Never empty. Pure: no file-system, environment or registry access.
	 */
	AGENLINKCORE_API TArray<FString> GitExeCandidates(TConstArrayView<FString> PathValues);
	AGENLINKCORE_API TArray<FString> GhExeCandidates(TConstArrayView<FString> PathValues, const FString& LocalAppData);

	/**
	 * Joins Args into one Windows command-line string that CommandLineToArgvW (and the C runtime of git
	 * and gh) splits back into exactly Args (Behaviour A7). Empty Args gives an empty string. Pure.
	 */
	AGENLINKCORE_API FString BuildWindowsCommandLine(TConstArrayView<FString> Args);

	/**
	 * Arguments for git.exe, without the executable. Each element is one argv entry, unquoted.
	 * An EMPTY array means "do not run": an input failed its guard (Behaviour A1, A2). Pure.
	 */
	namespace GitArgs
	{
		AGENLINKCORE_API TArray<FString> CurrentBranch();
		AGENLINKCORE_API TArray<FString> RemoteGetUrl();
		AGENLINKCORE_API TArray<FString> RemoteSetUrl(const FString& Url);
		AGENLINKCORE_API TArray<FString> RemoteAdd(const FString& Url);
		AGENLINKCORE_API TArray<FString> RecentLog();
		AGENLINKCORE_API TArray<FString> Init(const FString& Branch);
		AGENLINKCORE_API TArray<FString> InitLegacy();
		AGENLINKCORE_API TArray<FString> SymbolicRefHead(const FString& Branch);
		AGENLINKCORE_API TArray<FString> AddAll();
		AGENLINKCORE_API TArray<FString> Commit(const FString& Message);
		AGENLINKCORE_API TArray<FString> FetchOrigin();
		AGENLINKCORE_API TArray<FString> VerifyHead();
		AGENLINKCORE_API TArray<FString> VerifyRemoteBranch(const FString& Branch);
		AGENLINKCORE_API TArray<FString> RemoteIsAncestorOfHead(const FString& Branch);
		AGENLINKCORE_API TArray<FString> HeadIsAncestorOfRemote(const FString& Branch);
		AGENLINKCORE_API TArray<FString> AheadBehind(const FString& Branch);
		AGENLINKCORE_API TArray<FString> Push(const FString& Branch);
		AGENLINKCORE_API TArray<FString> LfsVersion();
		AGENLINKCORE_API TArray<FString> LfsInstallLocal();
		AGENLINKCORE_API TArray<FString> ListFiles();
	}

	/** Arguments for gh.exe, without the executable. Same conventions as GitArgs. Pure. */
	namespace GhArgs
	{
		AGENLINKCORE_API TArray<FString> Version();
		AGENLINKCORE_API TArray<FString> ApiUserLogin();
		AGENLINKCORE_API TArray<FString> AuthStatus();
		AGENLINKCORE_API TArray<FString> AuthLoginWeb();
		AGENLINKCORE_API TArray<FString> AuthSwitch(const FString& User);
		AGENLINKCORE_API TArray<FString> AuthSetupGit();
		AGENLINKCORE_API TArray<FString> AuthLogout(const FString& User = FString());
		AGENLINKCORE_API TArray<FString> RepoList();
		AGENLINKCORE_API TArray<FString> RepoCreate(const FString& Owner, const FString& Repo, bool bPrivate, const FString& Description, bool bPush);
	}
}
