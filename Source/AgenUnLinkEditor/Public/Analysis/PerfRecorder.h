#pragma once

#include "Analysis/PerfAssessment.h"
#include "Analysis/PerfSession.h"
#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** Records frame times, draw calls and memory while Play-In-Editor runs. Game thread. */
	class AGENUNLINKEDITOR_API FPerfRecorder
	{
	public:
		static FPerfRecorder& Get();

		/** Called by the module. */
		void Startup();
		void Shutdown();

		FPerfSession& Session() { return Recording; }
		/** The most expensive parts of the game thread in the last recording, largest first. They overlap: one can contain another. */
		const TArray<FPerfTopCost>& TopCosts() const { return Costs; }

		/** Records every play session until it ends. Lasts as long as the editor runs. */
		bool bAutoRecord = false;

	private:
		void OnEndFrame();
		/** Switches the engine's own measuring of the group "stat game" on or off. */
		void MeasureCosts(bool bOn);
		void ReadCosts();

		FPerfSession Recording;
		FDelegateHandle EndFrame;
		FDelegateHandle Throttling;
		double LastTime = 0.0;
		bool bWasPlaying = false;
		bool bMeasuring = false;
		bool bOwnsGroup = false;   // switched on here, not by the user
		int32 CostFrames = 0;
		TMap<FString, double> CostSums;
		TArray<FPerfTopCost> Costs;
	};
}
