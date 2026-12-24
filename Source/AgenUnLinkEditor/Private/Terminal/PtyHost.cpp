#include "Terminal/PtyHost.h"
#include "Misc/Paths.h"
#include "AgenUnLinkPaths.h"
#include "Cli/CliLaunch.h"
#include "Cli/CliLauncher.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Guid.h"
#include "Process/ChildProcess.h"

namespace AgenUnLink
{
	namespace
	{
		/** The last non-blank lines of Text on one line, without control characters. */
		FString PtyHostLastLines(const FString& Text, int32 Count)
		{
			TArray<FString> Lines;
			Text.ParseIntoArrayLines(Lines);
			for (FString& Line : Lines)
			{
				for (TCHAR& C : Line)
				{
					if (C < 0x20 || C == 0x7F)
					{
						C = TEXT(' ');
					}
				}
				Line.TrimStartAndEndInline();
			}
			Lines.RemoveAll([](const FString& Line) { return Line.IsEmpty(); });
			if (Lines.Num() > Count)
			{
				Lines.RemoveAt(0, Lines.Num() - Count);
			}
			return FString::Join(Lines, TEXT(" / "));
		}
	}

	FString DefaultPtyHostDir()
	{
		return PluginDir() / TEXT("Helpers/pty-host");
	}

	bool IsPtyHostComplete(const FString& Dir)
	{
		return FPaths::FileExists(Dir / TEXT("index.js")) && FPaths::FileExists(Dir / TEXT("chat.js")) && FPaths::FileExists(Dir / TEXT("prebuilds/win32-x64/conpty.node"));
	}

	TSharedPtr<FPtyHost> FPtyHost::Start(const FPtyHostSpec& Spec, FString& OutError)
	{
		return StartNode(Spec.NodeExe, Spec.HostJs.IsEmpty() ? DefaultPtyHostDir() / TEXT("index.js") : Spec.HostJs, Spec.WorkingDir,
			{
				{ TEXT("UBPTY_CMD"), Spec.Exe },
				{ TEXT("UBPTY_ARGS"), SerializeArgvJson(Spec.Args) },
				{ TEXT("UBPTY_CWD"), Spec.WorkingDir },
				{ TEXT("UBPTY_COLS"), FString::FromInt(Spec.Cols) },
				{ TEXT("UBPTY_ROWS"), FString::FromInt(Spec.Rows) },
			},
			TEXT("UBPTY_"), TEXT("terminal"), Spec.StartLimitMs, OutError);
	}

	TSharedPtr<FPtyHost> FPtyHost::StartChat(const FChatHostSpec& Spec, FString& OutError)
	{
		return StartNode(Spec.NodeExe, Spec.HostJs.IsEmpty() ? DefaultPtyHostDir() / TEXT("chat.js") : Spec.HostJs, Spec.WorkingDir,
			{ { TEXT("UBCHAT_CONFIG"), Spec.ConfigJson } }, TEXT("UBCHAT_"), TEXT("chat"), Spec.StartLimitMs, OutError);
	}

	TSharedPtr<FPtyHost> FPtyHost::StartNode(const FString& NodeExe, const FString& Script, const FString& WorkingDir, TArray<TPair<FString, FString>> Env,
		const TCHAR* Prefix, const TCHAR* Name, int32 StartLimitMs, FString& OutError)
	{
		const FString Token = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		FChildProcessSpec Child;
		Child.Exe = NodeExe;
		Child.Args = { Script };
		Child.WorkingDir = WorkingDir;
		Child.Env = MoveTemp(Env);
		Child.Env.Emplace(FString(TEXT("PATH")), FString::Join(FreshPathDirs(), TEXT(";")));
		Child.Env.Emplace(FString(Prefix) + TEXT("TOKEN"), Token);
		Child.Env.Emplace(FString(Prefix) + TEXT("PARENT_PID"), LexToString(FPlatformProcess::GetCurrentProcessId()));
		// Set when the editor itself was started from a Claude Code session: the CLI would take itself for a nested one.
		for (const TCHAR* Nested : { TEXT("CLAUDECODE"), TEXT("CLAUDE_CODE_ENTRYPOINT"), TEXT("CLAUDE_CODE_SSE_PORT") })
		{
			Child.Env.Emplace(FString(Nested), FString());
		}

		FString Error;
		const TSharedPtr<FChildProcess> Process = FChildProcess::Start(Child, Error);
		if (!Process.IsValid())
		{
			OutError = TEXT("Node.js couldn't be started: ") + Error;
			return nullptr;
		}

		const FString Key = FString(Prefix) + TEXT("PORT=");
		FString Line;
		int32 Port = 0;
		if (Process->WaitForLine([&Key](const FString& L) { return L.StartsWith(Key, ESearchCase::CaseSensitive); }, StartLimitMs, Line))
		{
			Port = FCString::Atoi(*Line.RightChop(Key.Len()));
		}
		if (Port <= 0 || Port > 65535)
		{
			Process->Kill();
			const FString Said = PtyHostLastLines(Process->Output(), 5).Replace(*Token, TEXT("..."));
			OutError = FString::Printf(TEXT("The %s helper didn't start. "), Name) + (Said.IsEmpty() ? FString(TEXT("It gave no reason.")) : TEXT("It said: ") + Said);
			return nullptr;
		}

		TSharedPtr<FPtyHost> Host = MakeShareable(new FPtyHost());
		Host->Process = Process;
		Host->HostPort = Port;
		Host->HostToken = Token;
		OutError.Reset();
		return Host;
	}

	uint32 FPtyHost::Pid() const
	{
		return Process->Pid();
	}

	bool FPtyHost::IsRunning() const
	{
		return Process->IsRunning();
	}
}
