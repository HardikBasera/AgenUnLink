#pragma once

#include "Async/Future.h"
#include "CoreMinimal.h"
#include "Setup/Versions.h"
#include <atomic>

class FJsonObject;

namespace AgenUnLink
{
	struct FVersionAnswer
	{
		EAge Age = EAge::Unknown;
		FString Exe;         // where the program was found
		FString Installed;   // its version; empty while it is being read again
		FLatestVersion Latest;
	};

	/**
	 * Once a day, on a thread of its own, finds out which installed AI programs are out of date. The answers are in one file for
	 * this Windows user, shared by all editors. Failures are silent: offline, or a web page instead of data, keeps the last answer.
	 * The requests are plain downloads of the makers' public files; nothing about the user or the project is sent. Usable from any
	 * thread.
	 */
	class AGENUNLINKEDITOR_API FVersionCheck
	{
	public:
		/** Where the answers come from. Called on the thread. Tests put stand-ins here. */
		struct FSources
		{
			/** The text at an address; empty on any failure, and soon after bQuit is set. */
			TFunction<FString(const FString& Url, const std::atomic<bool>& bQuit)> Fetch;
			TFunction<FString(const FString& Exe)> ReadVersion;
			/** Where a program is installed, without a look at any setting. */
			TFunction<FString(EProgram)> Locate;
		};

		FVersionCheck(const FString& InFile, FSources InSources);
		~FVersionCheck();
		UE_NONCOPYABLE(FVersionCheck);

		/** Somebody has to load the HTTP module before the first check. */
		static FVersionCheck& Get();

		/**
		 * Starts a check when the last one, of any editor, was 24 hours ago or more. Never waits. An AI with a path of its own in
		 * PathOverrides is left out: the setting may come with the project, and this starts programs without being asked.
		 */
		void RunIfDue(const TMap<EProgram, FString>& PathOverrides, FDateTime NowUtc = FDateTime::UtcNow());

		/** The last answer. Never waits and never asks the network; reads a changed program's version again on the thread. */
		FVersionAnswer For(EProgram Program);

		/** The version of AgenUnLink that is out, when it is newer than Installed; else empty. */
		FString NewerPlugin(const FString& Installed);

		/** Waits for what is running. */
		void Wait();
		/** Ends what is running; nothing starts afterwards. */
		void Shutdown();

		// Changed by tests only.
		double FileCheckSeconds = 5.0;

	private:
		/** With Lock held. */
		void Load();
		void Save();
		bool StartJob(TUniqueFunction<void()> Work);

		void Check(FDateTime NowUtc);
		TSharedPtr<FJsonObject> CheckProgram(EProgram Program, const FString& Exe, const TSharedPtr<FJsonObject>& Old) const;

		const FString File;
		const FSources Sources;
		std::atomic<bool> bQuit = false;

		FCriticalSection Lock;               // guards the members below
		TSharedPtr<FJsonObject> Known;
		double LookedAt = -1.0;
		TMap<EProgram, TPair<double, FString>> Stamps;
		TMap<EProgram, FString> Overrides;
		TFuture<void> Job;
	};
}
