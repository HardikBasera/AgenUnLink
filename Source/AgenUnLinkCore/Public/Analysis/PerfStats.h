#pragma once
#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

class FJsonObject;

namespace AgenUnLink
{
	/** Report order. The numeric values index FPerfReport::Counters. */
	enum class EPerfCounter : uint8
	{
		FrameMs = 0,		// "frameMs"
		GameThreadMs = 1,	// "gameThreadMs"
		RenderThreadMs = 2,	// "renderThreadMs"
		GpuFrameMs = 3,		// "gpuFrameMs"
		DrawCalls = 4,		// "drawCalls"
		Triangles = 5,		// "triangles"
		UsedMemoryMB = 6	// "usedMemoryMB"
	};
	inline constexpr int32 PerfCounterCount = 7;

	/** Frames discarded at the start of every recording. */
	inline constexpr int32 PerfWarmupFrames = 5;

	/** JSON key of a counter; "" for a value outside the enum. */
	AGENUNLINKCORE_API const TCHAR* PerfCounterKey(EPerfCounter Counter);

	/** Value with at most MaxDecimals (clamped to 0..3) decimals, trailing zeros removed, "." as the separator (Behaviour 25). Pure. */
	AGENUNLINKCORE_API FString FormatDecimal(double Value, int32 MaxDecimals = 2);

	struct FPerfCounterStats
	{
		bool bHasSamples = false;
		double Min = 0.0;
		double Avg = 0.0;
		double P95 = 0.0;
		double Max = 0.0;
	};

	struct FPerfReport
	{
		int32 FramesSampled = 0;
		FPerfCounterStats Counters[PerfCounterCount];

		FPerfCounterStats& Get(EPerfCounter Counter) { return Counters[static_cast<int32>(Counter)]; }
		const FPerfCounterStats& Get(EPerfCounter Counter) const { return Counters[static_cast<int32>(Counter)]; }
	};

	/** {"framesSampled":N, "<key>":{"min","avg","p95","max"}, ...}; counters without samples are omitted (Behaviour 27). */
	AGENUNLINKCORE_API TSharedRef<FJsonObject> PerfReportToJson(const FPerfReport& Report);

	/** Accumulates per-frame counter readings. No locking: one thread calls it. */
	class AGENUNLINKCORE_API FPerfStats
	{
	public:
		/** Drops every sample; the next PerfWarmupFrames frames are warm-up again. */
		void Reset();

		/**
		 * Call once per recorded frame, before that frame's AddSample calls. Returns false for the first
		 * PerfWarmupFrames calls after construction or Reset (warm-up: the frame's samples are ignored);
		 * afterwards returns true and counts the frame.
		 */
		bool BeginFrame();

		/** Stores Value for the current frame. Ignored during warm-up, before the first BeginFrame, for a non-finite Value and for a Counter outside the enum. */
		void AddSample(EPerfCounter Counter, double Value);

		/** Number of BeginFrame calls that returned true. */
		int32 GetFramesSampled() const;

		/** Stored samples of Counter; 0 for a Counter outside the enum. */
		int32 GetSampleCount(EPerfCounter Counter) const;

		/** min / avg / p95 / max per counter that has samples, each rounded to two decimals (Behaviour 26). */
		FPerfReport BuildReport() const;

	private:
		int32 WarmupLeft = PerfWarmupFrames;
		int32 NumFrames = 0;
		bool bSampling = false;
		TArray<double> Samples[PerfCounterCount];
	};
}
