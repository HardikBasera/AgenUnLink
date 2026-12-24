#include "Analysis/PerfRecorder.h"
#include "Dom/JsonObject.h"
#include "DynamicRHI.h"
#include "Editor.h"
#include "Engine/World.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/CoreDelegates.h"
#include "Ops/OpsCommon.h"
#include "RenderTimer.h"
#include "RHIStats.h"
#include "Stats/StatsCommand.h"
#include "Stats/StatsData.h"

namespace AgenUnLink
{
	FPerfRecorder& FPerfRecorder::Get()
	{
		static FPerfRecorder Instance;
		return Instance;
	}

	void FPerfRecorder::Startup()
	{
		EndFrame = FCoreDelegates::OnEndFrame.AddRaw(this, &FPerfRecorder::OnEndFrame);
	}

	void FPerfRecorder::Shutdown()
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrame);
		EndFrame.Reset();
		if (GEditor != nullptr)
		{
			GEditor->ShouldDisableCPUThrottlingDelegates.RemoveAll([this](const UEditorEngine::FShouldDisableCPUThrottling& Entry) { return Entry.GetHandle() == Throttling; });
		}
	}

	void FPerfRecorder::MeasureCosts(bool bOn)
	{
#if STATS
		if (bOn)
		{
			const FGameThreadStatsData* Latest = FLatestGameThreadStatsData::Get().Latest;
			bOwnsGroup = Latest == nullptr || !Latest->GroupNames.Contains(FName(TEXT("STATGROUP_Game")));
			if (bOwnsGroup)
			{
				UE::Stats::DirectStatsCommand(TEXT("stat Game -nodisplay"));
			}
			CostSums.Reset();
			CostFrames = 0;
		}
		else
		{
			if (bOwnsGroup)
			{
				// The command is a switch; without -nodisplay the groups the user asks for are drawn again.
				UE::Stats::DirectStatsCommand(TEXT("stat Game"));
			}
			Costs.Reset();
			// These contain all the others, so they would always come first and say nothing.
			static const TSet<FString> Totals = { TEXT("World Tick Time"), TEXT("Tick Time"), TEXT("GT Tickable Time") };
			for (const TPair<FString, double>& Sum : CostSums)
			{
				if (Totals.Contains(Sum.Key))
				{
					continue;
				}
				Costs.Add({ Sum.Key, Sum.Value / FMath::Max(CostFrames, 1) });
			}
			Costs.Sort([](const FPerfTopCost& A, const FPerfTopCost& B) { return A.AvgMs > B.AvgMs; });
			Costs.SetNum(FMath::Min(Costs.Num(), 8));
		}
#endif
		bMeasuring = bOn;
	}

	void FPerfRecorder::ReadCosts()
	{
#if STATS
		const FGameThreadStatsData* Latest = FLatestGameThreadStatsData::Get().Latest;
		const int32 Group = Latest != nullptr ? Latest->GroupNames.Find(FName(TEXT("STATGROUP_Game"))) : INDEX_NONE;
		if (Group == INDEX_NONE || !Latest->ActiveStatGroups.IsValidIndex(Group))
		{
			return;
		}
		++CostFrames;
		for (const FComplexStatMessage& Item : Latest->ActiveStatGroups[Group].FlatAggregate)
		{
			if (Item.NameAndInfo.GetFlag(EStatMetaFlags::IsCycle))
			{
				const FString Text = Item.GetDescription();
				const double Ms = FPlatformTime::ToMilliseconds64(Item.GetValue_Duration(EComplexStatField::IncAve));
				if (Ms > 0.0)
				{
					CostSums.FindOrAdd(Text.IsEmpty() ? Item.GetShortName().GetPlainNameString() : Text) += Ms;
				}
			}
		}
#endif
	}

	void FPerfRecorder::OnEndFrame()
	{
		const double Now = FPlatformTime::Seconds();
		const double FrameMs = (Now - LastTime) * 1000.0;
		LastTime = Now;
		if (GEditor == nullptr)
		{
			return;
		}
		if (!Throttling.IsValid())
		{
			// An editor in the background runs at a few frames per second, which would be all that gets measured.
			UEditorEngine::FShouldDisableCPUThrottling& Entry = GEditor->ShouldDisableCPUThrottlingDelegates.AddDefaulted_GetRef();
			Entry.BindLambda([this] { return Recording.IsArmed(); });
			Throttling = Entry.GetHandle();
		}
		const bool bPlaying = GEditor->PlayWorld != nullptr;
		if (bAutoRecord && bPlaying && !bWasPlaying && !Recording.IsArmed())
		{
			Recording.Arm(0, false);
		}
		bWasPlaying = bPlaying;
		if (bPlaying && GEditor->PlayWorld->IsPaused())
		{
			return;
		}
		if (Recording.IsArmed() && bPlaying && (!bMeasuring || Recording.GetFramesDone() == 0))
		{
			if (!bMeasuring)
			{
				MeasureCosts(true);
			}
			// Also when it was started again while it was running.
			CostSums.Reset();
			CostFrames = 0;
		}
		const bool bStop = Recording.Frame(bPlaying, [this, FrameMs](FPerfStats& Stats)
		{
			ReadCosts();
			const auto AddMs = [&Stats](EPerfCounter Counter, uint32 Cycles)
			{
				// 0 = not measured.
				if (Cycles > 0)
				{
					Stats.AddSample(Counter, FPlatformTime::ToMilliseconds(Cycles));
				}
			};
			Stats.AddSample(EPerfCounter::FrameMs, FrameMs);
			AddMs(EPerfCounter::GameThreadMs, GGameThreadTime);
			AddMs(EPerfCounter::RenderThreadMs, GRenderThreadTime);
			AddMs(EPerfCounter::GpuFrameMs, RHIGetGPUFrameCycles());
			if (GNumDrawCallsRHI[0] > 0)
			{
				Stats.AddSample(EPerfCounter::DrawCalls, GNumDrawCallsRHI[0]);
				Stats.AddSample(EPerfCounter::Triangles, GNumPrimitivesDrawnRHI[0]);
			}
			Stats.AddSample(EPerfCounter::UsedMemoryMB, double(FPlatformMemory::GetStats().UsedPhysical) / (1024.0 * 1024.0));
		});
		if (bMeasuring && !Recording.IsArmed())
		{
			MeasureCosts(false);
		}
		if (bStop)
		{
			FJsonObject Stop;
			Stop.SetStringField(TEXT("action"), TEXT("stop"));
			Ops::PlayMode(Stop);
		}
	}
}
