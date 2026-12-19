#include "Terminal/TerminalSession.h"
#include "AgenUnLinkLog.h"
#include "AgenUnLinkPaths.h"
#include "AgenUnLinkSettings.h"
#include "Async/Async.h"
#include "Bridge/BridgeServer.h"
#include "Bridge/McpClientConfig.h"
#include "Cli/CliLauncher.h"
#include "HAL/FileManager.h"
#include "History/SessionLog.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Misc/Paths.h"
#include "Process/ChildProcess.h"
#include "Terminal/PtyHost.h"

namespace AgenUnLink
{
	namespace
	{
		FTerminalLaunchRequest TermSessionMakeRequest(const TArray<FString>& ExtraArgs, const FScreenBuffer& Screen)
		{
			const UAgenUnLinkSettings& Settings = *UAgenUnLinkSettings::Get();
			FTerminalLaunchRequest Request;
			Request.ProviderId = CliProviderOrDefault(Settings.CliProviderId).Id;
			Request.PathOverride = Settings.PathOverrideOf(Request.ProviderId);
			Request.PtyHostDir = PluginDir() / TEXT("Node/pty-host");
			Request.McpServerJs = Settings.McpServerPathOverride.IsEmpty() ? DefaultMcpServerJs() : Settings.McpServerPathOverride;
			Request.ProjectRoot = ProjectRoot();
			Request.DataDir = ProjectDataDir();
			Request.BridgePort = FAgenBridgeServer::Get().Port();
			Request.BridgeToken = FAgenBridgeServer::Get().Token();
			Request.Facts.EngineVersion = FEngineVersion::Current().ToString(EVersionComponent::Patch);
			Request.Facts.ProjectName = FApp::GetProjectName();
			Request.ExtraArgs = ExtraArgs;
			Request.Cols = Screen.Cols();
			Request.Rows = Screen.Rows();
			return Request;
		}
	}

	TArray<FPrereqIssue> ProbePrerequisites(const FTerminalLaunchRequest& Request, FString& OutNodeExe, FString& OutCliExe)
	{
		const FCliProviderInfo& Provider = CliProviderOrDefault(Request.ProviderId);
		FPrereqInputs Inputs;
		OutNodeExe = ResolveNodeExe();
		Inputs.bNodeFound = !OutNodeExe.IsEmpty();
		if (Inputs.bNodeFound)
		{
			FChildProcessSpec Spec;
			Spec.Exe = OutNodeExe;
			Spec.Args = { TEXT("--version") };
			FString Error;
			const TSharedPtr<FChildProcess> Process = FChildProcess::Start(Spec, Error);
			if (Process.IsValid() && Process->WaitForExit(10000).IsSet())
			{
				Inputs.NodeVersionOutput = Process->Output();
			}
		}
		Inputs.bPtyHostEntryExists = FPaths::FileExists(Request.PtyHostDir / TEXT("index.js"));
		Inputs.bNodePtyInstalled = FPaths::FileExists(Request.PtyHostDir / TEXT("node_modules/node-pty/package.json"));
		Inputs.bMcpServerBuilt = FPaths::FileExists(Request.McpServerJs);
		OutCliExe = ResolveCliExe(Provider.Id, Request.PathOverride, Inputs.CliNotFoundMessage);
		Inputs.bCliFound = !OutCliExe.IsEmpty();
		Inputs.CliDisplayName = Provider.DisplayName;
		return CheckPrerequisites(Inputs);
	}

	FTerminalLaunchResult LaunchTerminal(const FTerminalLaunchRequest& Request)
	{
		FTerminalLaunchResult Result;
		FPtyHostSpec Spec;
		Result.Issues = ProbePrerequisites(Request, Spec.NodeExe, Spec.Exe);
		if (Result.Issues.Num() > 0)
		{
			Result.Error = Result.Issues[0].Message;
			return Result;
		}

		FString FilesError;
		if (!EnsureProjectMemoryFiles(Request.ProjectRoot, Request.Facts, FilesError))
		{
			UE_LOG(LogAgenUnLink, Warning, TEXT("Project memory files: %s"), *FilesError);
		}

		FMcpLaunchInfo Info;
		Info.McpServerJs = Request.McpServerJs;
		Info.NodeExe = Spec.NodeExe;
		Info.Port = Request.BridgePort;
		Info.Token = Request.BridgeToken;
		Info.ProjectRoot = Request.ProjectRoot;
		if (Request.BridgePort == 0)
		{
			Result.McpProblem = TEXT("the editor bridge is not running; see Settings, Bridge server");
		}
		else
		{
			const bool bPrompt = Request.ProviderId == TEXT("claude") && CliHelpMentions(Spec.Exe, TEXT("--append-system-prompt"));
			Spec.Args = WireCli(Request.ProviderId, Info, SessionFilesDir(), AntigravityConfigPath(), bPrompt, Result.McpProblem);
		}
		if (!Result.McpProblem.IsEmpty())
		{
			UE_LOG(LogAgenUnLink, Warning, TEXT("The CLI starts without the agen_* tools: %s."), *Result.McpProblem);
		}

		Spec.Args.Append(Request.ExtraArgs);
		Spec.HostJs = Request.PtyHostDir / TEXT("index.js");
		Spec.WorkingDir = Request.ProjectRoot;
		Spec.Cols = Request.Cols;
		Spec.Rows = Request.Rows;
		Result.Host = FPtyHost::Start(Spec, Result.Error);
		if (Result.Host.IsValid())
		{
			AppendSessionStart(Request.DataDir, Request.ProviderId, FDateTime::UtcNow());
		}
		return Result;
	}

