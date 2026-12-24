#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Setup/UpdateFlow.h"

namespace AgenUnLink
{
	class FChatSession;

	/**
	 * Tells the chat that its AI program is out of date, and updates it. Belongs to the editor like the session, so a chat
	 * that was paused for an update comes back also when the tab is closed. Game thread only.
	 */
	class AGENUNLINKEDITOR_API FChatUpdate
	{
	public:
		struct FFacts
		{
			EAge Age = EAge::Unknown;
			FString Installed;
			FLatestVersion Latest;
			bool bCanUpdate = false;
			FString Command;
		};
		struct FSources
		{
			TFunction<FFacts(EProgram)> Facts;
			/** What belongs to the program; the chat's side is added here. */
			TFunction<FUpdateFlow::FPorts(EProgram)> Ports;
		};
		enum class EShow : uint8 { Nothing, Offer, Command, Busy, Result };
		struct FShown
		{
			EShow What = EShow::Nothing;
			FString Text;
			FString Command;
		};

		static FChatUpdate& Get();

		FChatUpdate(FChatSession& InSession, FSources InSources);
		~FChatUpdate();
		UE_NONCOPYABLE(FChatUpdate);

		/** What to show above the message box. */
		FShown Shown() const;
		/** Whether to show the small "Update available", when nothing else says so. */
		bool HasLabel() const;
		bool IsBusy() const { return Flow.IsBusy(); }

		/** The user clicked the label. */
		void Ask() { bAsked = true; }
		void Begin();
		void NotNow();
		/** The user has read how it ended. */
		void Close();
		/** Done by itself while an update runs; tests call it. */
		void Tick() { Flow.Tick(); }
		void Shutdown();

	private:
		TOptional<FUpdateCard> Card() const;
		EProgram Program() const;

		FChatSession& Session;
		FSources Sources;
		FUpdateFlow Flow;
		bool bAsked = false;
		FTSTicker::FDelegateHandle TickHandle;
	};
}
