#include "GitHub/GitHubModel.h"
#include "AgenUnLinkPaths.h"
#include "AgenUnLinkSettings.h"
#include "Async/Async.h"
#include "GitHub/GitCommands.h"

namespace AgenUnLink
{
	FGitHubModel::FGitHubModel(const FString& InRoot)
	{
		MakeClient = [InRoot] { return MakeShared<FGitClient>(InRoot); };
		OnLinked = [](const FString& Owner, const FString& Repo)
		{
			UAgenUnLinkSettings* Settings = UAgenUnLinkSettings::Get();
			Settings->GitHubOwner = Owner;
			Settings->GitHubRepo = Repo;
			Settings->SaveConfig();
		};
	}

	FGitHubModel::~FGitHubModel()
	{
		Shutdown();
	}

	FGitHubModel& FGitHubModel::Get()
	{
		static FGitHubModel Instance(ProjectRoot());
		return Instance;
	}

	bool FGitHubModel::Run(const FString& Doing, TFunction<void(FGitClient&, FOutcome&)> Work)
	{
		if (Job.IsValid())
		{
			return false;
		}
		if (!Doing.IsEmpty())
		{
			Status = Doing;
		}
		// A new one each time: programs that were installed meanwhile are found.
		Client = MakeClient();
		Job = Async(EAsyncExecution::Thread, [Client = Client.ToSharedRef(), Work = MoveTemp(Work)]
		{
			FOutcome Out;
			Work(*Client, Out);
			Out.Account = Client->AccountState();
			Out.State = Client->RepoState();
			Out.bLfsInstalled = Client->HasLfs();
			Out.bUsesLfs = Client->UsesLfs();
			return Out;
		});
		return true;
	}

	bool FGitHubModel::Tick()
	{
		bool bNews = false;
		{
			FScopeLock Guard(&CodeLock);
			if (!NewCode.Key.IsEmpty())
			{
				Code = NewCode.Key;
				CodeUrl = NewCode.Value;
				NewCode = {};
				bNews = true;
			}
		}
		if (!Job.IsValid() || !Job.IsReady())
		{
			return bNews;
		}
		FOutcome Out = Job.Consume();
		const bool bCancelled = Client->bCancel;
		Client.Reset();
		bSigningIn = false;
		Code.Reset();
		if (bCancelled)
		{
			// Its answers about the state are worth nothing.
			Status = TEXT("Cancelled.");
			Refresh();
			return true;
		}
		bLoaded = true;
		Account = MoveTemp(Out.Account);
		Repo = MoveTemp(Out.State);
		bLfsInstalled = Out.bLfsInstalled;
		bUsesLfs = Out.bUsesLfs;
		if (!Account.IsSignedIn())
		{
			Repos.Reset();
		}
		else if (Out.Repos.IsSet())
		{
			Repos = MoveTemp(Out.Repos);
		}
		if (!Out.Status.IsEmpty())
		{
			Status = Out.Status;
		}
		if (!Out.Repo.IsEmpty())
		{
			OnLinked(Out.Owner, Out.Repo);
		}
		TooLarge = MoveTemp(Out.TooLarge);
		Anyway = MoveTemp(Out.Anyway);
		return true;
	}

	void FGitHubModel::Refresh()
	{
		Run(FString(), [](FGitClient&, FOutcome&) {});
	}

	void FGitHubModel::SignIn()
	{
		bSigningIn = Run(TEXT("Starting GitHub sign-in\u2026"), [this](FGitClient& Git, FOutcome& Out)
		{
			const FGitRunResult Result = Git.SignIn([this](const FString& InCode, const FString& InUrl)
			{
				FScopeLock Guard(&CodeLock);
				NewCode = { InCode, InUrl };
			});
			if (Result.bOk)
			{
				// So that git push uses this account.
				Git.Gh(GhArgs::AuthSetupGit());
			}
			Out.Status = Result.bOk ? FString(TEXT("Signed in to GitHub.")) : TEXT("Sign-in failed: ") + Result.Message();
		}) || bSigningIn;
	}

	void FGitHubModel::SignOut()
	{
		Run(TEXT("Signing out\u2026"), [](FGitClient& Git, FOutcome& Out)
		{
			const FGitRunResult Result = Git.Gh(GhArgs::AuthLogout());
			Out.Status = Result.bOk ? FString(TEXT("Signed out.")) : TEXT("Sign-out failed: ") + Result.Message();
		});
	}

	void FGitHubModel::SwitchAccount(const FString& User)
	{
		Run(FString::Printf(TEXT("Switching to %s\u2026"), *User), [User](FGitClient& Git, FOutcome& Out)
		{
			const FGitRunResult Result = Git.Gh(GhArgs::AuthSwitch(User));
			Git.Gh(GhArgs::AuthSetupGit());
			Out.Repos = TArray<FGitHubRepo>();
			Out.Status = Result.bOk ? TEXT("Now using GitHub account: ") + User : TEXT("Switch failed: ") + Result.Message();
			if (Result.bOk)
			{
				Out.Repos = ParseGhRepoList(Git.Gh(GhArgs::RepoList()));
			}
		});
	}