	FTerminalSession& FTerminalSession::Get()
	{
		static FTerminalSession Session(&LaunchTerminal);
		return Session;
	}

	FTerminalSession::FTerminalSession(FLaunch InLaunch)
		: Launch(MoveTemp(InLaunch))
	{
		ResetScreen(100, 30);
	}

	FTerminalSession::~FTerminalSession()
	{
		FTSTicker::RemoveTicker(TickHandle);
	}

	void FTerminalSession::ResetScreen(int32 Cols, int32 Rows)
	{
		Parser.Reset();   // it refers to the buffer
		Buffer = MakeUnique<FScreenBuffer>(Cols, Rows);
		Parser = MakeUnique<FVtParser>(*Buffer);
		Parser->OnReply = [this](TConstArrayView<uint8> Bytes) { Client.SendInput(Bytes); };
	}

	void FTerminalSession::SetState(ETerminalState NewState)
	{
		CurrentState = NewState;
		OnChanged.Broadcast();
	}

	void FTerminalSession::Start(TArray<FString> ExtraArgs)
	{
		if (CurrentState == ETerminalState::Starting || CurrentState == ETerminalState::Connected)
		{
			return;
		}
		Client.Disconnect();
		Host.Reset();
		LastError.Reset();
		LastMcpProblem.Reset();
		LastIssues.Reset();
		ResetScreen(Buffer->Cols(), Buffer->Rows());

		const FTerminalLaunchRequest Request = TermSessionMakeRequest(ExtraArgs, *Buffer);
		CurrentProviderId = Request.ProviderId;
		FPending& Launching = Pending.AddDefaulted_GetRef();
		Launching.Result = Async(EAsyncExecution::Thread, [Run = Launch, Request] { return Run(Request); });
		if (!TickHandle.IsValid())
		{
			TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
			{
				Tick();
				return true;
			}));
		}
		SetState(ETerminalState::Starting);
	}

	void FTerminalSession::Stop()
	{
		for (FPending& Launching : Pending)
		{
			Launching.bAbandoned = true;
		}
		Client.Disconnect();
		Host.Reset();
		SetState(ETerminalState::Idle);
	}

	void FTerminalSession::Restart()
	{
		Stop();
		Start();
	}

	void FTerminalSession::Shutdown()
	{
		Stop();
		for (FPending& Launching : Pending)
		{
			Launching.Result.Wait();
		}
		Pending.Reset();   // ends the hosts that came too late
		FTSTicker::RemoveTicker(TickHandle);
		TickHandle.Reset();
	}

	void FTerminalSession::Tick()
	{
		for (int32 Index = Pending.Num() - 1; Index >= 0; --Index)
		{
			if (!Pending[Index].Result.IsReady())
			{
				continue;
			}
			FTerminalLaunchResult Result = Pending[Index].Result.Consume();
			const bool bAbandoned = Pending[Index].bAbandoned;
			Pending.RemoveAt(Index);
			if (bAbandoned)
			{
				continue;
			}
			LastError = Result.Error;
			LastMcpProblem = Result.McpProblem;
			LastIssues = MoveTemp(Result.Issues);
			Host = MoveTemp(Result.Host);
			if (Host.IsValid())
			{
				Client.Connect(Host->Port(), Host->Token());
			}
			else
			{
				SetState(ETerminalState::Failed);
			}
		}

		bool bScreenChanged = false;
		FTermEvent Event;
		// A flood of output is spread over frames.
		for (int32 Budget = 1024 * 1024; Budget > 0 && Client.Poll(Event); Budget -= Event.Bytes.Num() + 1)
		{
			switch (Event.Type)
			{
			case ETermEvent::Connected:
				// The view may have changed its size since the launch.
				Client.SendResize(Buffer->Cols(), Buffer->Rows());
				SetState(ETerminalState::Connected);
				break;
			case ETermEvent::Output:
				Parser->Feed(Event.Bytes);
				bScreenChanged = true;
				break;
			case ETermEvent::Exit:
				LastExitCode = Event.ExitCode;
				SetState(ETerminalState::Exited);
				break;
			case ETermEvent::Disconnected:
				if (CurrentState != ETerminalState::Exited)
				{
					SetState(ETerminalState::Disconnected);
				}
				break;
			}
		}
		if (bScreenChanged)
		{
			OnChanged.Broadcast();
		}
	}

	FString FTerminalSession::StatusText() const
	{
		switch (CurrentState)
		{
		case ETerminalState::Starting: return TEXT("starting...");
		case ETerminalState::Connected: return TEXT("connected");
		case ETerminalState::Exited: return FString::Printf(TEXT("exited (%d)"), LastExitCode);
		case ETerminalState::Disconnected: return TEXT("disconnected");
		case ETerminalState::Failed: return TEXT("failed");
		default: return TEXT("idle");
		}
	}

	void FTerminalSession::SendBytes(TConstArrayView<uint8> Bytes)
	{
		if (CurrentState == ETerminalState::Connected)
		{
			Client.SendInput(Bytes);
		}
	}

	void FTerminalSession::Resize(int32 Cols, int32 Rows)
	{
		if (Cols == Buffer->Cols() && Rows == Buffer->Rows())
		{
			return;
		}
		Buffer->Resize(Cols, Rows);
		if (CurrentState == ETerminalState::Connected)
		{
			Client.SendResize(Buffer->Cols(), Buffer->Rows());
		}
	}
}
