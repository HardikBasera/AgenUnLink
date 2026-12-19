#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

namespace AgenUnLink
{
	/** Arg as one argument of a Windows command line, quoted the way CommandLineToArgvW and the C runtime read it. Not for cmd.exe. Pure. */
	AGENUNLINKEDITOR_API FString QuoteWindowsArg(const FString& Arg);

	struct FChildProcessSpec
	{
		FString Exe;         // full path of an .exe
		TArray<FString> Args;
		FString WorkingDir;  // empty = the editor's
		/** Changes to the editor's environment, names compared without case. An empty value removes the variable. */
		TArray<TPair<FString, FString>> Env;
	};

	/**
	 * A console program without a window, its standard output and error output read together as UTF-8.
	 *
	 * It ends with everything it started when this object is destroyed, and also when the editor exits or crashes: all
	 * of them are in a job object that Windows ends with its last handle. Output is read all the time, so the program
	 * never blocks on a full pipe. Usable from any thread; waiting is for one thread at a time.
	 */
	class AGENUNLINKEDITOR_API FChildProcess
	{
	public:
		/** The newest bytes of output that are kept. */
		static constexpr int32 MaxOutputBytes = 1024 * 1024;

		/** Null, with a reason in OutError, when the program cannot be started. */
		static TSharedPtr<FChildProcess> Start(const FChildProcessSpec& Spec, FString& OutError);

		/** Ends the program and everything it started. */
		~FChildProcess();

		UE_NONCOPYABLE(FChildProcess);

		uint32 Pid() const;
		bool IsRunning() const;

		/** Ends the program and everything it started. */
		void Kill();

		/**
		 * Waits for the next line, after those earlier calls have passed over, that Matches accepts. False after TimeoutMs
		 * in total, or when the output has ended. Lines come without their line end.
		 */
		bool WaitForLine(TFunctionRef<bool(const FString&)> Matches, int32 TimeoutMs, FString& OutLine);

		/** The exit code, once the program has ended and its output has been read; unset after TimeoutMs. */
		TOptional<int32> WaitForExit(int32 TimeoutMs);

		/** Everything it wrote, or the last MaxOutputBytes of it. */
		FString Output() const;

	private:
		struct FImpl;
		explicit FChildProcess(TUniquePtr<FImpl>&& InImpl);
		TUniquePtr<FImpl> Impl;
	};
}
