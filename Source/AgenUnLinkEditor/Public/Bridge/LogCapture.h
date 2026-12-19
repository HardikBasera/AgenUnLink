#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Misc/OutputDevice.h"

struct FAgenLogEntry
{
	FString Type;      // error, warning or log
	FString Category;
	FString Message;
	int64 Sequence = 0;
};

/** Keeps the newest 500 entries of each type of the Output Log, so that chatter does not push out the errors. Any thread. */
class AGENUNLINKEDITOR_API FAgenLogCapture : public FOutputDevice
{
public:
	static constexpr int32 Capacity = 500;

	static FAgenLogCapture& Get();

	virtual ~FAgenLogCapture() override;

	/** Starts and stops listening to the Output Log. */
	void Start();
	void Stop();

	/** The newest Max entries of Type (all, error, warning, log), oldest first. */
	TArray<FAgenLogEntry> Snapshot(const FString& Type, int32 Max) const;

	using FOutputDevice::Serialize;
	virtual void Serialize(const TCHAR* Text, ELogVerbosity::Type Verbosity, const FName& Category) override;
	virtual bool CanBeUsedOnAnyThread() const override { return true; }
	virtual bool CanBeUsedOnMultipleThreads() const override { return true; }

private:
	struct FRing
	{
		TArray<FAgenLogEntry> Entries;
		int32 Next = 0;   // where the oldest entry is once the ring is full
	};

	mutable FCriticalSection Lock;
	FRing Rings[3];
	int64 LastSequence = 0;
	bool bStarted = false;
};
