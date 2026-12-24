#pragma once

#include "CoreMinimal.h"
#include "Setup/SetupList.h"
#include "Setup/Versions.h"

namespace AgenUnLink
{
	/** The quiet line in the chat about an AI program that is out of date. */
	struct FUpdateCard
	{
		FString Text;
		FString Version;   // the newest one, which "Not now" remembers
		FString Command;   // what to type in a terminal; empty = AgenUnLink can update it
	};

	/**
	 * Unset when there is nothing to show: not clearly behind, hidden with "Not now" for this version, or nothing useful to
	 * offer. bAsked, when the user wants to see it, lifts the first two.
	 */
	AGENUNLINKCORE_API TOptional<FUpdateCard> BuildUpdateCard(EProgram Program, EAge Age, const FString& Installed, const FLatestVersion& Latest, bool bCanUpdate, const FString& Command, const FString& NotNow, bool bAsked);

	/**
	 * Updating one AI program from the chat: wait until no reply is running, pause the chat if it uses the program, run the
	 * update, start the chat again whatever happened, and see whether the version changed.
	 */
	class AGENUNLINKCORE_API FUpdateFlow
	{
	public:
		enum class EStep : uint8 { Idle, WaitingForReply, Installing, Checking, Done, Failed, Blocked };

		/** Everything it touches. All have to be set. */
		struct FPorts
		{
			TFunction<bool()> ReplyRunning;
			TFunction<bool()> ChatUsesIt;
			TFunction<bool()> TerminalRunsIt;      // the user's to close, never ours
			TFunction<void()> Pause;
			TFunction<void()> Restart;
			TFunction<void()> Install;
			TFunction<EInstallState()> RunState;
			TFunction<FString()> Installed;        // the version; empty while it is being read
			TFunction<FString()> Reason;           // why the run failed
			TFunction<double()> Now;               // seconds
		};

		void Begin(FPorts InPorts, const FString& InName, const FString& InBefore);
		/** One small step. To be called again and again while IsBusy(). */
		void Tick();

		bool IsBusy() const { return Step == EStep::WaitingForReply || Step == EStep::Installing || Step == EStep::Checking; }
		EStep GetStep() const { return Step; }
		/** What to tell the user now, also once it is over. */
		FString Text() const;

		double CheckSeconds = 90.0;   // for the new version to show

	private:
		void Resume();
		void Finish(bool bOk, const FString& Detail);

		FPorts Ports;
		EStep Step = EStep::Idle;
		FString Name;
		FString Before;
		FString Message;
		bool bPaused = false;
		double CheckUntil = 0.0;
	};
}
