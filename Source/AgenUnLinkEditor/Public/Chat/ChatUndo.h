#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace AgenUnLink
{
	/**
	 * "Undo level changes" for the latest reply: takes back what the tools changed while the AI answered, with Unreal's own
	 * undo. It is only offered while the undo history since the start of that reply holds nothing but the tools' changes,
	 * so it never takes back the user's own work. Game thread only.
	 */
	class AGENUNLINKEDITOR_API FChatUndo
	{
	public:
		static FChatUndo& Get();

		/** The AI begins to answer message InTurn. */
		void Begin(const FString& InTurn);
		/** The reply is over. */
		void End();
		/** Another conversation: nothing to undo, and nothing to tell. */
		void Clear();

		/** A tool has just opened a transaction. */
		void NoteToolTransaction();
		/** A tool is about to run. */
		void NoteCommand(const FString& Command, const FJsonObject& Params);

		/** Whether the reply to InTurn is the latest one, is over, and changed something that undo is about. */
		bool Offers(const FString& InTurn) const;
		/** Why it cannot be undone right now, in words for the user; empty = it can. */
		FString WhyNot() const;
		bool WasUndone(const FString& InTurn) const { return Undone.Contains(InTurn); }

		/** Undoes it. False, with nothing changed, when WhyNot() has a reason. Redo brings it back. */
		bool Run();
		/** Once after an undo: what the AI has to be told with the next message. */
		FString TakeNews();

	private:
		struct FWalk
		{
			int32 All = 0;     // transactions since the reply began
			int32 Ours = 0;
			bool bForeign = false;
			bool bStartFound = false;
		};
		FWalk Walk() const;

		FString Turn;
		FString Blocked;
		FGuid Start;            // the newest transaction when the reply began; invalid = there was none
		TSet<FGuid> Ours;
		int32 Expected = 0;     // how many of them were there when the reply ended
		bool bRecording = false;
		bool bUntold = false;
		TSet<FString> Undone;
	};
}
