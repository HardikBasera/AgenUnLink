#include "Setup/Installer.h"
#include "Cli/CliLauncher.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"

namespace AgenUnLink
{
	namespace
	{
		const TCHAR* const InstallerLockFile = TEXT("start.lock");
		const TCHAR* const InstallerLogFile = TEXT("log.txt");
		const TCHAR* const InstallerExitFile = TEXT("exit.txt");
		const TCHAR* const InstallerPidFile = TEXT("pid.txt");
		/** Written when a run is told to end: the time, so that every editor knows it. */
		const TCHAR* const InstallerEndFile = TEXT("end.txt");

		/** False when the file is missing or can't be read. The script may be writing it. */
		bool InstallerRead(const FString& Path, FString& OutText)
		{
			return FFileHelper::LoadFileToString(OutText, *Path, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite | FILEREAD_Silent);
		}

		bool InstallerWrite(const FString& Path, const FString& Text, uint32 Flags = 0)
		{
			return FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), Flags | FILEWRITE_AllowRead);
		}

		TOptional<int32> InstallerExitCode(const FString& Folder)
		{
			FString Text;
			int32 Code = 0;
			if (InstallerRead(Folder / InstallerExitFile, Text) && LexTryParseString(Code, *Text.TrimStartAndEnd()))
			{
				return Code;
			}
			return {};
		}

		bool InstallerProcess(const FString& Folder, FProcessIdentity& Out)
		{
			FString Text, Pid, Started;
			return InstallerRead(Folder / InstallerPidFile, Text) && Text.TrimStartAndEnd().Split(TEXT(" "), &Pid, &Started)
				&& LexTryParseString(Out.Pid, *Pid) && LexTryParseString(Out.Started, *Started);
		}

		/** When the run was told to end; unset when it was not. */
		TOptional<FDateTime> InstallerEndBegan(const FString& Folder)
		{
			FString Text;
			if (!InstallerRead(Folder / InstallerEndFile, Text))
			{
				return {};
			}
			int64 Ticks = 0;
			const bool bRead = LexTryParseString(Ticks, *Text.TrimStartAndEnd()) && Ticks >= 0 && Ticks <= FDateTime::MaxValue().GetTicks();
			return bRead ? FDateTime(Ticks) : FDateTime::UtcNow();   // half written: it began just now
		}

		/** Marks the run as failed, unless it wrote an exit code itself. */
		void InstallerWriteFailed(const FString& Folder)
		{
			if (!FPaths::FileExists(Folder / InstallerExitFile))
			{
				InstallerWrite(Folder / InstallerExitFile, TEXT("1"));
			}
		}

		EInstallState InstallerEnded(int32 Code)
		{
			return Code == 0 ? EInstallState::Done : EInstallState::Failed;
		}
	}

	FInstaller::FInstaller(const FString& InRoot)
		: Root(InRoot)
	{
	}

	FInstaller& FInstaller::Get()
	{
		static FInstaller Installer(UserDataRoot());
		return Installer;
	}

	FString FInstaller::RunFolder(EProgram Program) const
	{
		return Root + TEXT("\\setup\\") + ProgramKey(Program);
	}

	bool FInstaller::Start(EProgram Program, const FString& Script, FString& OutError)
	{
		OutError.Reset();
		FScopeLock Guard(&Lock);
		IFileManager& Files = IFileManager::Get();
		const FString Folder = RunFolder(Program);
		if (!Files.MakeDirectory(*Folder, true))
		{
			OutError = FString::Printf(TEXT("The folder %s could not be created."), *Folder);
			return false;
		}
		// Open for this editor alone while it starts the run.
		const FString LockPath = Folder / InstallerLockFile;
		TUniquePtr<FArchive> Gate(Files.CreateFileWriter(*LockPath, FILEWRITE_Silent));
		if (!Gate.IsValid())
		{
			return true;   // another editor is starting this run right now
		}
		ON_SCOPE_EXIT
		{
			Gate.Reset();
			Files.Delete(*LockPath, false, false, true);
		};
		if (State(Program) == EInstallState::Running)
		{
			return true;
		}

		TArray<FString> Old;
		Files.FindFiles(Old, *(Folder / TEXT("*")), true, false);
		for (const FString& Name : Old)
		{
			if (Name != InstallerLockFile && !Files.Delete(*(Folder / Name), false, true, true))
			{
				// An old exit code would be taken for the new run's.
				OutError = FString::Printf(TEXT("The file %s of the last install could not be deleted. Is it open in another program?"), *(Folder / Name));
				return false;
			}
		}

		const FString ScriptPath = Folder + TEXT("\\run.ps1");
		// With a byte order mark: Windows PowerShell 5.1 reads a file without one in the local code page.
		if (!FFileHelper::SaveStringToFile(WrapRecipe(Script), *ScriptPath, FFileHelper::EEncodingOptions::ForceUTF8))
		{
			OutError = FString::Printf(TEXT("The file %s could not be written."), *ScriptPath);
			return false;
		}

		FChildProcessSpec Spec;
		Spec.Exe = FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot")) + TEXT("\\System32\\WindowsPowerShell\\v1.0\\powershell.exe");
		// Nobody sees its console, so a question must fail at once instead of waiting for good.
		Spec.Args = { TEXT("-NoProfile"), TEXT("-NonInteractive"), TEXT("-ExecutionPolicy"), TEXT("Bypass"), TEXT("-File"), ScriptPath };
		Spec.WorkingDir = Folder;
		// The editor keeps the PATH it started with; the run must see programs installed since then. A PSModulePath from
		// PowerShell 7 would hide Windows PowerShell's own commands, such as Get-FileHash.
		Spec.Env = { { FString(TEXT("PATH")), FString::Join(FreshPathDirs(), TEXT(";")) }, { FString(TEXT("PSModulePath")), FString() } };
		FProcessIdentity Process;
		if (!StartDetachedProcess(Spec, Process, OutError))
		{
			OutError = TEXT("Windows PowerShell could not be started: ") + OutError;
			return false;
		}
		InstallerWrite(Folder / InstallerPidFile, FString::Printf(TEXT("%u %llu"), Process.Pid, Process.Started));
		return true;
	}

	EInstallState FInstaller::State(EProgram Program)
	{
		FScopeLock Guard(&Lock);
		const FString Folder = RunFolder(Program);
		if (const TOptional<int32> Code = InstallerExitCode(Folder))
		{
			return InstallerEnded(*Code);
		}
		FProcessIdentity Process;
		if (!InstallerProcess(Folder, Process))
		{
			return EInstallState::Idle;
		}
		const bool bToldToEnd = InstallerEndBegan(Folder).IsSet();
		if (IsProcessAlive(Process))
		{
			if (bToldToEnd)
			{
				End(Folder, FString(), false);
			}
			else if (ProcessAge(Process) >= Limit)
			{
				End(Folder, TEXT("The install took too long, so AgenUnLink stopped it. Please try again."), false);
			}
			else
			{
				return EInstallState::Running;
			}
			// A run has ended only once its process is gone. Until then nothing may start a second one beside it.
			const TOptional<int32> Code = InstallerExitCode(Folder);
			return Code.IsSet() ? InstallerEnded(*Code) : EInstallState::Running;
		}
		// The script writes its exit code just before it ends, so look once more before calling it lost.
		if (const TOptional<int32> Code = InstallerExitCode(Folder))
		{
			return InstallerEnded(*Code);
		}
		if (bToldToEnd)
		{
			InstallerWriteFailed(Folder);
		}
		return EInstallState::Failed;
	}

	void FInstaller::Stop(EProgram Program)
	{
		FScopeLock Guard(&Lock);
		End(RunFolder(Program), TEXT("You stopped the install."), true);
	}

	void FInstaller::End(const FString& Folder, const FString& Reason, bool bNow)
	{
		FProcessIdentity Process;
		if (!InstallerProcess(Folder, Process) || !IsProcessAlive(Process))
		{
			return;
		}
		const bool bBegan = InstallerEndBegan(Folder).IsSet();
		const double Now = FPlatformTime::Seconds();
		const double* Last = LastTry.Find(Folder);
		if (bBegan && !bNow && Last != nullptr && Now - *Last < RetryEvery.GetTotalSeconds())
		{
			return;   // tried a moment ago
		}
		LastTry.Add(Folder, Now);

		if (!bBegan && !Reason.IsEmpty())
		{
			// Marked like the script's own errors, because the script may write another line before it is gone. It holds the
			// file for a moment with each line, hence the tries.
			for (int32 Try = 0; Try < 10 && !InstallerWrite(Folder / InstallerLogFile, TEXT("Failed: ") + Reason + TEXT("\r\n"), FILEWRITE_Append | FILEWRITE_Silent); ++Try)
			{
				FPlatformProcess::Sleep(0.02f);
			}
			InstallerWrite(Folder / InstallerEndFile, LexToString(FDateTime::UtcNow().GetTicks()));
		}
		if (KillTree(Process))
		{
			InstallerWriteFailed(Folder);
		}
	}

	bool FInstaller::IsStopping(EProgram Program)
	{
		const FString Folder = RunFolder(Program);
		FProcessIdentity Process;
		return !InstallerExitCode(Folder).IsSet() && InstallerEndBegan(Folder).IsSet() && InstallerProcess(Folder, Process) && IsProcessAlive(Process);
	}

	FString FInstaller::StopProblem(EProgram Program)
	{
		const TOptional<FDateTime> Began = InstallerEndBegan(RunFolder(Program));
		if (!Began.IsSet() || !IsStopping(Program) || FDateTime::UtcNow() - *Began < StopPatience)
		{
			return FString();
		}
		return TEXT("AgenUnLink couldn't stop this install. Close any installer window that is still open, or restart your PC. Then try again.");
	}

	FTimespan FInstaller::RunningFor(EProgram Program)
	{
		FProcessIdentity Process;
		return InstallerProcess(RunFolder(Program), Process) ? ProcessAge(Process) : FTimespan::Zero();
	}

	FString FInstaller::Log(EProgram Program, bool bFound)
	{
		const FString Folder = RunFolder(Program);
		FString Text, Note;
		InstallerRead(Folder / InstallerLogFile, Text);
		const TOptional<int32> Code = InstallerExitCode(Folder);
		FProcessIdentity Process;
		if (Code.IsSet())
		{
			if (*Code == 0 && !bFound)
			{
				Note = FString::Printf(TEXT("Failed: The install finished, but AgenUnLink can't find %s. Try again, or install it from its download page."), *InstallRecipe(Program, FRecipeEnv()).Name);
			}
		}
		// Look once more: the script writes its exit code just before it ends. A run that was told to end has its reason already.
		else if (InstallerProcess(Folder, Process) && !IsProcessAlive(Process) && !InstallerExitCode(Folder).IsSet() && !InstallerEndBegan(Folder).IsSet())
		{
			Note = TEXT("Failed: The install stopped before it finished, and didn't say why. Please try again.");
		}
		if (!Note.IsEmpty() && !Text.IsEmpty() && !Text.EndsWith(TEXT("\n")))
		{
			Text += TEXT("\r\n");
		}
		return Text + Note;
	}
}
