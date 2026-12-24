#pragma once
#include "CoreMinimal.h"
#include "Analysis/PerfStats.h"

namespace AgenUnLink
{
	namespace PerfBudgets
	{
		inline constexpr double FrameMs72Hz = 13.9;		// 72 Hz mobile-VR frame budget
		inline constexpr double FrameMs60Fps = 16.7;	// 60 fps frame budget
		inline constexpr double FrameSpikeRatio = 1.5;	// p95 > avg * this = stutter signature
		inline constexpr double DrawCallsWarn = 150.0;
		inline constexpr double DrawCallsCritical = 300.0;
	}

	/** One interpreted conclusion from a recording. */
	struct FPerfVerdict
	{
		FString Severity;	// "ok" | "info" | "warn" | "critical"
		FString Text;
	};

	/** The most expensive game-thread scope of a recording, when the recorder has one. */
	struct FPerfTopCost
	{
		FString Name;
		double AvgMs = 0.0;
	};

	/** Verdicts in the fixed order frame, pacing, top CPU cost, GPU, draw calls, triangles (Behaviour 28). Pure. */
	AGENUNLINKCORE_API TArray<FPerfVerdict> BuildPerfVerdicts(const FPerfReport& Stats, const FPerfTopCost* TopCpuCost = nullptr);

	/** One-line overall verdict: the worst severity wins (Behaviour 29). Pure. */
	AGENUNLINKCORE_API FString PerfSummary(const TArray<FPerfVerdict>& Verdicts);
}
