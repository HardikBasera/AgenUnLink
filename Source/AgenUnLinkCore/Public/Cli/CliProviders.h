#pragma once
#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** Static facts about one CLI the terminal can launch. */
	struct FCliProviderInfo
	{
		FString Id;               // stable; stored in settings and in sessions.jsonl - never rename
		FString DisplayName;      // provider dropdown, History badge
		FString SettingsHeading;  // Settings section heading
		FString ExeFileName;      // Browse dialog title and PATH scan
		FString AutoDetectHint;   // Settings label: where auto-detection looks
		FString ResumeHint;       // History: how to reopen a session by hand
		FColor AccentColor = FColor(255, 255, 255);   // History badge and card accent, alpha 255
		FString NotFoundMessage;  // shown when no executable candidate exists
	};

	/** The three providers in dropdown order: claude, antigravity, codex. The view stays valid for the life of the process. */
	AGENUNLINKCORE_API TConstArrayView<FCliProviderInfo> CliProviders();

	/** The provider with exactly this id (case-sensitive), or nullptr for an unknown or empty id. Points into CliProviders(). */
	AGENUNLINKCORE_API const FCliProviderInfo* FindCliProvider(const FString& Id);

	/** FindCliProvider(Id), or the first provider (claude) when the id is unknown: a stale stored id never breaks a launch. */
	AGENUNLINKCORE_API const FCliProviderInfo& CliProviderOrDefault(const FString& Id);

	/** Machine facts the caller has read. Empty members mean "not available". */
	struct FCliEnv
	{
		FString UserProfile;        // %USERPROFILE%
		FString AppData;            // %APPDATA%
		FString LocalAppData;       // %LOCALAPPDATA%
		FString ProgramFiles;       // %ProgramFiles%
		TArray<FString> PathDirs;   // %PATH% split on ';', in order
		FString Override;           // the provider's path override from Settings; empty = auto-detect
	};

	/** One place to look for a CLI executable. Either Path is set (probe that file) or Directory and Pattern are set (scan). */
	struct FCliExeCandidate
	{
		FString Path;        // literal candidate: the file to probe. Empty for a wildcard candidate.
		FString Directory;   // wildcard candidate: the directory Pattern is relative to. Empty for a literal candidate.
		FString Pattern;     // wildcard candidate: '\'-separated relative path; '*' matches any run of characters inside one segment.
		bool IsWildcard() const { return !Pattern.IsEmpty(); }
	};

	/**
	 * Where to look for the provider's executable, in detection order; the first candidate that exists wins. Empty for an
	 * unknown ProviderId. Does not touch the file system. Pure, any thread, never fails.
	 */
	AGENUNLINKCORE_API TArray<FCliExeCandidate> CliExeCandidates(const FString& ProviderId, const FCliEnv& Env);

	/** <dir>\codex.cmd for every usable Env.PathDirs entry, in order: the npm shim that cannot be launched by pty-host. */
	AGENUNLINKCORE_API TArray<FString> CodexShimCandidates(const FCliEnv& Env);

	/** Message for "a codex.cmd shim exists at ShimPath but no codex.exe was found". */
	AGENUNLINKCORE_API FString CodexShimFoundMessage(const FString& ShimPath);

	/**
	 * Extra argv that reopens a past session. claude: --resume <id>; codex: resume <id>; antigravity: --continue.
	 * Empty for an unknown provider, and for claude/codex when SessionId is empty or not a safe id.
	 */
	AGENUNLINKCORE_API TArray<FString> CliResumeArgs(const FString& ProviderId, const FString& SessionId);
}
