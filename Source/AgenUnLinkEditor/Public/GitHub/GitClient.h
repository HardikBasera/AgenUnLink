#pragma once

#include "CoreMinimal.h"
#include "GitHub/GitParsers.h"
#include "GitHub/LfsRules.h"
#include <atomic>

namespace AgenUnLink
{
	/** Runs git and the GitHub CLI for one project folder. Every call waits for the programs, so not for the game thread. */
	class AGENUNLINKEDITOR_API FGitClient
	{
	public:
		explicit FGitClient(const FString& InRoot);

		/** OutRaw gets the bytes of the standard output as they came. */
		FGitRunResult Git(const TArray<FString>& Args, TArray<uint8>* OutRaw = nullptr) const { return Run(GitExe, Args, OutRaw); }
		FGitRunResult Gh(const TArray<FString>& Args) const { return Run(GhExe, Args, nullptr); }

		bool IsRepo() const;
		FGitRepoState RepoState() const;
		FGhAccountState AccountState() const;

		/** A new repository with a .gitignore for Unreal, Git LFS when wanted, and a first commit of everything. */
		FGitRunResult Init(const FString& Branch, bool bLfs);
		/** Commits every change. No change is a success too. */
		FGitRunResult Commit(const FString& Message);
		/** Makes the GitHub repository the origin and compares the histories. Merges nothing. OutMessage is for the user. */
		EGitLinkOutcome Link(const FString& NameWithOwner, const FString& Branch, FString& OutMessage);
		FGitRunResult Push(const FString& Owner, const FString& Repo, const FString& Branch);

		bool HasLfs() const;
		/** Whether the project sends its assets to LFS. */
		bool UsesLfs() const;
		/** Switches LFS on for this repository and adds the missing patterns to .gitattributes. */
		FGitRunResult SetUpLfs();
		/** The files in git that GitHub would refuse. */
		TArray<FLfsFileEntry> LargeFiles() const;

		/** Signs in through the browser. OnCode gets the one-time code and the page to type it into, once. */
		FGitRunResult SignIn(TFunctionRef<void(const FString& Code, const FString& Url)> OnCode);

		/** Ends what is running now, and everything after it at once. From any thread. */
		std::atomic<bool> bCancel = false;

		// Changed by tests only.
		FString GitExe;
		FString GhExe;

	private:
		FGitRunResult Run(const FString& Exe, const TArray<FString>& Args, TArray<uint8>* OutRaw) const;
		bool AddIgnoreRules(FString& OutError) const;
		FGitRunResult SetRemote(const FString& Owner, const FString& Repo);

		FString Root;
	};
}
