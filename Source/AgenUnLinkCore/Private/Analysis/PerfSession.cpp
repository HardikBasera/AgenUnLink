#include "Analysis/PerfSession.h"

namespace AgenUnLink
{
	void FPerfSession::Arm(int32 TargetFrames, bool bInExitPlay)
	{
		Reset();
		Target = FMath::Max(TargetFrames, 0);
		bExitPlay = bInExitPlay;
		bArmed = true;
	}

	void FPerfSession::Reset()
	{
		*this = FPerfSession();
	}

	bool FPerfSession::Frame(bool bPlaying, TFunctionRef<void(FPerfStats&)> Read)
	{
		if (!bArmed)
		{
			return false;
		}
		if (!bPlaying)
		{
			if (bStarted)
			{
				Finish(Target > 0);
			}
			return false;
		}
		bStarted = true;
		if (Stats.BeginFrame())
		{
			Read(Stats);
		}
		if (Stats.GetFramesSampled() < (Target > 0 ? Target : MaxOpenFrames))
		{
			return false;
		}
		Finish(false);
		return bExitPlay;
	}

	void FPerfSession::Finish(bool bInPartial)
	{
		Report = Stats.BuildReport();
		bPartial = bInPartial;
		bDone = true;
		bArmed = false;
	}
}
