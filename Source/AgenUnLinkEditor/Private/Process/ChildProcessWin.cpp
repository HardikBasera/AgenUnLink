#include "Process/ChildProcess.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "HAL/Thread.h"
#include "Misc/ScopeLock.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>

namespace AgenUnLink
{
	namespace
	{
		FString ChildProcLastError()
		{
			TCHAR Text[512] = {};
			FPlatformMisc::GetSystemErrorMessage(Text, UE_ARRAY_COUNT(Text), 0);
			return FString(Text).TrimStartAndEnd();
		}

		/** Closes a handle at the end of the scope. */
		struct FChildProcHandle
		{
			HANDLE Handle = nullptr;
			~FChildProcHandle() { Close(); }
			void Close()
			{
				if (Handle != nullptr && Handle != INVALID_HANDLE_VALUE)
				{
					::CloseHandle(Handle);
				}
				Handle = nullptr;
			}
			HANDLE Release()
			{
				HANDLE Out = Handle;
				Handle = nullptr;
				return Out;
			}
		};

		/** The editor's environment with Changes applied, as CreateProcess wants it: NAME=value NUL ... NUL. */
		TArray<TCHAR> ChildProcEnvironment(const TArray<TPair<FString, FString>>& Changes)
		{
			TArray<FString> Entries;
			if (LPWCH Block = ::GetEnvironmentStringsW())
			{
				for (const TCHAR* Entry = Block; *Entry != 0; Entry += FCString::Strlen(Entry) + 1)
				{
					Entries.Add(Entry);
				}
				::FreeEnvironmentStringsW(Block);
			}
			for (const TPair<FString, FString>& Change : Changes)
			{
				const FString Prefix = Change.Key + TEXT("=");
				Entries.RemoveAll([&Prefix](const FString& Entry) { return Entry.StartsWith(Prefix, ESearchCase::IgnoreCase); });
				if (!Change.Value.IsEmpty())
				{
					Entries.Add(Prefix + Change.Value);
				}
			}
			Entries.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::IgnoreCase) < 0; });
			TArray<TCHAR> Out;
			for (const FString& Entry : Entries)
			{
				Out.Append(*Entry, Entry.Len() + 1);
			}
			Out.Add(0);
			return Out;
		}

		/** In a buffer of its own, because CreateProcess may write to it. */
		TArray<TCHAR> ChildProcCommandLine(const FChildProcessSpec& Spec)
		{
			// The first argument is always quoted: CreateProcess reads it by other rules than the rest.
			FString CommandLine = TEXT("\"") + Spec.Exe + TEXT("\"");
			for (const FString& Arg : Spec.Args)
			{
				CommandLine += TEXT(" ") + QuoteWindowsArg(Arg);
			}
			return TArray<TCHAR>(*CommandLine, CommandLine.Len() + 1);
		}

		uint64 ChildProcStartTime(HANDLE Process)
		{
			FILETIME Created, Exited, Kernel, User;
			return ::GetProcessTimes(Process, &Created, &Exited, &Kernel, &User) ? (uint64(Created.dwHighDateTime) << 32) | Created.dwLowDateTime : 0;
		}

		/** Opens Process; null when it has ended or its id belongs to another one now. While the handle is open, the id stays taken. */
		HANDLE ChildProcOpen(const FProcessIdentity& Process)
		{
			FChildProcHandle Handle;
			Handle.Handle = ::OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, 0, Process.Pid);
			const bool bSame = Handle.Handle != nullptr && ChildProcStartTime(Handle.Handle) == Process.Started
				&& ::WaitForSingleObject(Handle.Handle, 0) == WAIT_TIMEOUT;
			return bSame ? Handle.Release() : nullptr;
		}
	}

	FString QuoteWindowsArg(const FString& Arg)
	{
		int32 Unused = 0;
		const bool bNeedsQuotes = Arg.IsEmpty() || Arg.FindChar(TEXT(' '), Unused) || Arg.FindChar(TEXT('\t'), Unused)
			|| Arg.FindChar(TEXT('\n'), Unused) || Arg.FindChar(TEXT('\v'), Unused) || Arg.FindChar(TEXT('"'), Unused);
		if (!bNeedsQuotes)
		{
			return Arg;
		}
		// Backslashes are ordinary except before a quote, where each has to be doubled. The closing quote counts.
		FString Out = TEXT("\"");
		int32 Backslashes = 0;
		for (const TCHAR C : Arg)
		{
			if (C == TEXT('\\'))
			{
				++Backslashes;
				continue;
			}
			Out += FString::ChrN(C == TEXT('"') ? Backslashes * 2 + 1 : Backslashes, TEXT('\\'));
			Backslashes = 0;
			Out.AppendChar(C);
		}
		Out += FString::ChrN(Backslashes * 2, TEXT('\\'));
		Out.AppendChar(TEXT('"'));
		return Out;
	}

	bool StartDetachedProcess(const FChildProcessSpec& Spec, FProcessIdentity& OutProcess, FString& OutError)
	{
		OutError.Reset();
		TArray<TCHAR> Environment = ChildProcEnvironment(Spec.Env);
		STARTUPINFOW Startup = {};
		Startup.cb = sizeof(Startup);
		PROCESS_INFORMATION Info = {};
		const auto Create = [&](DWORD Extra)
		{
			TArray<TCHAR> CommandLine = ChildProcCommandLine(Spec);
			return ::CreateProcessW(*Spec.Exe, CommandLine.GetData(), nullptr, nullptr, 0, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | Extra,
				Environment.GetData(), Spec.WorkingDir.IsEmpty() ? nullptr : *Spec.WorkingDir, &Startup, &Info) != 0;
		};
		// Out of the job that the editor may run in; some jobs forbid that.
		if (!Create(CREATE_BREAKAWAY_FROM_JOB) && !(::GetLastError() == ERROR_ACCESS_DENIED && Create(0)))
		{
			OutError = ChildProcLastError();
			return false;
		}
		OutProcess.Pid = Info.dwProcessId;
		OutProcess.Started = ChildProcStartTime(Info.hProcess);
		::CloseHandle(Info.hThread);
		::CloseHandle(Info.hProcess);
		return true;
	}

	bool IsProcessAlive(const FProcessIdentity& Process)
	{
		FChildProcHandle Handle;
		Handle.Handle = ChildProcOpen(Process);
		return Handle.Handle != nullptr;
	}

	FTimespan ProcessAge(const FProcessIdentity& Process)
	{
		// Both count steps of 100 ns, a FILETIME from the year 1601.
		return FDateTime::UtcNow() - (FDateTime(1601, 1, 1) + FTimespan(int64(Process.Started)));
	}

	bool KillProcessTree(const FProcessIdentity& Process)
	{
		FChildProcHandle Handle;
		Handle.Handle = ChildProcOpen(Process);
		if (Handle.Handle == nullptr)
		{
			return true;
		}
		FChildProcessSpec Spec;
		Spec.Exe = FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot")) + TEXT("\\System32\\taskkill.exe");
		Spec.Args = { TEXT("/T"), TEXT("/F"), TEXT("/PID"), LexToString(Process.Pid) };
		FString Error;
		if (const TSharedPtr<FChildProcess> Kill = FChildProcess::Start(Spec, Error))
		{
			Kill->WaitForExit(1500);
		}
		return ::WaitForSingleObject(Handle.Handle, 500) == WAIT_OBJECT_0;
	}

	struct FChildProcess::FImpl
	{
		HANDLE Process = nullptr;
		HANDLE Job = nullptr;
		HANDLE ReadPipe = nullptr;
		uint32 Pid = 0;
		TUniquePtr<FThread> Reader;

		/** Guards Data, ScanPos and bEnded. */
		mutable FCriticalSection Lock;
		TArray<uint8> Data;
		int32 ScanPos = 0;   // where the first line that WaitForLine has not looked at starts
		bool bEnded = false;
		FEventRef Changed{ EEventMode::AutoReset };

		void ReadLoop()
		{
			uint8 Buffer[16 * 1024];
			DWORD Count = 0;
			while (::ReadFile(ReadPipe, Buffer, sizeof(Buffer), &Count, nullptr) && Count > 0)
			{
				{
					FScopeLock Guard(&Lock);
					Data.Append(Buffer, int32(Count));
					const int32 Excess = Data.Num() - MaxOutputBytes;
					if (Excess > 0)
					{
						Data.RemoveAt(0, Excess, EAllowShrinking::No);
						ScanPos = FMath::Max(0, ScanPos - Excess);
					}
				}
				Changed->Trigger();
			}
			{
				FScopeLock Guard(&Lock);
				bEnded = true;
			}
			Changed->Trigger();
		}

		static FString Decode(const uint8* Bytes, int32 Count)
		{
			const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes), Count);
			return FString::ConstructFromPtrSize(Text.Get(), Text.Length());
		}

		/** The next whole line, or the rest when the output has ended. False when there is none yet. */
		bool NextLine(FString& OutLine, bool& bOutEnded)
		{
			FScopeLock Guard(&Lock);
			bOutEnded = bEnded;
			int32 End = ScanPos;
			while (End < Data.Num() && Data[End] != '\n')
			{
				++End;
			}
			if (End == Data.Num() && (!bEnded || ScanPos == Data.Num()))
			{
				return false;
			}
			int32 Count = End - ScanPos;
			if (Count > 0 && Data[ScanPos + Count - 1] == '\r')
			{
				--Count;
			}
			OutLine = Decode(Data.GetData() + ScanPos, Count);
			ScanPos = FMath::Min(End + 1, Data.Num());
			return true;
		}
	};

	FChildProcess::FChildProcess(TUniquePtr<FImpl>&& InImpl)
		: Impl(MoveTemp(InImpl))
	{
	}

	TSharedPtr<FChildProcess> FChildProcess::Start(const FChildProcessSpec& Spec, FString& OutError)
	{
		OutError.Reset();
		if (Spec.Exe.IsEmpty())
		{
			OutError = TEXT("No program was given.");
			return nullptr;
		}

		FChildProcHandle Job;
		Job.Handle = ::CreateJobObjectW(nullptr, nullptr);
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits = {};
		Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		if (Job.Handle == nullptr || !::SetInformationJobObject(Job.Handle, JobObjectExtendedLimitInformation, &Limits, sizeof(Limits)))
		{
			OutError = ChildProcLastError();
			return nullptr;
		}

		SECURITY_ATTRIBUTES Inheritable = { sizeof(SECURITY_ATTRIBUTES), nullptr, 1 };
		FChildProcHandle Read;
		FChildProcHandle Write;
		FChildProcHandle Input;
		if (!::CreatePipe(&Read.Handle, &Write.Handle, &Inheritable, 0) || !::SetHandleInformation(Read.Handle, HANDLE_FLAG_INHERIT, 0))
		{
			OutError = ChildProcLastError();
			return nullptr;
		}
		Input.Handle = ::CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &Inheritable, OPEN_EXISTING, 0, nullptr);

		// Only these two handles are inherited. Without the list it would be every inheritable handle of the editor.
		HANDLE Inherited[2] = { Write.Handle, Input.Handle };
		SIZE_T AttributeBytes = 0;
		::InitializeProcThreadAttributeList(nullptr, 1, 0, &AttributeBytes);
		TArray<uint8> AttributeStorage;
		AttributeStorage.SetNumZeroed(int32(AttributeBytes));
		STARTUPINFOEXW Startup = {};
		Startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(AttributeStorage.GetData());
		if (!::InitializeProcThreadAttributeList(Startup.lpAttributeList, 1, 0, &AttributeBytes))
		{
			OutError = ChildProcLastError();
			return nullptr;
		}
		ON_SCOPE_EXIT { ::DeleteProcThreadAttributeList(Startup.lpAttributeList); };
		if (!::UpdateProcThreadAttribute(Startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, Inherited, sizeof(Inherited), nullptr, nullptr))
		{
			OutError = ChildProcLastError();
			return nullptr;
		}
		Startup.StartupInfo.cb = sizeof(Startup);
		Startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		Startup.StartupInfo.hStdInput = Input.Handle;
		Startup.StartupInfo.hStdOutput = Write.Handle;
		Startup.StartupInfo.hStdError = Write.Handle;

		TArray<TCHAR> CommandLineBuffer = ChildProcCommandLine(Spec);
		TArray<TCHAR> Environment = ChildProcEnvironment(Spec.Env);

		PROCESS_INFORMATION Info = {};
		// Suspended until it is in the job, so that nothing it starts can be outside.
		if (!::CreateProcessW(*Spec.Exe, CommandLineBuffer.GetData(), nullptr, nullptr, 1,
			CREATE_SUSPENDED | CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT,
			Environment.GetData(), Spec.WorkingDir.IsEmpty() ? nullptr : *Spec.WorkingDir, &Startup.StartupInfo, &Info))
		{
			OutError = ChildProcLastError();
			return nullptr;
		}
		FChildProcHandle Process;
		FChildProcHandle Thread;
		Process.Handle = Info.hProcess;
		Thread.Handle = Info.hThread;
		if (!::AssignProcessToJobObject(Job.Handle, Process.Handle))
		{
			OutError = ChildProcLastError();
			::TerminateProcess(Process.Handle, 1);
			return nullptr;
		}
		::ResumeThread(Thread.Handle);
		// The pipe ends when the program's side is closed, so the editor must not keep that side open.
		Write.Close();

		TUniquePtr<FImpl> Impl = MakeUnique<FImpl>();
		Impl->Process = Process.Release();
		Impl->Job = Job.Release();
		Impl->ReadPipe = Read.Release();
		Impl->Pid = Info.dwProcessId;
		FImpl* Raw = Impl.Get();
		Impl->Reader = MakeUnique<FThread>(TEXT("AgenUnLink.ChildOutput"), [Raw] { Raw->ReadLoop(); });
		return MakeShareable(new FChildProcess(MoveTemp(Impl)));
	}

	FChildProcess::~FChildProcess()
	{
		Kill();
		Impl->Reader->Join();
		::CloseHandle(Impl->ReadPipe);
		::CloseHandle(Impl->Process);
		::CloseHandle(Impl->Job);
	}

	uint32 FChildProcess::Pid() const
	{
		return Impl->Pid;
	}

	bool FChildProcess::IsRunning() const
	{
		return ::WaitForSingleObject(Impl->Process, 0) == WAIT_TIMEOUT;
	}

	void FChildProcess::Kill()
	{
		::TerminateJobObject(Impl->Job, 1);
		::WaitForSingleObject(Impl->Process, 2000);
	}

	bool FChildProcess::WaitForLine(TFunctionRef<bool(const FString&)> Matches, int32 TimeoutMs, FString& OutLine)
	{
		const double Deadline = FPlatformTime::Seconds() + TimeoutMs / 1000.0;
		while (true)
		{
			FString Line;
			bool bEnded = false;
			while (Impl->NextLine(Line, bEnded))
			{
				if (Matches(Line))
				{
					OutLine = MoveTemp(Line);
					return true;
				}
			}
			const double Left = Deadline - FPlatformTime::Seconds();
			if (bEnded || Left <= 0.0)
			{
				return false;
			}
			Impl->Changed->Wait(uint32(FMath::Clamp(Left * 1000.0, 1.0, 1000.0)));
		}
	}

	TOptional<int32> FChildProcess::WaitForExit(int32 TimeoutMs)
	{
		if (::WaitForSingleObject(Impl->Process, DWORD(FMath::Max(TimeoutMs, 0))) != WAIT_OBJECT_0)
		{
			return {};
		}
		DWORD Code = 0;
		::GetExitCodeProcess(Impl->Process, &Code);
		// Something it started may keep the pipe open for longer; its output is not waited for.
		const double Deadline = FPlatformTime::Seconds() + 1.0;
		while (FPlatformTime::Seconds() < Deadline)
		{
			{
				FScopeLock Guard(&Impl->Lock);
				if (Impl->bEnded)
				{
					break;
				}
			}
			Impl->Changed->Wait(20);
		}
		return int32(Code);
	}

	FString FChildProcess::Output() const
	{
		FScopeLock Guard(&Impl->Lock);
		return FImpl::Decode(Impl->Data.GetData(), Impl->Data.Num());
	}
}

#include "Windows/HideWindowsPlatformTypes.h"
