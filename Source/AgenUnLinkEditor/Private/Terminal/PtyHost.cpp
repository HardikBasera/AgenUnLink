#include "Terminal/PtyHost.h"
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

	TSharedPtr<FPtyHost> FPtyHost::Start(const FPtyHostSpec& Spec, FString& OutError)
	{
		const FString Token = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const auto Add = [](FChildProcessSpec& Out, const TCHAR* Name, const FString& Value) { Out.Env.Emplace(FString(Name), Value); };

		FChildProcessSpec Child;
		Child.Exe = Spec.NodeExe;
		Child.Args = { Spec.HostJs.IsEmpty() ? PluginDir() / TEXT("Node/pty-host/index.js") : Spec.HostJs };
		Child.WorkingDir = Spec.WorkingDir;
		Add(Child, TEXT("PATH"), FString::Join(FreshPathDirs(), TEXT(";")));
		Add(Child, TEXT("UBPTY_TOKEN"), Token);
		Add(Child, TEXT("UBPTY_CMD"), Spec.Exe);
		Add(Child, TEXT("UBPTY_ARGS"), SerializeArgvJson(Spec.Args));
		Add(Child, TEXT("UBPTY_CWD"), Spec.WorkingDir);
		Add(Child, TEXT("UBPTY_PARENT_PID"), LexToString(FPlatformProcess::GetCurrentProcessId()));
		Add(Child, TEXT("UBPTY_COLS"), FString::FromInt(Spec.Cols));
		Add(Child, TEXT("UBPTY_ROWS"), FString::FromInt(Spec.Rows));
		// Set when the editor itself was started from a Claude Code session: the CLI would take itself for a nested one.
		Add(Child, TEXT("CLAUDECODE"), FString());
		Add(Child, TEXT("CLAUDE_CODE_ENTRYPOINT"), FString());
		Add(Child, TEXT("CLAUDE_CODE_SSE_PORT"), FString());

		FString Error;
		const TSharedPtr<FChildProcess> Process = FChildProcess::Start(Child, Error);
		if (!Process.IsValid())
		{
			OutError = TEXT("Node.js couldn't be started: ") + Error;
			return nullptr;
		}

		const FString Key = TEXT("UBPTY_PORT=");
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
			OutError = TEXT("The terminal helper didn't start. ") + (Said.IsEmpty() ? FString(TEXT("It gave no reason.")) : TEXT("It said: ") + Said);
			return nullptr;
		}

		TSharedPtr<FPtyHost> Host = MakeShareable(new FPtyHost());
		Host->Process = Process;
		Host->HostPort = Port;
		Host->HostToken = Token;
		OutError.Reset();
		return Host;
	}

	bool FPtyHost::IsRunning() const
	{
		return Process->IsRunning();
	}
}
