#include "Analysis/PerfAssessment.h"
#include "Analysis/AuditRules.h"

namespace AgenUnLink
{
	TArray<FPerfVerdict> BuildPerfVerdicts(const FPerfReport& Stats, const FPerfTopCost* TopCpuCost)
	{
		TArray<FPerfVerdict> Out;
		// The verdict must agree with the number it shows.
		const auto Avg = [&Stats](EPerfCounter Counter) { return FCString::Atod(*FormatDecimal(Stats.Get(Counter).Avg, 2)); };
		const auto Has = [&Stats](EPerfCounter Counter) { return Stats.Get(Counter).bHasSamples; };
		const auto Add = [&Out](const TCHAR* Severity, FString Text) { Out.Add({ Severity, MoveTemp(Text) }); };

		const double Ms = Avg(EPerfCounter::FrameMs);
		if (Has(EPerfCounter::FrameMs) && Ms > 0.0)
		{
			const FString Frame = FString::Printf(TEXT("Frame time %s ms avg (\u2248%s fps) \u2014 "), *FormatDecimal(Ms), *FormatDecimal(1000.0 / Ms, 0));
			if (Ms <= PerfBudgets::FrameMs72Hz)
			{
				Add(TEXT("ok"), Frame + TEXT("within the 72 Hz mobile-VR budget (13.9 ms)."));
			}
			else if (Ms <= PerfBudgets::FrameMs60Fps)
			{
				Add(TEXT("warn"), Frame + TEXT("misses the 72 Hz VR budget (13.9 ms) but holds 60 fps. On-device will be slower than the editor."));
			}
			else
			{
				Add(TEXT("critical"), Frame + TEXT("over the 60 fps budget (16.7 ms); the level needs optimization before shipping on mobile/VR."));
			}

			const double P95 = FCString::Atod(*FormatDecimal(Stats.Get(EPerfCounter::FrameMs).P95, 2));
			if (P95 > Ms * PerfBudgets::FrameSpikeRatio)
			{
				Add(TEXT("warn"), FString::Printf(TEXT("Frame pacing is spiky: p95 %s ms vs %s ms avg \u2014 players feel this as stutter. Usual causes: GC spikes, asset loads, spawn bursts."), *FormatDecimal(P95), *FormatDecimal(Ms)));
			}
			else
			{
				Add(TEXT("ok"), TEXT("Frame pacing is steady (p95 close to the average) \u2014 no stutter signature."));
			}

			if (Ms > PerfBudgets::FrameMs72Hz && TopCpuCost != nullptr && !TopCpuCost->Name.IsEmpty())
			{
				Add(TEXT("info"), FString::Printf(TEXT("Biggest CPU cost: %s (~%s ms of the frame) \u2014 start optimizing there."), *TopCpuCost->Name, *FormatDecimal(TopCpuCost->AvgMs, 3)));
			}
		}

		const double Gpu = Avg(EPerfCounter::GpuFrameMs);
		if (Has(EPerfCounter::GpuFrameMs) && Gpu > 0.0)
		{
			const FString Frame = FString::Printf(TEXT("GPU frame %s ms avg \u2014 "), *FormatDecimal(Gpu));
			if (Gpu > PerfBudgets::FrameMs60Fps)
			{
				Add(TEXT("critical"), Frame + TEXT("GPU-bound past the 60 fps budget; reduce overdraw, resolution, or shader cost."));
			}
			else if (Gpu > PerfBudgets::FrameMs72Hz)
			{
				Add(TEXT("warn"), Frame + TEXT("over the 72 Hz VR budget on the editor GPU; expect worse on the device GPU."));
			}
			else
			{
				Add(TEXT("ok"), Frame + TEXT("within budget on the editor GPU (device GPUs are weaker; verify on device)."));
			}
		}

		if (Has(EPerfCounter::DrawCalls))
		{
			const double Draws = Avg(EPerfCounter::DrawCalls);
			const FString Calls = FormatDecimal(Draws, 0) + TEXT(" draw calls avg \u2014 ");
			if (Draws >= PerfBudgets::DrawCallsCritical)
			{
				Add(TEXT("critical"), Calls + TEXT("far past the ~150 mobile budget. Merge actors, use instanced static meshes, and share materials."));
			}
			else if (Draws >= PerfBudgets::DrawCallsWarn)
			{
				Add(TEXT("warn"), Calls + TEXT("above the ~150 comfortable mobile budget; instancing and merged meshes would claw this back."));
			}
			else
			{
				Add(TEXT("ok"), Calls + TEXT("comfortable for mobile (CPU submit cost starts to hurt around 150)."));
			}
		}

		if (Has(EPerfCounter::Triangles))
		{
			const double Triangles = Avg(EPerfCounter::Triangles);
			const FString Drawn = FormatThousands(FCString::Atoi64(*FormatDecimal(Triangles, 0))) + TEXT(" triangles rendered per frame \u2014 ");
			switch (Classify(int64(Triangles), AuditThresholds::LevelTriWarn, AuditThresholds::LevelTriCritical))
			{
			case EAuditSeverity::Critical: Add(TEXT("critical"), Drawn + TEXT("well past the 500,000 mobile budget; decimate, add LODs, or cull.")); break;
			case EAuditSeverity::Warn: Add(TEXT("warn"), Drawn + TEXT("above the 500,000 comfortable mobile budget; LODs and occlusion culling would help.")); break;
			default: Add(TEXT("ok"), Drawn + TEXT("within the mobile budget (500,000).")); break;
			}
		}
		return Out;
	}

	FString PerfSummary(const TArray<FPerfVerdict>& Verdicts)
	{
		int32 Critical = 0;
		int32 Warnings = 0;
		for (const FPerfVerdict& Verdict : Verdicts)
		{
			Critical += Verdict.Severity.Equals(TEXT("critical"), ESearchCase::CaseSensitive) ? 1 : 0;
			Warnings += Verdict.Severity.Equals(TEXT("warn"), ESearchCase::CaseSensitive) ? 1 : 0;
		}
		if (Critical > 0)
		{
			return FString::Printf(TEXT("Verdict: NOT optimized \u2014 %d critical and %d warning signal(s). Editor numbers are optimistic; on-device it will be worse."), Critical, Warnings);
		}
		return Warnings > 0 ? FString::Printf(TEXT("Verdict: mostly healthy, with %d thing(s) worth improving."), Warnings)
			: FString(TEXT("Verdict: this sample looks well optimized for mobile/VR."));
	}
}
