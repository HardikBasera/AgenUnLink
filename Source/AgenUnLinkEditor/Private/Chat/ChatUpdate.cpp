#include "Chat/ChatUpdate.h"

#include "Cli/CliLauncher.h"
#include "Chat/ChatSession.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "Setup/SetupState.h"
#include "Setup/VersionCheck.h"
#include "Terminal/TerminalSession.h"
#include "UI/SSetupView.h"

namespace AgenUnLink
{
	namespace
	{
		FRecipeEnv ChatUpdateEnv()
		{
			FRecipeEnv Env;
			Env.Root = UserDataRoot();
			Env.UserProfile = FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE"));
			return Env;
		}

		FChatUpdate::FFacts ChatUpdateFacts(EProgram Program)
		{
			const FVersionAnswer Answer = FVersionCheck::Get().For(Program);
			FChatUpdate::FFacts Out;
			Out.Age = Answer.Age;
			Out.Installed = Answer.Installed;
			Out.Latest = Answer.Latest;
			if (Answer.Age == EAge::Slightly || Answer.Age == EAge::Clearly)
			{
				Out.bCanUpdate = !UpdateRecipe(Program, Answer.Exe, ChatUpdateEnv()).Script.IsEmpty();
				Out.Command = ManualUpdateCommand(Program, Answer.Exe);
			}
			return Out;
		}

		FUpdateFlow::FPorts ChatUpdatePorts(EProgram Program)
		{
			const TSharedRef<int32> Ordered = MakeShared<int32>(0);
			const auto Row = [Program] { return FSetupState::Get().Snapshot().Programs.FindRef(Program); };
			FUpdateFlow::FPorts Out;
			Out.TerminalRunsIt = [Program]
			{
				const ETerminalState State = FTerminalSession::Get().State();
				return (State == ETerminalState::Connected || State == ETerminalState::Starting) && FTerminalSession::Get().ProviderId() == ProviderIdOf(Program);
			};
			Out.Install = [Program, Ordered]
			{
				*Ordered = FSetupState::Get().Snapshot().Round;
				FSetupState::Get().Update(Program);
			};
			Out.RunState = [Row, Ordered]
			{
				FSetupState::Get().Watch(SSetupView::PathOverrides());
				// A look that was under way when the update was ordered knows nothing of it.
				if (FSetupState::Get().Snapshot().Round < *Ordered + 2)
				{
					return EInstallState::Running;
				}
				const FSetupRowInputs Now = Row();
				return Now.StartProblem.IsEmpty() ? Now.State : EInstallState::Failed;
			};
			Out.Installed = [Program] { return FVersionCheck::Get().For(Program).Installed; };
			Out.Reason = [Row] { const FSetupRowInputs Now = Row(); return Now.StartProblem.IsEmpty() ? FailureReason(Now.Log) : Now.StartProblem; };
			Out.Now = [] { return FPlatformTime::Seconds(); };
			return Out;
		}
	}

	FChatUpdate& FChatUpdate::Get()
	{
		static FChatUpdate Update(FChatSession::Get(), { &ChatUpdateFacts, &ChatUpdatePorts });
		return Update;
	}

	FChatUpdate::FChatUpdate(FChatSession& InSession, FSources InSources)
		: Session(InSession)
		, Sources(MoveTemp(InSources))
	{
	}

	FChatUpdate::~FChatUpdate()
	{
		FTSTicker::RemoveTicker(TickHandle);
	}

	void FChatUpdate::Shutdown()
	{
		FTSTicker::RemoveTicker(TickHandle);
		TickHandle.Reset();
	}

	EProgram FChatUpdate::Program() const
	{
		for (const EProgram One : AiPrograms())
		{
			if (ProviderIdOf(One) == Session.AiId())
			{
				return One;
			}
		}
		return EProgram::Claude;
	}

	TOptional<FUpdateCard> FChatUpdate::Card() const
	{
		// Never beside an open question of the AI.
		const FString& Phase = Session.Model().Phase;
		if (Phase != TEXT("ready") && Phase != TEXT("working"))
		{
			return {};
		}
		const FFacts Facts = Sources.Facts(Program());
		return BuildUpdateCard(Program(), Facts.Age, Facts.Installed, Facts.Latest, Facts.bCanUpdate, Facts.Command, Session.Prefs().NotNow.FindRef(Session.AiId()), bAsked);
	}

	FChatUpdate::FShown FChatUpdate::Shown() const
	{
		if (Flow.GetStep() != FUpdateFlow::EStep::Idle)
		{
			return { Flow.IsBusy() ? EShow::Busy : EShow::Result, Flow.Text(), FString() };
		}
		const TOptional<FUpdateCard> Now = Card();
		if (!Now.IsSet())
		{
			return {};
		}
		return { Now->Command.IsEmpty() ? EShow::Offer : EShow::Command, Now->Text, Now->Command };
	}

	bool FChatUpdate::HasLabel() const
	{
		const FString& Phase = Session.Model().Phase;
		if (Flow.GetStep() != FUpdateFlow::EStep::Idle || (Phase != TEXT("ready") && !Session.Model().IsBusy()) || Card().IsSet())
		{
			return false;
		}
		const EAge Age = Sources.Facts(Program()).Age;
		return Age == EAge::Slightly || Age == EAge::Clearly;
	}

	void FChatUpdate::Begin()
	{
		if (Flow.IsBusy())
		{
			return;
		}
		const EProgram Which = Program();
		const FString Id = ProviderIdOf(Which);
		FUpdateFlow::FPorts Ports = Sources.Ports(Which);
		Ports.ReplyRunning = [this] { return Session.Model().IsBusy(); };
		Ports.ChatUsesIt = [this, Id] { return Session.AiId() == Id && Session.Model().Phase != TEXT("offline"); };
		Ports.Pause = [this] { Session.Send(TEXT("pause")); };
		Ports.Restart = [this] { Session.Retry(); };
		bAsked = false;
		Flow.Begin(MoveTemp(Ports), Session.AiName(), Sources.Facts(Which).Installed);
		if (Flow.IsBusy() && !TickHandle.IsValid())
		{
			TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
			{
				Flow.Tick();
				if (Flow.IsBusy())
				{
					return true;
				}
				TickHandle.Reset();
				return false;
			}), 0.25f);
		}
	}

	void FChatUpdate::NotNow()
	{
		if (const TOptional<FUpdateCard> Now = Card())
		{
			Session.SetNotNow(Now->Version);
		}
		bAsked = false;
	}

	void FChatUpdate::Close()
	{
		if (!Flow.IsBusy())
		{
			Flow = FUpdateFlow();
		}
	}
}