	void FGitHubModel::LoadRepos()
	{
		Run(TEXT("Loading repositories\u2026"), [](FGitClient& Git, FOutcome& Out)
		{
			const FGitRunResult Result = Git.Gh(GhArgs::RepoList());
			if (!Result.bOk)
			{
				Out.Status = TEXT("Could not load the repositories: ") + Result.Message();
				return;
			}
			Out.Repos = ParseGhRepoList(Result);
			Out.Status = FString::Printf(TEXT("Loaded %d repositories."), Out.Repos->Num());
		});
	}

	void FGitHubModel::Link(const FString& NameWithOwner, const FString& Branch)
	{
		Run(FString::Printf(TEXT("Linking %s\u2026"), *NameWithOwner), [=, bLfs = bWantLfs](FGitClient& Git, FOutcome& Out)
		{
			if (!Git.IsRepo())
			{
				const FGitRunResult Result = Git.Init(Branch, bLfs && Git.HasLfs());
				if (!Result.bOk)
				{
					Out.Status = TEXT("Init failed: ") + Result.Message();
					return;
				}
			}
			if (Git.Link(NameWithOwner, Branch, Out.Status) != EGitLinkOutcome::Failed)
			{
				SplitNameWithOwner(NameWithOwner, Out.Owner, Out.Repo);
			}
		});
	}

	void FGitHubModel::Create(const FString& Owner, const FString& InRepo, bool bPrivate, const FString& Description, bool bPush, const FString& Branch, bool bAnyway)
	{
		Run(TEXT("Creating repo\u2026"), [=, this, bLfs = bWantLfs](FGitClient& Git, FOutcome& Out)
		{
			FGitRunResult Result;
			if (!Git.IsRepo())
			{
				Result = Git.Init(Branch, bLfs && Git.HasLfs());
				if (!Result.bOk)
				{
					Out.Status = TEXT("Init failed: ") + Result.Message();
					return;
				}
			}
			if (bPush && !bAnyway)
			{
				Out.TooLarge = Git.LargeFiles();
				if (!Out.TooLarge.IsEmpty())
				{
					Out.Status = TEXT("Nothing was created: GitHub would refuse some of the files.");
					Out.Anyway = [=, this] { Create(Owner, InRepo, bPrivate, Description, bPush, Branch, true); };
					return;
				}
			}
			Result = Git.Gh(GhArgs::RepoCreate(Owner, InRepo, bPrivate, Description, bPush));
			if (!Result.bOk)
			{
				Out.Status = TEXT("Create failed: ") + Result.Message();
				return;
			}
			Out.Owner = Owner;
			Out.Repo = InRepo;
			Out.Status = FString::Printf(TEXT("Created github.com/%s/%s."), *Owner, *InRepo);
		});
	}

	void FGitHubModel::Init(const FString& Branch)
	{
		Run(TEXT("Setting up git\u2026"), [Branch, bLfs = bWantLfs](FGitClient& Git, FOutcome& Out)
		{
			const FGitRunResult Result = Git.Init(Branch, bLfs && Git.HasLfs());
			Out.Status = (Result.bOk ? TEXT("") : TEXT("Init failed: ")) + Result.Message();
		});
	}

	void FGitHubModel::Commit()
	{
		Run(TEXT("Committing\u2026"), [](FGitClient& Git, FOutcome& Out)
		{
			const FGitRunResult Result = Git.Commit(GitCheckpointCommitMessage);
			Out.Status = (Result.bOk ? TEXT("") : TEXT("Commit failed: ")) + Result.Message();
		});
	}

	void FGitHubModel::Push(const FString& Owner, const FString& InRepo, const FString& Branch, bool bAnyway)
	{
		Run(TEXT("Pushing\u2026"), [=, this](FGitClient& Git, FOutcome& Out)
		{
			if (!bAnyway)
			{
				Out.TooLarge = Git.LargeFiles();
				if (!Out.TooLarge.IsEmpty())
				{
					Out.Status = TEXT("Not pushed: GitHub would refuse some of the files.");
					Out.Anyway = [=, this] { Push(Owner, InRepo, Branch, true); };
					return;
				}
			}
			const FGitRunResult Result = Git.Push(Owner, InRepo, Branch);
			Out.Status = Result.bOk ? FString::Printf(TEXT("Pushed to github.com/%s/%s (%s)."), *Owner, *InRepo, *Branch) : TEXT("Push failed: ") + Result.Message();
		});
	}

	void FGitHubModel::SetUpLfs()
	{
		Run(TEXT("Setting up Git LFS\u2026"), [](FGitClient& Git, FOutcome& Out)
		{
			const FGitRunResult Result = Git.SetUpLfs();
			Out.Status = (Result.bOk ? TEXT("") : TEXT("Git LFS: ")) + Result.Message();
		});
	}

	void FGitHubModel::Cancel()
	{
		if (Client.IsValid())
		{
			Client->bCancel = true;
		}
	}

	void FGitHubModel::Shutdown()
	{
		Cancel();
		if (Job.IsValid())
		{
			// The thread runs this module's code, which may be unloaded next.
			Job.Wait();
			Job = {};
		}
		Client.Reset();
	}
}
