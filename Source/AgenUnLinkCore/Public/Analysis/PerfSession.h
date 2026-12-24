#pragma once

#include "Analysis/PerfStats.h"
#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** One performance recording: armed, then recording while the game plays, then done. No locking: one thread calls it. */
	class AGENUNLINKCORE_API FPerfSession
	{
	public:
		/** Longest recording without a target. */
		static constexpr int32 MaxOpenFrames = 100000;

		/** Starts over. TargetFrames 0 records until the game stops. */
		void Arm(int32 TargetFrames, bool bInExitPlay);
		/** Forgets everything. */
		void Reset();

		/** Call once per editor frame. Read stores the frame's values. True once, when the game should be stopped now. */
		bool Frame(bool bPlaying, TFunctionRef<void(FPerfStats&)> Read);

		bool IsArmed() const { return bArmed; }
		bool IsDone() const { return bDone; }
		/** The game stopped before the target was reached. */
		bool IsPartial() const { return bPartial; }
		int32 GetFramesDone() const { return Stats.GetFramesSampled(); }
		int32 GetFramesTarget() const { return Target; }
		/** Empty until IsDone(). */
		const FPerfReport& GetReport() const { return Report; }

	private:
		void Finish(bool bInPartial);

		FPerfStats Stats;
		FPerfReport Report;
		int32 Target = 0;
		bool bExitPlay = false;
		bool bArmed = false;
		bool bStarted = false;
		bool bDone = false;
		bool bPartial = false;
	};
}
