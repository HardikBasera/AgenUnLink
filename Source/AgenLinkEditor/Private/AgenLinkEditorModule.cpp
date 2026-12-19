#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "AgenLinkLog.h"
#include "AgenLinkPaths.h"
#include "AgenLinkRuntimeGuard.h"
#include "AgenLinkSettings.h"
#include "Bridge/BridgePort.h"
#include "Bridge/BridgeServer.h"
#include "Bridge/CompileWatcher.h"
#include "Bridge/LogCapture.h"
#include "Ops/OpsCommon.h"
#include "Bridge/GameThreadQueue.h"
#include "Bridge/McpClientConfig.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Containers/Ticker.h"
#include "Cli/CliLauncher.h"
#include "Terminal/TerminalSession.h"
#include "UI/SAgenLinkWindow.h"

namespace
{
	/** The client config of the running bridge. False, with an error in the log, when the bridge is not listening. */
	bool AgenMakeRunningMcpConfig(FString& OutJson)
	{
		const FAgenBridgeServer& Server = FAgenBridgeServer::Get();
		if (!Server.IsListening())
		{
			UE_LOG(LogAgenLink, Error, TEXT("The bridge is not listening, so there is no MCP config."));
			return false;
		}
		OutJson = AgenLink::BuildMcpClientConfigJson(AgenLink::DefaultMcpServerJs(), Server.Port(), Server.Token(), AgenLink::ProjectRoot(), TEXT("claude"));
		return true;
	}

	void AgenPrintMcpConfig()
	{
		FString Json;
		if (AgenMakeRunningMcpConfig(Json))
		{
			UE_LOG(LogAgenLink, Display, TEXT("MCP config: %s"), *Json);
		}
	}

	void AgenWriteMcpConfig(const TArray<FString>& Args)
	{
		// The console splits at spaces, which a path may contain.
		const FString Path = FString::Join(Args, TEXT(" ")).TrimQuotes();
		if (Path.IsEmpty() || FPaths::IsRelative(Path))
		{
			UE_LOG(LogAgenLink, Error, TEXT("Usage: AgenLink.WriteMcpConfig <absolute file path>"));
			return;
		}
		FString Json;
		if (!AgenMakeRunningMcpConfig(Json))
		{
			return;
		}
		// Renamed into place, so that whoever waits for the file never reads half of it.
		const FString TempPath = Path + TEXT(".tmp");
		if (FFileHelper::SaveStringToFile(Json, *TempPath, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
			&& IFileManager::Get().Move(*Path, *TempPath))
		{
			UE_LOG(LogAgenLink, Display, TEXT("MCP config written: %s"), *Path);
			return;
		}
		IFileManager::Get().Delete(*TempPath, false, false, true);
		UE_LOG(LogAgenLink, Error, TEXT("Could not write the MCP config to '%s'."), *Path);
	}
}

class FAgenLinkEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Registered even when no bridge listens: the automation tests call the tools directly.
		AgenLink::RegisterOps();
		// Not in commandlets, on build machines or in unattended runs: no listener and no per-frame work there.
		if (!AgenLink::ShouldRunEditorServices())
		{
			return;
		}
		bServicesStarted = true;
		FAgenLogCapture::Get().Start();
		FAgenCompileWatcher::Get().Start();
		FAgenGameThreadQueue::Get().Start();
		AgenLink::RestartBridge();
		EnginePreExitHandle = FCoreDelegates::OnEnginePreExit.AddRaw(this, &FAgenLinkEditorModule::StopServices);

		AgenLink::RegisterAgenLinkTab();

		IConsoleManager& Console = IConsoleManager::Get();
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenLink.Open"),
			TEXT("AgenLink.Open [page number, 0 = Terminal]: opens the Agen-Link tab."),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) { AgenLink::OpenAgenLinkTab(Args.Num() > 0 ? FCString::Atoi(*Args[0]) : -1); })));
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenLink.StartSession"),
			TEXT("Starts the terminal session, like the button."),
			FConsoleCommandDelegate::CreateLambda([] { AgenLink::FTerminalSession::Get().Start(); })));
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenLink.SavePicture"),
			TEXT("AgenLink.SavePicture <absolute file path>: saves a picture of the Agen-Link tab as PNG, once the terminal is quiet."),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
			{
				const FString Path = FString::Join(Args, TEXT(" ")).TrimQuotes();
				// Not while a session is starting or printing: a picture of half a screen says nothing.
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Path, LastText = FString(), Quiet = 0](float) mutable
				{
					AgenLink::FTerminalSession& Session = AgenLink::FTerminalSession::Get();
					AgenLink::FScreenBuffer& Screen = Session.Screen();
					const FString Text = Screen.SelectionText(0, 0, Screen.ScrollbackCount() + Screen.Rows() - 1, Screen.Cols() - 1);
					const bool bBusy = Session.State() == AgenLink::ETerminalState::Starting
						|| (Session.State() == AgenLink::ETerminalState::Connected && Text.TrimStartAndEnd().IsEmpty());
					Quiet = bBusy || Text != LastText ? 0 : Quiet + 1;
					LastText = Text;
					if (Quiet < 6)
					{
						return true;
					}
					const bool bSaved = !Path.IsEmpty() && AgenLink::SaveAgenLinkTabPicture(Path);
					UE_LOG(LogAgenLink, Display, TEXT("Picture %s: %s"), bSaved ? TEXT("saved") : TEXT("not saved"), *Path);
					return false;
				}), 0.5f);
			})));
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenLink.PrintMcpConfig"),
			TEXT("Logs the MCP client config of the running bridge. It contains the session token."),
			FConsoleCommandDelegate::CreateStatic(&AgenPrintMcpConfig)));
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenLink.WriteMcpConfig"),
			TEXT("AgenLink.WriteMcpConfig <absolute file path>: writes the MCP client config of the running bridge. It contains the session token."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&AgenWriteMcpConfig)));
	}

	virtual void ShutdownModule() override
	{
		for (IConsoleObject* Command : ConsoleCommands)
		{
			IConsoleManager::Get().UnregisterConsoleObject(Command);
		}
		ConsoleCommands.Reset();
		if (EnginePreExitHandle.IsValid())
		{
			FCoreDelegates::OnEnginePreExit.Remove(EnginePreExitHandle);
			EnginePreExitHandle.Reset();
		}
		StopServices();
	}

private:
	/** The server first, so no connection thread queues work on a queue that is already stopped. Does nothing the second time. */
	void StopServices()
	{
		if (!bServicesStarted)
		{
			return;
		}
		bServicesStarted = false;
		AgenLink::UnregisterAgenLinkTab();
		AgenLink::FTerminalSession::Get().Shutdown();
		AgenLink::DeleteSessionFiles();
		FAgenBridgeServer::Get().Stop();
		FAgenGameThreadQueue::Get().Stop();
		FAgenCompileWatcher::Get().Stop();
		FAgenLogCapture::Get().Stop();
	}

	bool bServicesStarted = false;
	FDelegateHandle EnginePreExitHandle;
	TArray<IConsoleObject*> ConsoleCommands;
};

IMPLEMENT_MODULE(FAgenLinkEditorModule, AgenLinkEditor)
