#pragma once

#include "Async/Future.h"
#include "CoreMinimal.h"
#include "GitHub/GitClient.h"

namespace AgenUnLink
{
	/** What the GitHub page shows, and its actions. Each runs on a thread of its own, one at a time; a call while one runs does nothing. Game thread. */
	class AGENUNLINKEDITOR_API FGitHubModel
	{
	public:
		explicit FGitHubModel(const FString& InRoot);
		~FGitHubModel();
		UE_NONCOPYABLE(FGitHubModel);

		static FGitHubModel& Get();

		/** Takes over what has finished. Call it often while the page is shown. True when there is something new to show. */
		bool Tick();

		void Refresh();
		void SignIn();
		void SignOut();
		void SwitchAccount(const FString& User);
		void LoadRepos();
		void Link(const FString& NameWithOwner, const FString& Branch);
		void Create(const FString& Owner, const FString& Repo, bool bPrivate, const FString& Description, bool bPush, const FString& Branch, bool bAnyway = false);
		void Init(const FString& Branch);
		void Commit();
		/** Stops before the push, with TooLarge and Anyway set, when GitHub would refuse a file. */
		void Push(const FString& Owner, const FString& Repo, const FString& Branch, bool bAnyway = false);
		void SetUpLfs();
		/** Gives up what is running. */
		void Cancel();
		/** Gives up what is running and waits for its end. */
		void Shutdown();

		bool IsBusy() const { return Job.IsValid(); }
		bool IsSigningIn() const { return bSigningIn; }

		bool bLoaded = false;                // the members below are known
		FGhAccountState Account;
		FGitRepoState Repo;
		bool bLfsInstalled = false;
		bool bUsesLfs = false;
		TOptional<TArray<FGitHubRepo>> Repos;
		FString Status;
		FString Code;                        // of the sign-in that is going on
		FString CodeUrl;
		TArray<FLfsFileEntry> TooLarge;
		TFunction<void()> Anyway;            // does it in spite of TooLarge
		/** Whether a new repository gets Git LFS, when it is installed. */
		bool bWantLfs = true;

		// Changed by tests only.
		TFunction<TSharedRef<FGitClient>()> MakeClient;
		TFunction<void(const FString& Owner, const FString& Repo)> OnLinked;

	private:
		struct FOutcome
		{
			FString Status;
			TOptional<TArray<FGitHubRepo>> Repos;
			FString Owner, Repo;             // linked now
			TArray<FLfsFileEntry> TooLarge;
			TFunction<void()> Anyway;
			// Looked up after every action.
			FGhAccountState Account;
			FGitRepoState State;
			bool bLfsInstalled = false;
			bool bUsesLfs = false;
		};
		/** Empty Doing leaves the status as it is. */
		bool Run(const FString& Doing, TFunction<void(FGitClient&, FOutcome&)> Work);

		TSharedPtr<FGitClient> Client;
		TFuture<FOutcome> Job;
		bool bSigningIn = false;
		FCriticalSection CodeLock;
		TPair<FString, FString> NewCode;     // from the thread
	};
}
