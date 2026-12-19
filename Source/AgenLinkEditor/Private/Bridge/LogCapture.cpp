#include "Bridge/LogCapture.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"

namespace
{
	const TCHAR* const LogCaptureTypes[] = { TEXT("error"), TEXT("warning"), TEXT("log") };
}

FAgenLogCapture& FAgenLogCapture::Get()
{
	static FAgenLogCapture Capture;
	return Capture;
}

FAgenLogCapture::~FAgenLogCapture()
{
	Stop();
}

void FAgenLogCapture::Start()
{
	if (!bStarted && GLog != nullptr)
	{
		GLog->AddOutputDevice(this);
		bStarted = true;
	}
}

void FAgenLogCapture::Stop()
{
	if (bStarted && GLog != nullptr)
	{
		GLog->RemoveOutputDevice(this);
	}
	bStarted = false;
}

void FAgenLogCapture::Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category)
{
	const ELogVerbosity::Type Level = ELogVerbosity::Type(Verbosity & ELogVerbosity::VerbosityMask);
	if (Text == nullptr || Level == ELogVerbosity::NoLogging || Verbosity == ELogVerbosity::SetColor)
	{
		return;
	}
	const int32 Kind = Level <= ELogVerbosity::Error ? 0 : Level == ELogVerbosity::Warning ? 1 : 2;
	FAgenLogEntry Entry;
	Entry.Type = LogCaptureTypes[Kind];
	Entry.Category = Category.ToString();
	Entry.Message = FString(Text).Left(4000);

	FScopeLock Scope(&Lock);
	Entry.Sequence = ++LastSequence;
	FRing& Ring = Rings[Kind];
	if (Ring.Entries.Num() < Capacity)
	{
		Ring.Entries.Add(MoveTemp(Entry));
	}
	else
	{
		Ring.Entries[Ring.Next] = MoveTemp(Entry);
		Ring.Next = (Ring.Next + 1) % Capacity;
	}
}

TArray<FAgenLogEntry> FAgenLogCapture::Snapshot(const FString& Type, int32 Max) const
{
	TArray<FAgenLogEntry> Result;
	{
		FScopeLock Scope(&Lock);
		for (int32 Kind = 0; Kind < 3; ++Kind)
		{
			if (Type == TEXT("all") || Type == LogCaptureTypes[Kind])
			{
				Result.Append(Rings[Kind].Entries);
			}
		}
	}
	Result.Sort([](const FAgenLogEntry& A, const FAgenLogEntry& B) { return A.Sequence < B.Sequence; });
	if (Result.Num() > Max)
	{
		Result.RemoveAt(0, Result.Num() - FMath::Max(Max, 0));
	}
	return Result;
}
