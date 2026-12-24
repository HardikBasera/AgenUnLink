#include "Setup/PluginUpdate.h"
#include "Setup/Versions.h"

#include "AgenUnLinkLog.h"
#include "AgenUnLinkPaths.h"
#include "Async/Async.h"
#include "Cli/CliLauncher.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IMainFrameModule.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace AgenUnLink
{
	namespace
	{
		const TCHAR* const PluginUpdateScript = TEXT("install.ps1");
		constexpr double PluginUpdateRestartSeconds = 120.0;

		FString PluginUpdateNative(FString Path)
		{
			FPaths::MakePlatformFilename(Path);
			return Path;
		}

		/** The reason in the script's last line, "  Not installed: why" or an error of PowerShell itself. */
		FString PluginUpdateReason(const FString& Output)
		{
			TArray<FString> Lines;
			Output.ParseIntoArrayLines(Lines);
			for (int32 Index = Lines.Num() - 1; Index >= 0; --Index)
			{
				FString Line = Lines[Index].TrimStartAndEnd();
				if (Line.RemoveFromStart(TEXT("Not installed: ")))
				{
					return Line;
				}
			}
			return TEXT("The download did not work. Please try again.");
		}
	}

	FPluginUpdate::FPluginUpdate(const FPlaces& InPlaces)
		: Places(InPlaces)
	{
		if (FFileHelper::LoadFileToString(Reason, *Places.ProblemFile, FFileHelper::EHashOptions::None, FILEREAD_Silent) && !Reason.IsEmpty())
		{
			Now = EState::Failed;
		}
	}

	FPluginUpdate::~FPluginUpdate()
	{
		bQuit = true;
		if (Job.IsValid())
		{
			Job.Wait();
		}
	}

	FPluginUpdate& FPluginUpdate::Get()
	{
		static FPluginUpdate Update({ PluginDir(), FPaths::ConvertRelativePathToFull(FPaths::GetProjectFilePath()), UserDataRoot() / TEXT("update"), CacheDir() / TEXT("update-problem.txt"),
			FPaths::ConvertRelativePathToFull(FPlatformProcess::ExecutablePath()) });
		return Update;
	}

	bool FPluginUpdate::CanUpdate() const
	{
		return FPaths::IsSamePath(Places.PluginDir, FPaths::GetPath(Places.Project) / TEXT("Plugins/AgenUnLink")) && FPaths::FileExists(Places.PluginDir / PluginUpdateScript)
			// The ZIP holds neither; a clone has both.
			&& !FPaths::DirectoryExists(Places.PluginDir / TEXT("Node")) && !IFileManager::Get().DirectoryExists(*(Places.PluginDir / TEXT(".git")));
	}

	FChildProcessSpec FPluginUpdate::Script(const FString& File, const TArray<FString>& Args) const
	{
		FChildProcessSpec Spec;
		Spec.Exe = FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot")) + TEXT("\\System32\\WindowsPowerShell\\v1.0\\powershell.exe");
		Spec.Args = { TEXT("-NoProfile"), TEXT("-NonInteractive"), TEXT("-ExecutionPolicy"), TEXT("Bypass"), TEXT("-File"), PluginUpdateNative(File) };
		Spec.Args.Append(Args);
		// Not the downloaded copy: the script deletes it, and Windows keeps a folder that a program works in.
		Spec.WorkingDir = FPaths::GetPath(Places.WorkDir);
		Spec.Env = { { FString(TEXT("PSModulePath")), FString() } };
		return Spec;
	}

	void FPluginUpdate::Begin()
	{
		if (!CanUpdate() || State() == EState::Loading || State() == EState::Ready)
		{
			return;
		}
		IFileManager::Get().Delete(*Places.ProblemFile, false, true, true);
		IFileManager::Get().DeleteDirectory(*Places.WorkDir, false, true);
		IFileManager::Get().MakeDirectory(*Places.WorkDir, true);
		Reason.Reset();
		Now = EState::Loading;
		Folder = Places.WorkDir / FGuid::NewGuid().ToString(EGuidFormats::Digits);
		Job = Async(EAsyncExecution::Thread, [this, Spec = Script(Places.PluginDir / PluginUpdateScript, { TEXT("-Into"), PluginUpdateNative(Folder), TEXT("-Engine"), RunningEngine() }), Copy = Folder]
		{
			FString Error;
			const TSharedPtr<FChildProcess> Process = FChildProcess::Start(Spec, Error);
			if (!Process.IsValid())
			{
				return TEXT("Windows PowerShell could not be started: ") + Error;
			}
			TOptional<int32> Exit;
			while (!Exit.IsSet() && !bQuit)
			{
				Exit = Process->WaitForExit(100);
			}
			if (!Exit.IsSet())
			{
				return FString(TEXT("cancelled"));   // the process ends with Process
			}
			const bool bThere = FPaths::FileExists(Copy / PluginUpdateScript) && FPaths::FileExists(Copy / TEXT("AgenUnLink/AgenUnLink.uplugin"));
			return *Exit == 0 && bThere ? FString() : PluginUpdateReason(Process->Output());
		});
	}

	FPluginUpdate::EState FPluginUpdate::State()
	{
		if (Job.IsValid() && Job.IsReady())
		{
			Reason = Job.Consume();
			Now = Reason.IsEmpty() ? EState::Ready : EState::Failed;
		}
		return Now;
	}

	void FPluginUpdate::RestartEditor()
	{
		if (State() == EState::Ready)
		{
			RestartAsked = FPlatformTime::Seconds();
			IMainFrameModule::Get().RequestCloseEditor();
		}
	}

	void FPluginUpdate::Shutdown(uint32 Pid)
	{
		bQuit = true;
		if (Job.IsValid())
		{
			Job.Wait();
		}
		if (State() != EState::Ready)
		{
			return;
		}
		Now = EState::Idle;
		TArray<FString> Args = { TEXT("-Project"), PluginUpdateNative(Places.Project), TEXT("-WaitFor"), LexToString(Pid) };
		// Not when the user kept the editor open then and closes it now.
		if (RestartAsked >= 0.0 && FPlatformTime::Seconds() - RestartAsked < PluginUpdateRestartSeconds)
		{
			Args.Append({ TEXT("-Editor"), PluginUpdateNative(Places.Editor) });
		}
		FProcessIdentity Process;
		FString Error;
		if (!StartDetachedProcess(Script(Folder / PluginUpdateScript, Args), Process, Error))
		{
			UE_LOG(LogAgenUnLink, Warning, TEXT("The update of AgenUnLink could not be installed: %s"), *Error);
		}
	}
}
