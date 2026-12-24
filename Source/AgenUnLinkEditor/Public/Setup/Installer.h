#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Process/ChildProcess.h"
#include "Setup/SetupList.h"

namespace AgenUnLink
{
	/**
	 * Runs install scripts as separate, hidden PowerShell processes that go on when the editor is closed.
	 *
	 * Each program has one run folder, <Root>\setup\<program>, with run.ps1, log.txt, exit.txt and pid.txt. Nothing is
	 * kept in memory: the answers come from the folder, so they are the same after a restart and in a second editor.
	 * Usable from any thread. Calls may take up to two seconds while a run is being ended, so not for the game thread.
	 */
	class AGENUNLINKEDITOR_API FInstaller
	{
	public:
		explicit FInstaller(const FString& InRoot);

		/** The one for this Windows user, below UserDataRoot(). */
		static FInstaller& Get();

		/** Starts Script, put in the frame of WrapRecipe(). Does nothing while a run for Program is going, also in another editor. */
		bool Start(EProgram Program, const FString& Script, FString& OutError);

		/**
		 * How the last run went. Done only means that the script ended well; whether the program is there is the caller's
		 * to know. A run whose process is gone without an exit code failed. One older than Limit is ended here.
		 */
		EInstallState State(EProgram Program);

		/** Ends the run and everything it started. It counts as failed once it is gone. */
		void Stop(EProgram Program);

		/** Whether the run was told to end and is still going. */
		bool IsStopping(EProgram Program);
		/** What to tell the user when a run that was told to end keeps going; empty when there is nothing to say. */
		FString StopProblem(EProgram Program);
		/** The time since the run began; zero when there is none. */
		FTimespan RunningFor(EProgram Program);
		/** What the run printed, and a last line about it when it needs one. bFound: whether the program is there now. */
		FString Log(EProgram Program, bool bFound);

		// Changed by tests only.
		FTimespan Limit = FTimespan::FromMinutes(15);
		FTimespan RetryEvery = FTimespan::FromSeconds(5);
		FTimespan StopPatience = FTimespan::FromSeconds(15);
		TFunction<bool(const FProcessIdentity&)> KillTree = &KillProcessTree;

	private:
		FString RunFolder(EProgram Program) const;
		void End(const FString& Folder, const FString& Reason, bool bNow);

		FString Root;
		FCriticalSection Lock;
		TMap<FString, double> LastTry;
	};
}
