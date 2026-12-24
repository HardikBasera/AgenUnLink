#include "Analysis/PerfStats.h"
#include "Dom/JsonObject.h"
#include <cmath>

namespace AgenUnLink
{
	const TCHAR* PerfCounterKey(EPerfCounter Counter)
	{
		static const TCHAR* const Keys[PerfCounterCount] = { TEXT("frameMs"), TEXT("gameThreadMs"), TEXT("renderThreadMs"), TEXT("gpuFrameMs"), TEXT("drawCalls"), TEXT("triangles"), TEXT("usedMemoryMB") };
		return int32(Counter) < PerfCounterCount ? Keys[int32(Counter)] : TEXT("");
	}

	FString FormatDecimal(double Value, int32 MaxDecimals)
	{
		const int32 Wanted = FMath::Clamp(MaxDecimals, 0, 3);
		const double Size = FMath::IsFinite(Value) ? FMath::Abs(Value) : 0.0;
		FString Out;
		if (Size >= 1e15)
		{
			Out = FString::Printf(TEXT("%.0f"), Size);
		}
		else
		{
			// Rounds the 15 digits a double has for certain, so that 2.675 becomes 2.68 although it is stored a little smaller.
			static constexpr int64 Powers[] = { 1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000, 1000000000, 10000000000, 100000000000, 1000000000000, 10000000000000, 100000000000000, 1000000000000000 };
			int32 IntDigits = 1;
			while (IntDigits < 15 && Size >= double(Powers[IntDigits]))
			{
				++IntDigits;
			}
			const int32 Kept = 15 - IntDigits;
			const int64 All = std::llround(Size * double(Powers[Kept]));
			const int32 Decimals = FMath::Min(Kept, Wanted);
			const int64 Rounded = Kept > Wanted ? (All + 5 * Powers[Kept - Wanted - 1]) / Powers[Kept - Wanted] : All;
			Out = FString::Printf(TEXT("%lld"), Rounded / Powers[Decimals]);
			if (Decimals > 0)
			{
				FString Fraction = FString::Printf(TEXT("%lld"), Rounded % Powers[Decimals]);
				Fraction = FString::ChrN(Decimals - Fraction.Len(), TEXT('0')) + Fraction;
				while (Fraction.EndsWith(TEXT("0"), ESearchCase::CaseSensitive))
				{
					Fraction.LeftChopInline(1);
				}
				if (!Fraction.IsEmpty())
				{
					Out += TEXT(".") + Fraction;
				}
			}
		}
		return Value < 0.0 && Out != TEXT("0") ? TEXT("-") + Out : Out;
	}

	TSharedRef<FJsonObject> PerfReportToJson(const FPerfReport& Report)
	{
		const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetNumberField(TEXT("framesSampled"), Report.FramesSampled);
		for (int32 Index = 0; Index < PerfCounterCount; ++Index)
		{
			const FPerfCounterStats& Stats = Report.Counters[Index];
			if (!Stats.bHasSamples)
			{
				continue;
			}
			const TSharedRef<FJsonObject> One = MakeShared<FJsonObject>();
			// As text: the writer would print 0.1 with 17 digits.
			const auto Set = [&One](const TCHAR* Key, double Value) { One->SetField(Key, MakeShared<FJsonValueNumberString>(FormatDecimal(Value, 2))); };
			Set(TEXT("min"), Stats.Min);
			Set(TEXT("avg"), Stats.Avg);
			Set(TEXT("p95"), Stats.P95);
			Set(TEXT("max"), Stats.Max);
			Out->SetObjectField(PerfCounterKey(EPerfCounter(Index)), One);
		}
		return Out;
	}

	void FPerfStats::Reset()
	{
		*this = FPerfStats();
	}

	bool FPerfStats::BeginFrame()
	{
		bSampling = WarmupLeft == 0;
		if (bSampling)
		{
			++NumFrames;
		}
		else
		{
			--WarmupLeft;
		}
		return bSampling;
	}

	void FPerfStats::AddSample(EPerfCounter Counter, double Value)
	{
		if (bSampling && FMath::IsFinite(Value) && int32(Counter) < PerfCounterCount)
		{
			Samples[int32(Counter)].Add(Value);
		}
	}

	int32 FPerfStats::GetFramesSampled() const
	{
		return NumFrames;
	}

	int32 FPerfStats::GetSampleCount(EPerfCounter Counter) const
	{
		return int32(Counter) < PerfCounterCount ? Samples[int32(Counter)].Num() : 0;
	}

	FPerfReport FPerfStats::BuildReport() const
	{
		const auto Round = [](double Value) { return FCString::Atod(*FormatDecimal(Value, 2)); };
		FPerfReport Out;
		Out.FramesSampled = NumFrames;
		for (int32 Index = 0; Index < PerfCounterCount; ++Index)
		{
			TArray<double> Sorted = Samples[Index];
			if (Sorted.IsEmpty())
			{
				continue;
			}
			Sorted.Sort();
			double Sum = 0.0;
			for (const double Value : Sorted)
			{
				Sum += Value;
			}
			const int32 Num = Sorted.Num();
			Out.Counters[Index] = { true, Round(Sorted[0]), Round(Sum / Num), Round(Sorted[FMath::Min(Num - 1, int32(Num * 0.95))]), Round(Sorted.Last()) };
		}
		return Out;
	}
}
