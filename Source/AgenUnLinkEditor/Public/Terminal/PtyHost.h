#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

namespace AgenUnLink
{
	class FChildProcess;

	/** <PluginDir>/Helpers/pty-host, absolute, forward slashes. */
	AGENUNLINKEDITOR_API FString DefaultPtyHostDir();
	/** Whether Dir has the terminal host, its native file and the chat helper. */
	AGENUNLINKEDITOR_API bool IsPtyHostComplete(const FString& Dir);

	struct FPtyHostSpec
	{
		FString NodeExe;
		FString HostJs;       // empty = index.js in DefaultPtyHostDir()
		FString Exe;          // the program that runs in the terminal, full path
		TArray<FString> Args;
		FString WorkingDir;
		int32 Cols = 100;
		int32 Rows = 30;
		int32 StartLimitMs = 8000;   // how long the host has to report its port
	};

	struct FChatHostSpec
	{
		FString NodeExe;
		FString HostJs;       // empty = chat.js in DefaultPtyHostDir()
		FString ConfigJson;   // which AI, how to start it, and what the chat was set to
		FString WorkingDir;
		int32 StartLimitMs = 8000;
	};

	/**
	 * A running pty-host: the Node program that runs a CLI in a pseudo console and serves it on a loopback port.
	 * Destroying this ends the host and the CLI; so does the end of the editor, however it ends.
	 */
	class AGENUNLINKEDITOR_API FPtyHost
	{
	public:
		/** Any thread; blocks until the host has reported its port. Null, with the reason in OutError, when it does not. */
		static TSharedPtr<FPtyHost> Start(const FPtyHostSpec& Spec, FString& OutError);

		/** The same for the chat helper: the Node program that holds a conversation with an AI. */
		static TSharedPtr<FPtyHost> StartChat(const FChatHostSpec& Spec, FString& OutError);

		int32 Port() const { return HostPort; }
		const FString& Token() const { return HostToken; }
		bool IsRunning() const;
		uint32 Pid() const;

	private:
		FPtyHost() = default;
		static TSharedPtr<FPtyHost> StartNode(const FString& NodeExe, const FString& Script, const FString& WorkingDir, TArray<TPair<FString, FString>> Env,
			const TCHAR* Prefix, const TCHAR* Name, int32 StartLimitMs, FString& OutError);

		TSharedPtr<FChildProcess> Process;
		int32 HostPort = 0;
		FString HostToken;
	};
}
