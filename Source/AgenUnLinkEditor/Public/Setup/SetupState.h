#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "HAL/Event.h"
#include "HAL/Thread.h"
#include "Setup/Installer.h"

namespace AgenUnLink
{
	/** Whether Program can be found on this machine now. PathOverride: the user's own path for it, for the AIs. */
	AGENUNLINKEDITOR_API bool IsProgramInstalled(EProgram Program, const FString& PathOverride);

	/**
	 * What is installed and how the installs go, looked up on a thread of its own while something shows it or an install runs.
	 * Every look reads how a run went before it looks for the program, so "not found" is never an answer from before the install.
	 */
	class AGENUNLINKEDITOR_API FSetupState
	{
	public:
		/** Where the answers come from. Called on the thread. Tests put stand-ins here. */
		struct FSources
		{
			TFunction<bool(EProgram, const FString&)> Find;
			TFunction<bool()> Helpers;
			TFunction<FString(EProgram)> Script;
			/** Fills in Newer and UpdateCommand of a row. May be unset, like the next one. */
			TFunction<void(EProgram, FSetupRowInputs&)> Version;
			TFunction<FString(EProgram)> UpdateScript;
		};

		FSetupState(FInstaller& InInstaller, FSources InSources);
		~FSetupState();
		UE_NONCOPYABLE(FSetupState);

		static FSetupState& Get();

		/** Keeps looking for the next few seconds; call it again and again while the list is shown. */
		void Watch(const TMap<EProgram, FString>& PathOverrides);
		/** The newest answers. Never waits for a look. */
		FSetupSnapshot Snapshot() const;

		/** These are done on the thread, at once. */
		void Install(EProgram Program);
		void Update(EProgram Program);
		void Stop(EProgram Program);

		/** One look, on the calling thread. */
		void Look();

		/** Ends the thread. Installs go on by themselves. */
		void Shutdown();

		// Changed by tests only.
		double WatchSeconds = 3.0;
		double RoundSeconds = 2.0;

	private:
		enum class EOrder : uint8 { Install, Update, Stop };
		void Order(EProgram Program, EOrder What);
		void EnsureThread();
		void Run();

		FInstaller& Installer;
		FSources Sources;

		FCriticalSection LookLock;                    // one look at a time
		TMap<EProgram, FString> StartProblems;        // only used in a look
		TSet<EProgram> Updates;                       // whose last run was an update; only used in a look

		mutable FCriticalSection Lock;                // guards the members below
		FSetupSnapshot Latest;
		TMap<EProgram, FString> Overrides;
		TArray<TPair<EProgram, EOrder>> Orders;
		double WatchedUntil = 0.0;
		bool bQuit = false;

		FEventRef Wake{ EEventMode::AutoReset };
		TUniquePtr<FThread> Thread;
	};
}
