#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Cli/Prerequisites.h"
#include "Cli/ProjectMemoryFiles.h"
#include "Containers/Ticker.h"
#include "Delegates/Delegate.h"
#include "Terminal/ScreenBuffer.h"
#include "Terminal/TerminalClient.h"
#include "Terminal/VtParser.h"

namespace AgenUnLink
{
	class FPtyHost;

	/** Everything starting a session needs, collected on the game thread. */
	struct FTerminalLaunchRequest
	{
		FString ProviderId;
		FString PathOverride;   // of the provider, from Settings
		FString PtyHostDir;
		FString McpServerJs;
		FString ProjectRoot;
		FString DataDir;        // the project's .agenunlink
		int32 BridgePort = 0;   // the port in use, 0 = the bridge does not run
		FString BridgeToken;
		FProjectFacts Facts;
		TArray<FString> ExtraArgs;
		int32 Cols = 100;
		int32 Rows = 30;
	};

	struct FTerminalLaunchResult
	{
		TSharedPtr<FPtyHost> Host;      // null = failed, see Error
		FString Error;
		TArray<FPrereqIssue> Issues;    // what has to be installed first
		FString McpProblem;             // not empty: the CLI runs without the agen_* tools, and why
	};

	/** What is missing on this machine for Request, and the programs found. Any thread; runs "node --version". */
	AGENUNLINKEDITOR_API TArray<FPrereqIssue> ProbePrerequisites(const FTerminalLaunchRequest& Request, FString& OutNodeExe, FString& OutCliExe);

	/** Checks the prerequisites, writes the project memory files, connects the CLI to the bridge and starts it. Any thread; blocks. */
	AGENUNLINKEDITOR_API FTerminalLaunchResult LaunchTerminal(const FTerminalLaunchRequest& Request);

	enum class ETerminalState : uint8 { Idle, Starting, Connected, Exited, Disconnected, Failed };

	/**
	 * The terminal of the AgenUnLink window: the running CLI, its screen and its state. It belongs to the editor, not to
	 * the window, so a session goes on while the tab is closed. Game thread only.
	 */
	class AGENUNLINKEDITOR_API FTerminalSession
	{
	public:
		using FLaunch = TFunction<FTerminalLaunchResult(const FTerminalLaunchRequest&)>;

		static FTerminalSession& Get();

		/** InLaunch runs on a background thread. */
		explicit FTerminalSession(FLaunch InLaunch);
		~FTerminalSession();
		UE_NONCOPYABLE(FTerminalSession);

		/** Starts a CLI on a clean screen; without InProviderId, the one chosen in Settings. Does nothing while one is starting or connected. */
		void Start(TArray<FString> ExtraArgs = {}, const FString& InProviderId = FString());
		/** Ends what runs and starts this CLI with the arguments that reopen a conversation (HistoryResumeArgs). The choice in Settings stays. */
		void Resume(const FString& InProviderId, TArray<FString> ResumeArgs);
		/** Ends the CLI, or the attempt to start it. The screen keeps its content. */
		void Stop();
		void Restart();
		/** Stop(), and waits for background work. Before the module goes away. */
		void Shutdown();

		/** Takes over what has happened since the last call. Called every frame while a session exists; tests call it themselves. */
		void Tick();

		ETerminalState State() const { return CurrentState; }
		/** idle, starting..., connected, exited (<code>), disconnected or failed. */
		FString StatusText() const;
		const FString& ErrorText() const { return LastError; }
		const FString& McpProblem() const { return LastMcpProblem; }
		const TArray<FPrereqIssue>& Issues() const { return LastIssues; }
		/** The CLI of the latest Start(). */
		const FString& ProviderId() const { return CurrentProviderId; }

		/** Whether the program has printed in the last few seconds. */
		bool IsPrinting() const { return CurrentState == ETerminalState::Connected && FPlatformTime::Seconds() - LastOutput < 3.0; }

		FScreenBuffer& Screen() { return *Buffer; }
		const FTerminalModes& Modes() const { return Parser->Modes(); }

		/** Bytes for the program in the terminal. Dropped when none is connected. */
		void SendBytes(TConstArrayView<uint8> Bytes);
		void Resize(int32 Cols, int32 Rows);

		/** The state or the screen has changed. */
		FSimpleMulticastDelegate OnChanged;

	private:
		struct FPending
		{
			TFuture<FTerminalLaunchResult> Result;
			bool bAbandoned = false;
		};

		void ResetScreen(int32 Cols, int32 Rows);
		void SetState(ETerminalState NewState);

		FLaunch Launch;
		TUniquePtr<FScreenBuffer> Buffer;
		TUniquePtr<FVtParser> Parser;
		FTerminalClient Client;
		TSharedPtr<FPtyHost> Host;
		/** Launches that have not been collected; all but the last one are abandoned. */
		TArray<FPending> Pending;
		ETerminalState CurrentState = ETerminalState::Idle;
		double LastOutput = -1000.0;
		int32 LastExitCode = 0;
		FString LastError;
		FString LastMcpProblem;
		TArray<FPrereqIssue> LastIssues;
		FString CurrentProviderId;
		FTSTicker::FDelegateHandle TickHandle;
	};
}
