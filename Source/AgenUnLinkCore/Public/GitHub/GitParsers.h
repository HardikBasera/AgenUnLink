#pragma once
#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** What one finished git or gh process produced. Filled by the runner (a later task). Plain data. */
	struct AGENUNLINKCORE_API FGitRunResult
	{
		bool bOk = false;		// the process started and its exit code was 0
		int32 ExitCode = 0;		// -1 when the process could not be started
		FString StdOut;			// decoded UTF-8, unmodified
		FString StdErr;			// decoded UTF-8, unmodified

		/** The text to show for this result (Behaviour B1). */
		FString Message() const;

		/** The result for a process that could not be started (Behaviour B1). */
		static FGitRunResult StartFailed(const FString& Reason, const FString& File);
	};

	// ---- repository state (Behaviour B2) ----
	AGENUNLINKCORE_API FString ParseGitBranch(const FGitRunResult& RevParse);
	AGENUNLINKCORE_API FString ParseGitRemoteUrl(const FGitRunResult& RemoteGetUrl);
	/** At most GitRecentCommitCount display lines "hash  date  subject". */
	AGENUNLINKCORE_API TArray<FString> ParseGitRecentCommits(const FGitRunResult& Log);

	struct FGitRepoState
	{
		bool bIsRepo = false;
		FString Branch;
		FString RemoteUrl;
		TArray<FString> RecentCommits;
	};
	/** bGitDirExists: "<project root>/.git" is a directory (checked by the caller). */
	AGENUNLINKCORE_API FGitRepoState MakeGitRepoState(bool bGitDirExists, const FGitRunResult& RevParse, const FGitRunResult& RemoteGetUrl, const FGitRunResult& Log);

	/** True when a failed `git commit` only means there was nothing to commit (Behaviour B3). */
	AGENUNLINKCORE_API bool LooksLikeNothingToCommit(const FGitRunResult& Commit);

	// ---- gh accounts (Behaviour B4) ----
	AGENUNLINKCORE_API FString ParseGhLogin(const FGitRunResult& ApiUser);
	AGENUNLINKCORE_API TArray<FString> ParseGhAccounts(const FGitRunResult& AuthStatus);

	struct FGhAccountState
	{
		bool bGhInstalled = false;
		FString ActiveLogin;		// empty = not signed in
		TArray<FString> Accounts;	// order of first appearance, no duplicates
		int32 ActiveIndex = 0;		// index of ActiveLogin in Accounts, 0 when absent
		bool IsSignedIn() const { return bGhInstalled && !ActiveLogin.IsEmpty(); }
	};
	AGENUNLINKCORE_API FGhAccountState MakeGhAccountState(const FGitRunResult& Version, const FGitRunResult& ApiUser, const FGitRunResult& AuthStatus);

	// ---- repository list (Behaviour B5) ----
	struct AGENUNLINKCORE_API FGitHubRepo
	{
		FString NameWithOwner;	// "owner/name", never empty in a parsed list
		FString Visibility;		// as gh prints it, e.g. "PRIVATE"; may be empty
		FString UpdatedAt;		// ISO 8601 text as gh prints it; may be empty
		/** "<NameWithOwner>  (<Visibility lower-cased>)" - two spaces before the bracket. */
		FString DisplayLabel() const;
	};
	/** The JSON text of `gh repo list --json ...`. At most GhMaxRepoListCount entries. Never fails: bad input gives an empty array. */
	AGENUNLINKCORE_API TArray<FGitHubRepo> ParseGhRepoList(const FString& Json);
	/** The result of GhArgs::RepoList: empty when the run failed, else the text overload on StdOut. */
	AGENUNLINKCORE_API TArray<FGitHubRepo> ParseGhRepoList(const FGitRunResult& RepoList);

	// ---- device flow (Behaviour B6) ----
	inline const TCHAR* const GitHubDeviceLoginUrl = TEXT("https://github.com/login/device");

	/** Finds the one-time code and the verification URL in the lines gh writes to stderr. Not thread-safe. */
	class AGENUNLINKCORE_API FGhDeviceFlowParser
	{
	public:
		/** Feed one complete line, without its line terminator. True only on the call that finds the code for the first time. */
		bool PushLine(const FString& Line);
		bool HasCode() const { return !CodeValue.IsEmpty(); }
		/** "" until found, then e.g. "ABCD-1234"; never changes afterwards. */
		const FString& Code() const { return CodeValue; }
		/** The first accepted URL seen so far, else GitHubDeviceLoginUrl. */
		FString Url() const;

	private:
		FString CodeValue;
		FString UrlValue;
	};

	// ---- history relationship (Behaviour B7) ----
	enum class EGitLinkOutcome : uint8 { LinkedClean, LinkedRemoteAhead, LinkedLocalAhead, LinkedDiverged, Failed };

	AGENUNLINKCORE_API EGitLinkOutcome ClassifyHistoryFromAncestry(bool bLocalHasHead, bool bRemoteHasBranch, bool bRemoteIsAncestorOfHead, bool bHeadIsAncestorOfRemote);
	/** Parses the output of GitArgs::AheadBehind. On false the outputs are untouched. */
	AGENUNLINKCORE_API bool ParseAheadBehind(const FString& StdOut, int32& OutAhead, int32& OutBehind);
	AGENUNLINKCORE_API EGitLinkOutcome ClassifyHistoryFromCounts(bool bLocalHasHead, bool bRemoteHasBranch, int32 Ahead, int32 Behind);
	AGENUNLINKCORE_API FString LinkOutcomeMessage(EGitLinkOutcome Outcome);

	// ---- Git LFS detection (Behaviour B8) ----
	/** True when the result of GitArgs::LfsVersion shows Git LFS is installed; OutVersion is e.g. "3.4.0", and is emptied on false. */
	AGENUNLINKCORE_API bool ParseLfsVersion(const FGitRunResult& LfsVersion, FString& OutVersion);
}
