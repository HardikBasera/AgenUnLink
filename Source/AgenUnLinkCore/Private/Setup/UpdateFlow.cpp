#include "Setup/UpdateFlow.h"

namespace AgenUnLink
{
	TOptional<FUpdateCard> BuildUpdateCard(EProgram Program, EAge Age, const FString& Installed, const FLatestVersion& Latest, bool bCanUpdate, const FString& Command, const FString& NotNow, bool bAsked)
	{
		const bool bBehind = Age == EAge::Clearly || (bAsked && Age == EAge::Slightly);
		if (!bBehind || Latest.Version.IsEmpty() || (!bAsked && Latest.Version == NotNow) || (!bCanUpdate && Command.IsEmpty()))
		{
			return {};
		}
		FUpdateCard Card;
		Card.Text = OutdatedText(Program, Installed, Latest);
		Card.Version = Latest.Version;
		if (!bCanUpdate)
		{
			Card.Command = Command;
			Card.Text += TEXT(" To update it, run this in a terminal: ") + Command;
		}
		return Card;
	}

	void FUpdateFlow::Begin(FPorts InPorts, const FString& InName, const FString& InBefore)
	{
		if (IsBusy())
		{
			return;
		}
		Ports = MoveTemp(InPorts);
		Name = InName;
		Before = InBefore;
		Message.Reset();
		bPaused = false;
		if (Ports.TerminalRunsIt())
		{
			Step = EStep::Blocked;
			Message = Name + TEXT(" is running in the Terminal. Stop that session first, then update.");
			return;
		}
		Step = EStep::WaitingForReply;
		Tick();
	}

	void FUpdateFlow::Tick()
	{
		if (Step == EStep::WaitingForReply && !Ports.ReplyRunning())
		{
			if (Ports.ChatUsesIt())
			{
				Ports.Pause();
				bPaused = true;
			}
			Step = EStep::Installing;
			Ports.Install();
		}
		else if (Step == EStep::Installing)
		{
			const EInstallState Run = Ports.RunState();
			if (Run == EInstallState::Done)
			{
				// The program is free again: the chat comes back now, not after the version has been read.
				Resume();
				CheckUntil = Ports.Now() + CheckSeconds;
				Step = EStep::Checking;
			}
			else if (Run != EInstallState::Running)
			{
				Finish(false, Ports.Reason());
			}
		}
		else if (Step == EStep::Checking)
		{
			// Done only when the version really changed: a run can end well and leave the old program.
			const FString Installed = Ports.Installed();
			if (!Installed.IsEmpty() && Installed != Before)
			{
				Finish(true, Installed);
			}
			else if (Ports.Now() >= CheckUntil)
			{
				Finish(false, TEXT("The update finished, but the version didn't change."));
			}
		}
	}

	FString FUpdateFlow::Text() const
	{
		return Step == EStep::WaitingForReply ? TEXT("Updating ") + Name + TEXT(" as soon as this reply is finished.")
			: Step == EStep::Installing ? TEXT("Updating ") + Name + (bPaused ? TEXT(". The chat is paused until it's done.") : TEXT("."))
			: Step == EStep::Checking ? TEXT("Updated ") + Name + TEXT(". Reading its new version.")
			: Message;
	}

	void FUpdateFlow::Resume()
	{
		if (bPaused)
		{
			bPaused = false;
			Ports.Restart();
		}
	}

	void FUpdateFlow::Finish(bool bOk, const FString& Detail)
	{
		// Also after an update that failed or was stopped: the chat must not stay paused.
		Resume();
		Step = bOk ? EStep::Done : EStep::Failed;
		const FString Why = Detail.TrimStartAndEnd();
		Message = bOk ? Name + TEXT(" is now ") + Why + TEXT(".")
			: Name + TEXT(" didn't update.") + (Why.IsEmpty() ? FString() : TEXT(" ") + Why) + (Before.IsEmpty() ? FString() : TEXT(" Version ") + Before + TEXT(" is still there."));
	}
}
