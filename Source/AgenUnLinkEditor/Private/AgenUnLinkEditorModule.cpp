#include "Analysis/PerfRecorder.h"
#include "GitHub/GitHubModel.h"
#include "Containers/Ticker.h"
#include "Misc/App.h"
#include "Modules/ModuleManager.h"
#include "Setup/PluginUpdate.h"
#include "ToolMenus.h"
#include "Setup/VersionCheck.h"
#include "UI/SSetupView.h"
#include "Modules/ModuleInterface.h"
#include "Modules/ModuleManager.h"
#include "AgenUnLinkLog.h"
#include "AgenUnLinkPaths.h"
#include "AgenUnLinkRuntimeGuard.h"
#include "AgenUnLinkSettings.h"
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
#include "Neuron/GraphStore.h"
#include "Containers/Ticker.h"
#include "Cli/CliLauncher.h"
#include "Setup/SetupState.h"
#include "Chat/ChatSession.h"
#include "Chat/ChatUpdate.h"
#include "Terminal/TerminalSession.h"
#include "UI/SAgenUnLinkWindow.h"
#include "Editor.h"

namespace
{
	/** The client config of the running bridge. False, with an error in the log, when the bridge is not listening. */
	bool AgenMakeRunningMcpConfig(FString& OutJson)
	{
		const FAgenBridgeServer& Server = FAgenBridgeServer::Get();
		if (!Server.IsListening())
		{
			UE_LOG(LogAgenUnLink, Error, TEXT("The bridge is not listening, so there is no MCP config."));
			return false;
		}
		OutJson = AgenUnLink::BuildMcpClientConfigJson(AgenUnLink::ResolveNodeExe(), AgenUnLink::DefaultMcpServerJs(), Server.Port(), Server.Token(), AgenUnLink::ProjectRoot(), TEXT("claude"));
		return true;
	}

	void AgenPrintMcpConfig()
	{
		FString Json;
		if (AgenMakeRunningMcpConfig(Json))
		{
			UE_LOG(LogAgenUnLink, Display, TEXT("MCP config: %s"), *Json);
		}
	}

	void AgenWriteMcpConfig(const TArray<FString>& Args)
	{
		// The console splits at spaces, which a path may contain.
		const FString Path = FString::Join(Args, TEXT(" ")).TrimQuotes();
		if (Path.IsEmpty() || FPaths::IsRelative(Path))
		{
			UE_LOG(LogAgenUnLink, Error, TEXT("Usage: AgenUnLink.WriteMcpConfig <absolute file path>"));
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
			UE_LOG(LogAgenUnLink, Display, TEXT("MCP config written: %s"), *Path);
			return;
		}
		IFileManager::Get().Delete(*TempPath, false, false, true);
		UE_LOG(LogAgenUnLink, Error, TEXT("Could not write the MCP config to '%s'."), *Path);
	}
}

/**
 * In the background the editor runs at three frames a second. That is too slow for an AI that works in it while the user
 * is in another program: every tool call waits for a frame.
 */
static bool AgenNeedsFullSpeed()
{
	using namespace AgenUnLink;
	return FAgenBridgeServer::Get().IsInUse() || FTerminalSession::Get().IsPrinting() || FChatSession::Get().Model().IsBusy();
}

class FAgenUnLinkEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		// Registered even when no bridge listens: the automation tests call the tools directly.
		AgenUnLink::RegisterOps();
		AgenUnLink::FPerfRecorder::Get().Startup();
		// Not in commandlets, on build machines or in unattended runs: no listener and no per-frame work there.
		if (!AgenUnLink::ShouldRunEditorServices())
		{
			return;
		}
		bServicesStarted = true;
		FAgenLogCapture::Get().Start();
		FAgenCompileWatcher::Get().Start();
		FAgenGameThreadQueue::Get().Start();
		AgenUnLink::RestartBridge();
		EnginePreExitHandle = FCoreDelegates::OnEnginePreExit.AddRaw(this, &FAgenUnLinkEditorModule::StopServices);

		AgenUnLink::FGraphStore::Get().Startup();
		AgenUnLink::RegisterAgenUnLinkTab();
		// After the editor has laid out its own windows.
		const auto EngineReady = [this]
		{
			AgenUnLink::OpenAgenUnLinkTabOnce();
			if (GEditor != nullptr)
			{
				FullSpeedHandle = GEditor->ShouldDisableCPUThrottlingDelegates.Add_GetRef(UEditorEngine::FShouldDisableCPUThrottling::CreateStatic(&AgenNeedsFullSpeed)).GetHandle();
			}
			if (!FApp::IsUnattended() && FModuleManager::Get().LoadModule(TEXT("HTTP")) != nullptr)
			{
				// Once a day; asked often, for editors that stay open.
				const auto Check = [](float) { AgenUnLink::FVersionCheck::Get().RunIfDue(AgenUnLink::SSetupView::PathOverrides()); return true; };
				Check(0.0f);
				VersionTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(Check), 600.0f);
			}
		};
		EngineReadyHandle = FCoreDelegates::OnFEngineLoopInitComplete.AddLambda(EngineReady);
		if (GIsRunning)
		{
			// Installed into an open editor (install.py): that moment is over. Not inside the script, which has a progress window open.
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([EngineReady](float)
			{
				EngineReady();
				UToolMenus::Get()->RefreshAllWidgets();   // the toolbar is there already, without the button
				return false;
			}));
		}

		IConsoleManager& Console = IConsoleManager::Get();
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenUnLink.Open"),
			TEXT("AgenUnLink.Open [page number, 0 = Terminal]: opens the AgenUnLink tab."),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args) { AgenUnLink::OpenAgenUnLinkTab(Args.Num() > 0 ? FCString::Atoi(*Args[0]) : -1); })));
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenUnLink.Setup"),
			TEXT("Opens the AgenUnLink tab with the list of what has to be installed."),
			FConsoleCommandDelegate::CreateStatic(&AgenUnLink::OpenAgenUnLinkSetup)));
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenUnLink.Update"),
			TEXT("Downloads the newest AgenUnLink. It is installed when Unreal closes."),
			FConsoleCommandDelegate::CreateLambda([] { AgenUnLink::FPluginUpdate::Get().Begin(); })));
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenUnLink.StartSession"),
			TEXT("Starts the terminal session, like the button."),
			FConsoleCommandDelegate::CreateLambda([] { AgenUnLink::FTerminalSession::Get().Start(); })));
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenUnLink.SavePicture"),
			TEXT("AgenUnLink.SavePicture <absolute file path>: saves a picture of the AgenUnLink tab as PNG, once the terminal is quiet."),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
			{
				const FString Path = FString::Join(Args, TEXT(" ")).TrimQuotes();
				// Not while a session is starting or printing: a picture of half a screen says nothing.
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Path, LastText = FString(), Quiet = 0](float) mutable
				{
					AgenUnLink::FTerminalSession& Session = AgenUnLink::FTerminalSession::Get();
					AgenUnLink::FScreenBuffer& Screen = Session.Screen();
					const FString Text = Screen.SelectionText(0, 0, Screen.ScrollbackCount() + Screen.Rows() - 1, Screen.Cols() - 1);
					const bool bBusy = Session.State() == AgenUnLink::ETerminalState::Starting
						|| (Session.State() == AgenUnLink::ETerminalState::Connected && Text.TrimStartAndEnd().IsEmpty());
					Quiet = bBusy || Text != LastText ? 0 : Quiet + 1;
					LastText = Text;
					if (Quiet < 6)
					{
						return true;
					}
					const bool bSaved = !Path.IsEmpty() && AgenUnLink::SaveAgenUnLinkTabPicture(Path);
					UE_LOG(LogAgenUnLink, Display, TEXT("Picture %s: %s"), bSaved ? TEXT("saved") : TEXT("not saved"), *Path);
					return false;
				}), 0.5f);
			})));
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenUnLink.PrintMcpConfig"),
			TEXT("Logs the MCP client config of the running bridge. It contains the session token."),
			FConsoleCommandDelegate::CreateStatic(&AgenPrintMcpConfig)));
		ConsoleCommands.Add(Console.RegisterConsoleCommand(TEXT("AgenUnLink.WriteMcpConfig"),
			TEXT("AgenUnLink.WriteMcpConfig <absolute file path>: writes the MCP client config of the running bridge. It contains the session token."),
			FConsoleCommandWithArgsDelegate::CreateStatic(&AgenWriteMcpConfig)));
	}

	virtual void ShutdownModule() override
	{
		AgenUnLink::FPerfRecorder::Get().Shutdown();
		AgenUnLink::FGitHubModel::Get().Shutdown();
		AgenUnLink::FGraphStore::Get().Shutdown();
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
		FCoreDelegates::OnFEngineLoopInitComplete.Remove(EngineReadyHandle);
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
		if (GEditor != nullptr)
		{
			GEditor->ShouldDisableCPUThrottlingDelegates.RemoveAll([this](const UEditorEngine::FShouldDisableCPUThrottling& One) { return One.GetHandle() == FullSpeedHandle; });
		}
		FTSTicker::GetCoreTicker().RemoveTicker(VersionTicker);
		AgenUnLink::FVersionCheck::Get().Shutdown();
		AgenUnLink::FPluginUpdate::Get().Shutdown(FPlatformProcess::GetCurrentProcessId());
		bServicesStarted = false;
		AgenUnLink::UnregisterAgenUnLinkTab();
		AgenUnLink::FGraphStore::Get().Shutdown();
		AgenUnLink::FTerminalSession::Get().Shutdown();
		AgenUnLink::FChatUpdate::Get().Shutdown();
		AgenUnLink::FChatSession::Get().Shutdown();
		AgenUnLink::FSetupState::Get().Shutdown();
		AgenUnLink::DeleteSessionFiles();
		FAgenBridgeServer::Get().Stop();
		FAgenGameThreadQueue::Get().Stop();
		FAgenCompileWatcher::Get().Stop();
		FAgenLogCapture::Get().Stop();
	}

	bool bServicesStarted = false;
	FDelegateHandle EnginePreExitHandle;
	FDelegateHandle EngineReadyHandle;
	FDelegateHandle FullSpeedHandle;
	FTSTicker::FDelegateHandle VersionTicker;
	TArray<IConsoleObject*> ConsoleCommands;
};

IMPLEMENT_MODULE(FAgenUnLinkEditorModule, AgenUnLinkEditor)
