#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

namespace AgenUnLink
{
	class FChildProcess;

	struct FPtyHostSpec
	{
		FString NodeExe;
		FString HostJs;       // empty = the plugin's own Node/pty-host/index.js
		FString Exe;          // the program that runs in the terminal, full path
		TArray<FString> Args;
		FString WorkingDir;
		int32 Cols = 100;
		int32 Rows = 30;
	};

	/**
	 * A running pty-host: the Node program that runs a CLI in a pseudo console and serves it on a loopback port.
	 * Destroying this ends the host and the CLI; so does the end of the editor, however it ends.
	 */
	class AGENUNLINKEDITOR_API FPtyHost
	{
	public:
		/** How long the host has to report its port. */
		static constexpr int32 StartLimitMs = 8000;

		/** Any thread; blocks until the host has reported its port. Null, with the reason in OutError, when it does not. */
		static TSharedPtr<FPtyHost> Start(const FPtyHostSpec& Spec, FString& OutError);

		int32 Port() const { return HostPort; }
		const FString& Token() const { return HostToken; }
		bool IsRunning() const;

	private:
		FPtyHost() = default;

		TSharedPtr<FChildProcess> Process;
		int32 HostPort = 0;
		FString HostToken;
	};
}
