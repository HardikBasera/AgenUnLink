#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"
#include "Containers/Queue.h"
#include "Delegates/IDelegateInstance.h"
#include "HAL/CriticalSection.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"

#include <atomic>

/**
 * Hands work from any thread to the game thread.
 *
 * Work is queued from any thread and runs, in the order it was queued, when the game thread calls Pump():
 * once per frame after Start(), or whenever a caller pumps by hand. A queue works without Start().
 *
 * A queue is accepting or refusing. It is accepting when constructed; Stop() makes it refusing and Start()
 * makes it accepting again. A refusing queue takes no work: see Enqueue(), Run() and RunAfter().
 */
class AGENUNLINKEDITOR_API FAgenGameThreadQueue
{
public:
	/** The process-wide queue. */
	static FAgenGameThreadQueue& Get();

	FAgenGameThreadQueue();

	/**
	 * Does what Stop() does. Nothing may be queuing work on another thread while the queue is destroyed, and a
	 * started queue is destroyed on the game thread.
	 */
	~FAgenGameThreadQueue();

	UE_NONCOPYABLE(FAgenGameThreadQueue);

	/**
	 * Game thread. Makes the queue accepting and pumps at the end of every engine frame
	 * (FCoreDelegates::OnEndFrame) from now on. Does nothing when already started.
	 */
	void Start();

	/**
	 * Game thread. Stops the per-frame pump, makes the queue refusing, then discards everything still queued:
	 * the future of each queued Run() item receives an empty string and its work is not invoked; queued
	 * Enqueue() and RunAfter() work is dropped. Work that another thread is queuing at the same moment is
	 * either discarded here or refused by the call that queues it; none is left behind.
	 * Safe to call when not started, and more than once.
	 */
	void Stop();

	/** Any thread. Queues Work for a later Pump(). A refusing queue drops Work instead. */
	void Enqueue(TUniqueFunction<void()> Work);

	/**
	 * Any thread. Queues Work for a later Pump() and returns a future for its result.
	 *
	 * The future is fulfilled exactly once: with what Work returns, or with an empty string, Work not being
	 * invoked, when *Cancelled is true at the moment the item is taken off the queue, or when the item is
	 * discarded by Stop() or the destructor. A refusing queue does not queue Work and never invokes it: the
	 * returned future already holds an empty string.
	 */
	TFuture<FString> Run(TUniqueFunction<FString()> Work, TSharedRef<std::atomic<bool>> Cancelled);

	/**
	 * Any thread. Runs Work during the first Pump() that happens at least Seconds later. Delayed work is not
	 * part of QueueDepth() and is not limited by Pump()'s MaxItems. A refusing queue drops Work instead.
	 */
	void RunAfter(float Seconds, TUniqueFunction<void()> Work);

	/**
	 * Game thread. Runs the delayed work that is due, then at most MaxItems of the items that were queued
	 * before this call started. Work queued by the work it runs waits for the next pump.
	 *
	 * Not re-entrant: a call made by work that a Pump() of this queue is running returns 0 at once. It runs
	 * nothing and leaves MsSinceLastPump() as it is.
	 *
	 * @return The number of items taken off the queue, at most MaxItems. A cancelled Run() item counts;
	 *         delayed work does not.
	 */
	int32 Pump(int32 MaxItems = 64);

	/** Any thread. Milliseconds since the latest Pump() ended; since construction when there has been none. */
	double MsSinceLastPump() const;

	/** Any thread. The number of queued items no Pump() has taken yet; 0 while refusing. Delayed work is not counted. */
	int32 QueueDepth() const;

private:
	/** A queued item. Called once: with true to do its work, with false to be discarded. */
	using FItem = TUniqueFunction<void(bool bInvoke)>;

	struct FDelayed
	{
		/** On the FPlatformTime::Seconds() clock. */
		double DueSeconds;
		TUniqueFunction<void()> Work;
	};

	/** Queues Item when accepting; otherwise discards it before returning. */
	void Push(FItem&& Item);
	void Refuse();
	TArray<TUniqueFunction<void()>> TakeDueDelayed(double NowSeconds);
	/** What Start() binds to FCoreDelegates::OnEndFrame. */
	void PumpAtEndFrame();
	void UnbindEndFrame();
	void DiscardQueued();

	TQueue<FItem, EQueueMode::Mpsc> Items;

	/** Held by Push() from reading bAccepting until its item is queued and counted, and by Refuse() while it changes bAccepting. */
	FCriticalSection PushLock;

	/** False between Stop() and the next Start(). */
	std::atomic<bool> bAccepting{ true };

	/** The number of items in Items. An item is counted just after it is queued, so the count never exceeds the content. */
	std::atomic<int32> Depth{ 0 };

	FCriticalSection DelayedLock;

	/** Sorted by DueSeconds; work with the same due time keeps the order it was added in. Guarded by DelayedLock. */
	TArray<FDelayed> Delayed;

	/** On the FPlatformTime::Seconds() clock: the end of the latest Pump(), or construction. */
	std::atomic<double> LastPumpSeconds;

	/** True while Pump() is running. Game thread only. */
	bool bPumping = false;

	/** The binding to FCoreDelegates::OnEndFrame. Valid between Start() and Stop(). Game thread only. */
	FDelegateHandle EndFrameHandle;
};
