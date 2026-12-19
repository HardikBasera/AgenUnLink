#include "Bridge/GameThreadQueue.h"
#include "Algo/BinarySearch.h"
#include "HAL/PlatformTime.h"
#include "Misc/CoreDelegates.h"
#include "Misc/ScopeLock.h"

FAgenGameThreadQueue& FAgenGameThreadQueue::Get()
{
	static FAgenGameThreadQueue Instance;
	return Instance;
}

FAgenGameThreadQueue::FAgenGameThreadQueue()
	: LastPumpSeconds(FPlatformTime::Seconds())
{
}

FAgenGameThreadQueue::~FAgenGameThreadQueue()
{
	UnbindEndFrame();
	Refuse();
	DiscardQueued();
}

void FAgenGameThreadQueue::Start()
{
	check(IsInGameThread());
	bAccepting.store(true);
	if (EndFrameHandle.IsValid())
	{
		return;
	}
	// Not a core-ticker delegate. Work can reach engine code that ticks the core ticker (material baking, HLOD
	// builds, the source control submit dialog); FTSTicker::Tick would then meet this queue's own ticker element
	// while it is still executing, which is a fatal check. At the end of the frame no ticker element is executing.
	EndFrameHandle = FCoreDelegates::OnEndFrame.AddRaw(this, &FAgenGameThreadQueue::PumpAtEndFrame);
}

void FAgenGameThreadQueue::Stop()
{
	check(IsInGameThread());
	UnbindEndFrame();
	// Refusing before discarding: nothing can be queued behind the discard.
	Refuse();
	DiscardQueued();
}

void FAgenGameThreadQueue::Enqueue(TUniqueFunction<void()> Work)
{
	Push([Work = MoveTemp(Work)](bool bInvoke) mutable
	{
		if (bInvoke)
		{
			Work();
		}
	});
}

TFuture<FString> FAgenGameThreadQueue::Run(TUniqueFunction<FString()> Work, TSharedRef<std::atomic<bool>> Cancelled)
{
	TPromise<FString> Promise;
	TFuture<FString> Future = Promise.GetFuture();
	// A promise destroyed without a value trips a check in the engine, so the item sets one on both paths.
	// A refusing queue discards the item inside Push(), so the future is then fulfilled before it is returned.
	Push([Promise = MoveTemp(Promise), Work = MoveTemp(Work), Cancelled = MoveTemp(Cancelled)](bool bInvoke) mutable
	{
		Promise.SetValue(bInvoke && !Cancelled->load() ? Work() : FString());
	});
	return Future;
}

void FAgenGameThreadQueue::RunAfter(float Seconds, TUniqueFunction<void()> Work)
{
	const double DueSeconds = FPlatformTime::Seconds() + FMath::Max(Seconds, 0.0f);
	FScopeLock Lock(&DelayedLock);
	// Read under the lock DiscardQueued() takes after the queue started refusing: work added before the discard
	// is dropped by it, and work that arrives later sees the refusing state here.
	if (!bAccepting.load())
	{
		return;
	}
	// After every entry that is due at the same time or earlier.
	const int32 InsertAt = Algo::UpperBoundBy(Delayed, DueSeconds, &FDelayed::DueSeconds);
	Delayed.Insert(FDelayed{ DueSeconds, MoveTemp(Work) }, InsertAt);
}

int32 FAgenGameThreadQueue::Pump(int32 MaxItems)
{
	check(IsInGameThread());

	// A call made by work that a Pump() further up the stack is running: that work returns before anything else runs.
	if (bPumping)
	{
		return 0;
	}
	TGuardValue<bool> PumpingGuard(bPumping, true);

	// What this call runs is settled before any work runs, so work queued by that work waits for the next pump.
	// An item is counted in Depth only after it is in Items, so the first Depth items were all queued before now.
	const int32 Limit = FMath::Min(MaxItems, Depth.load());
	TArray<TUniqueFunction<void()>> DueWork = TakeDueDelayed(FPlatformTime::Seconds());

	for (TUniqueFunction<void()>& Work : DueWork)
	{
		Work();
	}

	int32 Taken = 0;
	while (Taken < Limit)
	{
		FItem Item;
		// Fails before Limit is reached when a Stop() called by the work discarded the items first.
		if (!Items.Dequeue(Item))
		{
			break;
		}
		Depth.fetch_sub(1);
		++Taken;
		Item(true);
	}

	LastPumpSeconds.store(FPlatformTime::Seconds());
	return Taken;
}

double FAgenGameThreadQueue::MsSinceLastPump() const
{
	return (FPlatformTime::Seconds() - LastPumpSeconds.load()) * 1000.0;
}

int32 FAgenGameThreadQueue::QueueDepth() const
{
	// Zero while refusing, also while Stop() is still discarding. Otherwise below zero for an instant when
	// pumped work calls Stop() and Start(), and the Pump() running it then takes an item that another thread
	// has queued but not yet counted.
	return bAccepting.load() ? FMath::Max(Depth.load(), 0) : 0;
}

void FAgenGameThreadQueue::Push(FItem&& Item)
{
	{
		FScopeLock Lock(&PushLock);
		if (bAccepting.load())
		{
			Items.Enqueue(MoveTemp(Item));
			Depth.fetch_add(1);
			return;
		}
	}
	// Refusing. Discarded after the lock is released: a Run() item fulfils its promise here.
	Item(false);
}

void FAgenGameThreadQueue::Refuse()
{
	// Push() holds this lock from reading the state until its item is queued and counted. Once it is released
	// here, every push that saw the accepting state is complete, so DiscardQueued() finds its item, and every
	// later push is refused.
	FScopeLock Lock(&PushLock);
	bAccepting.store(false);
}

TArray<TUniqueFunction<void()>> FAgenGameThreadQueue::TakeDueDelayed(double NowSeconds)
{
	TArray<TUniqueFunction<void()>> DueWork;
	FScopeLock Lock(&DelayedLock);
	int32 DueCount = 0;
	while (DueCount < Delayed.Num() && Delayed[DueCount].DueSeconds <= NowSeconds)
	{
		DueWork.Add(MoveTemp(Delayed[DueCount].Work));
		++DueCount;
	}
	Delayed.RemoveAt(0, DueCount);
	return DueWork;
}

void FAgenGameThreadQueue::PumpAtEndFrame()
{
	Pump();
}

void FAgenGameThreadQueue::UnbindEndFrame()
{
	if (EndFrameHandle.IsValid())
	{
		FCoreDelegates::OnEndFrame.Remove(EndFrameHandle);
		EndFrameHandle.Reset();
	}
}

void FAgenGameThreadQueue::DiscardQueued()
{
	FItem Item;
	while (Items.Dequeue(Item))
	{
		Depth.fetch_sub(1);
		Item(false);
	}

	// Dropped work is destroyed after the lock is released: its destructor is not this queue's code.
	TArray<FDelayed> Dropped;
	{
		FScopeLock Lock(&DelayedLock);
		Dropped = MoveTemp(Delayed);
		Delayed.Reset();
	}
}
