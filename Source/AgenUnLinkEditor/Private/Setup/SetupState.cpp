#include "Setup/SetupState.h"
#include "Setup/VersionCheck.h"
#include "Bridge/McpClientConfig.h"
#include "Cli/CliLauncher.h"
#include "Cli/Prerequisites.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Terminal/PtyHost.h"

namespace AgenUnLink
{
	bool IsProgramInstalled(EProgram Program, const FString& PathOverride)
	{
		if (Program == EProgram::Node)
		{
			return ParseNodeMajorVersion(FindNode().VersionOutput) >= MinNodeMajorVersion;
		}
		if (Program == EProgram::GitHub)
		{
			return !ResolveGitHubExe().IsEmpty();
		}
		FString Error;
		return !ResolveCliExe(ProviderIdOf(Program), PathOverride, Error).IsEmpty();
	}

	FSetupState::FSetupState(FInstaller& InInstaller, FSources InSources)
		: Installer(InInstaller)
		, Sources(MoveTemp(InSources))
	{
	}

	FSetupState::~FSetupState()
	{
		Shutdown();
	}

	FSetupState& FSetupState::Get()
	{
		static FSetupState State(FInstaller::Get(), {
			&IsProgramInstalled,
			[] { return IsPtyHostComplete(DefaultPtyHostDir()) && FPaths::FileExists(DefaultMcpServerJs()); },
			[](EProgram Program)
			{
				FRecipeEnv Env;
				Env.Root = UserDataRoot();
				Env.UserProfile = FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE"));
				return InstallRecipe(Program, Env).Script;
			},
			[](EProgram Program, FSetupRowInputs& Row)
			{
				const FVersionAnswer Answer = FVersionCheck::Get().For(Program);
				if (Answer.Age == EAge::Slightly || Answer.Age == EAge::Clearly)
				{
					Row.Newer = Answer.Latest.Version.IsEmpty() ? Answer.Latest.Stable : Answer.Latest.Version;
					Row.UpdateCommand = UpdateRecipe(Program, Answer.Exe, FRecipeEnv()).Script.IsEmpty() ? ManualUpdateCommand(Program, Answer.Exe) : FString();
				}
			},
			[](EProgram Program)
			{
				FRecipeEnv Env;
				Env.Root = UserDataRoot();
				Env.UserProfile = FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE"));
				return UpdateRecipe(Program, FVersionCheck::Get().For(Program).Exe, Env).Script;
			} });
		return State;
	}

	void FSetupState::Watch(const TMap<EProgram, FString>& PathOverrides)
	{
		bool bWasAsleep = false;
		{
			FScopeLock Guard(&Lock);
			Overrides = PathOverrides;
			const double Now = FPlatformTime::Seconds();
			bWasAsleep = WatchedUntil < Now;
			WatchedUntil = Now + WatchSeconds;
		}
		EnsureThread();
		if (bWasAsleep)
		{
			Wake->Trigger();
		}
	}

	FSetupSnapshot FSetupState::Snapshot() const
	{
		FScopeLock Guard(&Lock);
		return Latest;
	}

	void FSetupState::Install(EProgram Program)
	{
		Order(Program, EOrder::Install);
	}

	void FSetupState::Update(EProgram Program)
	{
		Order(Program, EOrder::Update);
	}

	void FSetupState::Stop(EProgram Program)
	{
		Order(Program, EOrder::Stop);
	}

	void FSetupState::Order(EProgram Program, EOrder What)
	{
		{
			FScopeLock Guard(&Lock);
			Orders.Emplace(Program, What);
		}
		EnsureThread();
		Wake->Trigger();
	}

	void FSetupState::Look()
	{
		FScopeLock OneAtATime(&LookLock);
		TArray<TPair<EProgram, EOrder>> Todo;
		TMap<EProgram, FString> Paths;
		{
			FScopeLock Guard(&Lock);
			Todo = MoveTemp(Orders);
			Orders.Reset();
			Paths = Overrides;
		}
		for (const TPair<EProgram, EOrder>& Entry : Todo)
		{
			if (Entry.Value != EOrder::Stop)
			{
				const bool bUpdate = Entry.Value == EOrder::Update && Sources.UpdateScript;
				FString Problem;
				Installer.Start(Entry.Key, bUpdate ? Sources.UpdateScript(Entry.Key) : Sources.Script(Entry.Key), Problem);
				if (bUpdate)
				{
					Updates.Add(Entry.Key);
				}
				else
				{
					Updates.Remove(Entry.Key);
				}
				StartProblems.Add(Entry.Key, Problem);
			}
			else
			{
				Installer.Stop(Entry.Key);
			}
		}

		FSetupSnapshot Seen;
		Seen.bHelpers = Sources.Helpers();
		for (const EProgram Program : AllPrograms())
		{
			FSetupRowInputs& Row = Seen.Programs.Add(Program);
			// This order matters, see the class comment.
			Row.State = Installer.State(Program);
			const bool bFound = Sources.Find(Program, Paths.FindRef(Program));
			Row.Found = bFound;
			Row.StartProblem = StartProblems.FindRef(Program);
			Row.Log = Installer.Log(Program, bFound);
			Row.bUpdate = Updates.Contains(Program);
			if (bFound && Sources.Version && AiPrograms().Contains(Program))
			{
				Sources.Version(Program, Row);
			}
			if (Row.State == EInstallState::Running)
			{
				Row.bStopping = Installer.IsStopping(Program);
				Row.StopProblem = Installer.StopProblem(Program);
				Row.Running = Installer.RunningFor(Program);
			}
		}
		FScopeLock Guard(&Lock);
		Seen.Round = Latest.Round + 1;
		Latest = MoveTemp(Seen);
	}

	void FSetupState::EnsureThread()
	{
		FScopeLock Guard(&Lock);
		if (!Thread.IsValid() && !bQuit)
		{
			Thread = MakeUnique<FThread>(TEXT("AgenUnLink.Setup"), [this] { Run(); });
		}
	}

	void FSetupState::Run()
	{
		while (true)
		{
			bool bWanted = false;
			bool bInstalling = false;
			{
				FScopeLock Guard(&Lock);
				if (bQuit)
				{
					return;
				}
				// A run is looked after to its end, also with the list closed: one that takes too long is ended by a look.
				for (const TPair<EProgram, FSetupRowInputs>& Program : Latest.Programs)
				{
					bInstalling |= Program.Value.State == EInstallState::Running;
				}
				bWanted = bInstalling || Orders.Num() > 0 || FPlatformTime::Seconds() < WatchedUntil;
			}
			if (bWanted)
			{
				Look();
				Wake->Wait(FTimespan::FromSeconds(bInstalling ? FMath::Min(RoundSeconds, 1.0) : RoundSeconds));
			}
			else
			{
				Wake->Wait();
			}
		}
	}

	void FSetupState::Shutdown()
	{
		TUniquePtr<FThread> Ending;
		{
			FScopeLock Guard(&Lock);
			bQuit = true;
			Ending = MoveTemp(Thread);
		}
		if (Ending.IsValid())
		{
			Wake->Trigger();
			Ending->Join();
		}
	}
}
