#include "Chat/ChatUndo.h"

#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/Transactor.h"
#include "Ops/OpsCommon.h"
#include "Selection.h"

namespace AgenUnLink
{
	namespace
	{
		/** The transactions that can be undone, without those that were undone already. */
		int32 ChatUndoApplied()
		{
			return GEditor != nullptr && GEditor->Trans != nullptr ? GEditor->Trans->GetQueueLength() - GEditor->Trans->GetUndoCount() : 0;
		}

		/** Clicking on things is in the undo history too, but changes nothing. */
		bool ChatUndoOnlySelects(const FTransaction& Transaction)
		{
			TArray<UObject*> Objects;
			Transaction.GetTransactionObjects(Objects);
			for (const UObject* Object : Objects)
			{
				if (Object != nullptr && !Object->IsA<USelection>() && Object->GetClass()->GetFName() != TEXT("TypedElementSelectionSet"))
				{
					return false;
				}
			}
			return true;
		}
	}

	FChatUndo& FChatUndo::Get()
	{
		static FChatUndo Undo;
		return Undo;
	}

	void FChatUndo::Begin(const FString& InTurn)
	{
		Turn = InTurn;
		Blocked.Reset();
		Ours.Reset();
		Expected = 0;
		bRecording = true;
		const int32 Applied = ChatUndoApplied();
		Start = Applied > 0 ? GEditor->Trans->GetTransaction(Applied - 1)->GetId() : FGuid();
	}

	void FChatUndo::End()
	{
		if (bRecording)
		{
			bRecording = false;
			Expected = Walk().Ours;
		}
	}

	void FChatUndo::Clear()
	{
		*this = FChatUndo();
	}

	void FChatUndo::NoteToolTransaction()
	{
		if (bRecording && GUndo != nullptr && GEditor != nullptr && GEditor->Trans != nullptr && GEditor->Trans->GetQueueLength() > 0)
		{
			Ours.Add(GEditor->Trans->GetTransaction(GEditor->Trans->GetQueueLength() - 1)->GetId());
		}
	}

	void FChatUndo::NoteCommand(const FString& Command, const FJsonObject& Params)
	{
		if (!bRecording || !Blocked.IsEmpty())
		{
			return;
		}
		FString Action;
		Params.TryGetStringField(TEXT("action"), Action);
		if (Command == TEXT("execute_code") || Command == TEXT("execute_console_command"))
		{
			Blocked = TEXT("This reply ran code or a console command, which can't always be undone.");
		}
		else if (Command == TEXT("manage_level") && Action != TEXT("save"))
		{
			Blocked = TEXT("This reply opened a different level.");
		}
	}

	FChatUndo::FWalk FChatUndo::Walk() const
	{
		FWalk Out;
		for (int32 Index = ChatUndoApplied() - 1; Index >= 0; --Index)
		{
			const FTransaction& Transaction = *GEditor->Trans->GetTransaction(Index);
			if (Transaction.GetId() == Start)
			{
				Out.bStartFound = true;
				return Out;
			}
			++Out.All;
			if (Ours.Contains(Transaction.GetId()))
			{
				++Out.Ours;
			}
			else if (!ChatUndoOnlySelects(Transaction))
			{
				Out.bForeign = true;
			}
		}
		Out.bStartFound = !Start.IsValid();
		return Out;
	}

	bool FChatUndo::Offers(const FString& InTurn) const
	{
		return !Turn.IsEmpty() && InTurn == Turn && !bRecording && (Expected > 0 || !Blocked.IsEmpty());
	}

	FString FChatUndo::WhyNot() const
	{
		if (!Blocked.IsEmpty())
		{
			return Blocked;
		}
		if (IsPlayingOrStarting())
		{
			return TEXT("Stop the game to undo these changes.");
		}
		const FWalk Now = Walk();
		if (Now.bForeign)
		{
			return TEXT("Something has been changed since, so undoing here could undo your own work.");
		}
		if (GEditor != nullptr && GEditor->Trans != nullptr && GEditor->Trans->GetUndoCount() > 0)
		{
			return TEXT("You've used Undo since this reply. Carry on with Ctrl+Z.");
		}
		if (!Now.bStartFound || Now.Ours != Expected || Expected == 0)
		{
			return TEXT("Unreal's undo history was cleared since this reply.");
		}
		return FString();
	}

	bool FChatUndo::Run()
	{
		if (!Offers(Turn) || !WhyNot().IsEmpty())
		{
			return false;
		}
		const int32 Count = Walk().All;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			if (!GEditor->UndoTransaction())
			{
				Blocked = TEXT("Unreal couldn't undo everything. Carry on with Ctrl+Z.");
				return false;
			}
		}
		Undone.Add(Turn);
		Turn.Reset();
		bUntold = true;
		return true;
	}

	FString FChatUndo::TakeNews()
	{
		if (!bUntold)
		{
			return FString();
		}
		bUntold = false;
		return TEXT("The user pressed \"Undo level changes\": the level edits from your previous reply were reverted. Files were not.");
	}
}
