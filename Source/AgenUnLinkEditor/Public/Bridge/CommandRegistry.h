#pragma once

#include "CoreMinimal.h"
#include "Bridge/BridgeEnvelope.h"
#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/ValueOrError.h"

class FAgenGameThreadQueue;

/** What a command produces: the data object of an ok response, or the message of an error response. */
using FAgenResult = TValueOrError<TSharedRef<FJsonObject>, FString>;

/** A command that has its result when it returns. Params is valid only during the call. */
using FAgenHandler = TFunction<FAgenResult(const FJsonObject& Params)>;

/**
 * A command that may have its result later. Params is valid only during the call. Done, or a copy of it,
 * is called with the result: before the handler returns or at any later time. Only the first call counts.
 */
using FAgenAsyncHandler = TFunction<void(const FJsonObject& Params, TFunction<void(FAgenResult)> Done)>;

namespace AgenUnLink
{
	/** A game thread that has not pumped its queue for this many milliseconds is reported as not responsive. */
	inline constexpr int32 MainThreadStallMs = 2000;

	/** How long, in milliseconds, a caller waits for a command that has no wait budget of its own. */
	inline constexpr int32 DefaultWaitBudgetMs = 12000;

	// The engine's MakeValue and MakeError templates are named with :: on purpose: inside this namespace
	// MakeError is the envelope function of Bridge/BridgeEnvelope.h.

	/** The result of a command that succeeded with Data. */
	inline FAgenResult Ok(TSharedRef<FJsonObject> Data)
	{
		return ::MakeValue(MoveTemp(Data));
	}

	/** The result of a command that failed with Message. */
	inline FAgenResult Fail(FString Message)
	{
		return ::MakeError(MoveTemp(Message));
	}
}

/**
 * The bridge commands by name, and how a request becomes a response line.
 *
 * Command names are case-sensitive. ping is built in: it is answered without a handler, cannot be
 * registered, and is not part of Commands().
 *
 * Registering, unregistering, WaitBudgetMs(), Commands() and TryHandleOffGameThread() may be called from any
 * thread. Dispatch() and DispatchOnGameThread() are for the game thread only. No lock is held while a handler runs.
 */
class AGENUNLINKEDITOR_API FAgenCommandRegistry
{
public:
	/** The process-wide registry, bound to FAgenGameThreadQueue::Get(). */
	static FAgenCommandRegistry& Get();

	/** InQueue is the queue ping reports on; it must outlive the registry. */
	explicit FAgenCommandRegistry(FAgenGameThreadQueue& InQueue);

	UE_NONCOPYABLE(FAgenCommandRegistry);

	/**
	 * Registers Handler for Command, replacing what is registered under that name. WaitBudgetMs is how long
	 * a caller should wait for the response. Refused with a warning, changing nothing, when Command is ping
	 * or Handler is unset.
	 */
	void Register(const FString& Command, FAgenHandler Handler, int32 WaitBudgetMs = AgenUnLink::DefaultWaitBudgetMs);

	/** Register() for a command that completes through a callback. */
	void RegisterAsync(const FString& Command, FAgenAsyncHandler Handler, int32 WaitBudgetMs);

	/** Removes Command. Does nothing when it is not registered. */
	void Unregister(const FString& Command);

	/**
	 * Any thread. Answers ping and nothing else: for ping, fills OutResponse and returns true; for every other
	 * command returns false and leaves OutResponse alone. Reads only the thread-safe state of the queue, so
	 * ping is answered while the game thread is busy.
	 *
	 * Data: {"listenerAlive":true,"mainThreadResponsive":<bool>,"mainThreadIdleMs":<int>,"queueDepth":<int>,
	 * "verdict":"<text>"}. mainThreadIdleMs is the whole milliseconds since the queue was last pumped;
	 * mainThreadResponsive is whether that is below AgenUnLink::MainThreadStallMs. verdict is "ok" when
	 * responsive, otherwise "main thread has not ticked for <N> ms - the editor is busy, compiling, or showing
	 * a modal dialog".
	 */
	bool TryHandleOffGameThread(const AgenUnLink::FBridgeRequest& Req, FString& OutResponse) const;

	/**
	 * Game thread only. Calls Done exactly once with the response line: before returning for sync handlers,
	 * ping and unknown commands; for an async handler, when the handler's completion callback is first
	 * called, on the thread that calls it. Further calls of that callback are ignored. An async handler that
	 * never calls its completion callback leaves Done uncalled.
	 *
	 * Ok(Data) becomes MakeOk(Req.Id, Data), Fail(Message) becomes MakeError(Req.Id, Message), and a command
	 * that is not registered becomes MakeError(Req.Id, "Unknown command: <command>"). A handler gets an empty
	 * object when Req.Params is null.
	 */
	void Dispatch(const AgenUnLink::FBridgeRequest& Req, TFunction<void(const FString& ResponseLine)> Done);

	/**
	 * Game thread only. Dispatch() for callers that need the response line at once. For a command registered
	 * with RegisterAsync it does not run the handler and returns MakeError(Req.Id, "Command is asynchronous: <command>").
	 */
	FString DispatchOnGameThread(const AgenUnLink::FBridgeRequest& Req);

	/** The wait budget Command was registered with; AgenUnLink::DefaultWaitBudgetMs when it is not registered. */
	int32 WaitBudgetMs(const FString& Command) const;

	/** The registered command names, sorted ascending by character code. */
	TArray<FString> Commands() const;

private:
	struct FEntry
	{
		FString Command;
		/** Exactly one of Sync and Async is set. */
		FAgenHandler Sync;
		FAgenAsyncHandler Async;
		int32 WaitBudgetMs = AgenUnLink::DefaultWaitBudgetMs;
	};

	/** Adds Entry, replacing the entry of the same command, unless the registration has to be refused. */
	void Store(FEntry&& Entry);

	/** The entry of Command; null when it is not registered. */
	TSharedPtr<const FEntry> Find(const FString& Command) const;

	/** The index in Entries of Command's entry, or of where it would be inserted. The caller holds EntriesLock. */
	int32 LowerBound(const FString& Command) const;

	/** True when Entries[Index] is the entry of Command. The caller holds EntriesLock. */
	bool IsEntryOf(int32 Index, const FString& Command) const;

	/** Answers Req with Entry, the result of Find(Req.Command). */
	void DispatchTo(const TSharedPtr<const FEntry>& Entry, const AgenUnLink::FBridgeRequest& Req, TFunction<void(const FString& ResponseLine)> Done) const;

	FString MakePingResponse(const FString& Id) const;

	FAgenGameThreadQueue& Queue;
	/** AgenUnLink::ProjectRoot(), for ping, which is answered on any thread. */
	const FString ProjectFolder;

	mutable FCriticalSection EntriesLock;

	/**
	 * Sorted by Command, by character code. Guarded by EntriesLock. An entry is never modified: registering
	 * again puts a new one in its place, so a handler that is running keeps its entry alive on its own.
	 */
	TArray<TSharedRef<const FEntry>> Entries;
};
