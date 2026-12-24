#pragma once

#include "Chat/ChatModel.h"
#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Terminal/TerminalClient.h"
#include "Terminal/TerminalSession.h"

namespace AgenUnLink
{
	/** What the chat remembers for this Windows user. Not in the project's settings: a project from someone else must not choose how much the AI may do. */
	struct AGENUNLINKEDITOR_API FChatPrefs
	{
		struct FPerAi
		{
			FString Model = TEXT("default");
			FString Effort;
		};

		FString Cli = TEXT("claude");
		FString Mode = TEXT("ask");   // ask or auto; full access is never remembered
		FString LastEmail;            // of the Claude account, to offer it at the next sign-in
		TMap<FString, FPerAi> Ai;     // by provider id
		FString View;                 // chat or terminal: the first page of the window; empty = not decided yet
		TMap<FString, FString> NotNow;   // by provider id: the version whose update the user does not want to hear of

		/** The defaults when the file is missing or damaged. */
		static FChatPrefs Load(const FString& File);
		bool Save(const FString& File) const;
	};

	/** "Claude", "ChatGPT" and so on: what the chat calls the AI of this provider. */
	AGENUNLINKEDITOR_API FString ChatAiName(const FString& ProviderId);

	struct FChatLaunchRequest : FTerminalLaunchRequest
	{
		FString Model;
		FString Effort;
		FString Mode;
		FString Conversation;   // to go on with; empty = a new one
		FString ItemsJson;      // what the chat shows of it, a JSON list
		FString UserDir;        // for hand-over files and Antigravity's settings
	};

	/** How to start the AI itself. */
	struct FChatProgram
	{
		FString NodeExe;
		FString Exe;
		TArray<FString> ExeArgs;   // before everything else; for tests
		TArray<FString> Args;
		FString Prompt;
		TSharedPtr<FJsonObject> Mcp;   // {command, args, env}; for Antigravity, which gets no arguments for it
	};

	/** Starts the chat helper with Program. Any thread; blocks. */
	AGENUNLINKEDITOR_API TSharedPtr<FPtyHost> StartChatHelper(const FChatLaunchRequest& Request, const FChatProgram& Program, FString& OutError);
	/** Checks what is needed, connects the AI to the bridge and starts the chat helper. Any thread; blocks. */
	AGENUNLINKEDITOR_API FTerminalLaunchResult LaunchChat(const FChatLaunchRequest& Request);

	/**
	 * The conversation of the Chat view. It belongs to the editor, not to the window, so a reply goes on while the tab is
	 * closed. Game thread only.
	 */
	class AGENUNLINKEDITOR_API FChatSession
	{
	public:
		using FLaunch = TFunction<FTerminalLaunchResult(const FChatLaunchRequest&)>;

		static FChatSession& Get();

		/** InLaunch runs on a background thread. UserDir holds the remembered choices, DataDir the project's history. */
		FChatSession(FLaunch InLaunch, const FString& InUserDir, const FString& InDataDir);
		~FChatSession();
		UE_NONCOPYABLE(FChatSession);

		/** Starts the AI, once. After a failure it waits for Retry(). */
		void EnsureStarted();
		/** Starts again after a problem, going on with the same conversation. */
		void Retry();
		/** A new chat with another AI. */
		void SwitchAi(const FString& ProviderId);
		/** Ends the AI and its helper. */
		void Stop();
		/** Stop(), and waits for background work. Before the module goes away. */
		void Shutdown();
		/** Takes over what has happened since the last call. Called every frame while there is a helper; tests call it themselves. */
		void Tick();

		/** A command for the helper. Choices in it are remembered. */
		void Send(const TSharedRef<FJsonObject>& Command);
		/** One without more to say, such as "stop". */
		void Send(const TCHAR* Type);

		const FChatModel& Model() const { return Chat; }
		const FChatPrefs& Prefs() const { return Choices; }
		/** The AI that runs, or else the one chosen. */
		FString AiId() const { return Chat.Cli.IsEmpty() ? Choices.Cli : Chat.Cli; }
		FString AiName() const { return ChatAiName(AiId()); }
		/** Whether the first page is the chat. Decided once: who has used the terminal in this project keeps it. */
		bool IsChatView();
		void SetChatView(bool bChat);
		void SetNotNow(const FString& Version);
		/** What has to be installed first, after a start that failed for it. */
		const TArray<FPrereqIssue>& Issues() const { return LastIssues; }

		/** The message being written. Here, so that it outlives the tab. */
		FString Draft;
		TArray<TSharedRef<FJsonObject>> Attachments;
		/** Why the last message was not sent; empty = it was. */
		FString DraftProblem;

		FSimpleMulticastDelegate OnReset;
		TMulticastDelegate<void(const FChatItem&, bool)> OnItem;
		FSimpleMulticastDelegate OnChanged;   // the session or the draft

	private:
		struct FPending
		{
			TFuture<FTerminalLaunchResult> Result;
			bool bAbandoned = false;
		};

		void Start(bool bContinue);
		void Fail(const FString& Why);
		void EndHelper();
		void SavePrefs() const;

		FLaunch Launch;
		FString UserDir;
		FString DataDir;
		FChatModel Chat;
		FChatPrefs Choices;
		FTerminalClient Client;
		TSharedPtr<FPtyHost> Host;
		TArray<FPending> Pending;   // all but the last one are abandoned
		TArray<FPrereqIssue> LastIssues;
		bool bStarted = false;
		FTSTicker::FDelegateHandle TickHandle;
	};
}
