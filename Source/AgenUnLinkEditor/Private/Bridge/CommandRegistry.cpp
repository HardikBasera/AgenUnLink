#include "Bridge/CommandRegistry.h"
#include "Chat/ChatUndo.h"
#include "Bridge/GameThreadQueue.h"
#include "AgenUnLinkLog.h"
#include "AgenUnLinkPaths.h"
#include "Algo/BinarySearch.h"
#include "Misc/ScopeLock.h"

#include <atomic>

namespace
{
	bool IsAgenPingCommand(const FString& Command)
	{
		// Not operator==: that ignores case.
		return Command.Equals(TEXT("ping"), ESearchCase::CaseSensitive);
	}

	/** Ok becomes an ok response and Fail an error response. */
	FString AgenResultToResponseLine(const FString& Id, const FAgenResult& Result)
	{
		if (Result.HasValue())
		{
			return AgenUnLink::MakeOk(Id, Result.GetValue());
		}
		if (Result.HasError())
		{
			return AgenUnLink::MakeError(Id, Result.GetError());
		}
		// A TValueOrError whose value or error was stolen holds neither.
		return AgenUnLink::MakeError(Id, TEXT("Internal error: the command returned no result"));
	}

	/** One dispatch of an async command, shared by every copy of the completion callback its handler was given. */
	struct FAgenPendingCompletion
	{
		FAgenPendingCompletion(const FString& InId, TFunction<void(const FString&)>&& InDone)
			: Id(InId)
			, Done(MoveTemp(InDone))
		{
		}

		FString Id;
		/** Touched only by the call that set bCompleted. */
		TFunction<void(const FString&)> Done;
		std::atomic<bool> bCompleted{ false };
	};
}

FAgenCommandRegistry& FAgenCommandRegistry::Get()
{
	// The queue is constructed first, so it is destroyed after the registry that refers to it.
	static FAgenCommandRegistry Instance(FAgenGameThreadQueue::Get());
	return Instance;
}

FAgenCommandRegistry::FAgenCommandRegistry(FAgenGameThreadQueue& InQueue)
	: Queue(InQueue)
	, ProjectFolder(AgenUnLink::ProjectRoot())
{
}

void FAgenCommandRegistry::Register(const FString& Command, FAgenHandler Handler, int32 WaitBudgetMs)
{
	Store(FEntry{ Command, MoveTemp(Handler), FAgenAsyncHandler(), WaitBudgetMs });
}

void FAgenCommandRegistry::RegisterAsync(const FString& Command, FAgenAsyncHandler Handler, int32 WaitBudgetMs)
{
	Store(FEntry{ Command, FAgenHandler(), MoveTemp(Handler), WaitBudgetMs });
}

void FAgenCommandRegistry::Unregister(const FString& Command)
{
	// Destroyed after the lock is released: a handler's destructor is not this registry's code.
	TSharedPtr<const FEntry> Removed;
	{
		FScopeLock Lock(&EntriesLock);
		const int32 Index = LowerBound(Command);
		if (IsEntryOf(Index, Command))
		{
			Removed = Entries[Index];
			Entries.RemoveAt(Index);
		}
	}
}

bool FAgenCommandRegistry::TryHandleOffGameThread(const AgenUnLink::FBridgeRequest& Req, FString& OutResponse) const
{
	if (!IsAgenPingCommand(Req.Command))
	{
		return false;
	}
	OutResponse = MakePingResponse(Req.Id);
	return true;
}

void FAgenCommandRegistry::Dispatch(const AgenUnLink::FBridgeRequest& Req, TFunction<void(const FString& ResponseLine)> Done)
{
	check(IsInGameThread());
	DispatchTo(Find(Req.Command), Req, MoveTemp(Done));
}

FString FAgenCommandRegistry::DispatchOnGameThread(const AgenUnLink::FBridgeRequest& Req)
{
	check(IsInGameThread());
	// Looked up once: the entry that is checked here is the entry that answers.
	const TSharedPtr<const FEntry> Entry = Find(Req.Command);
	if (Entry.IsValid() && Entry->Async)
	{
		return AgenUnLink::MakeError(Req.Id, FString::Printf(TEXT("Command is asynchronous: %s"), *Req.Command));
	}
	// Everything that is left answers before DispatchTo returns, so Response is still there when it is written.
	FString Response;
	DispatchTo(Entry, Req, [&Response](const FString& ResponseLine) { Response = ResponseLine; });
	return Response;
}

int32 FAgenCommandRegistry::WaitBudgetMs(const FString& Command) const
{
	const TSharedPtr<const FEntry> Entry = Find(Command);
	return Entry.IsValid() ? Entry->WaitBudgetMs : AgenUnLink::DefaultWaitBudgetMs;
}

TArray<FString> FAgenCommandRegistry::Commands() const
{
	TArray<FString> Names;
	FScopeLock Lock(&EntriesLock);
	Names.Reserve(Entries.Num());
	for (const TSharedRef<const FEntry>& Entry : Entries)
	{
		Names.Add(Entry->Command);
	}
	return Names;
}

void FAgenCommandRegistry::Store(FEntry&& Entry)
{
	if (IsAgenPingCommand(Entry.Command))
	{
		UE_LOG(LogAgenUnLink, Warning, TEXT("Command registry: '%s' is built in and cannot be registered."), *Entry.Command);
		return;
	}
	if (!Entry.Sync && !Entry.Async)
	{
		UE_LOG(LogAgenUnLink, Warning, TEXT("Command registry: no handler was given for '%s'; the registration is ignored."), *Entry.Command);
		return;
	}

	const TSharedRef<const FEntry> Added = MakeShared<const FEntry>(MoveTemp(Entry));
	// Destroyed after the lock is released: a handler's destructor is not this registry's code.
	TSharedPtr<const FEntry> Replaced;
	{
		FScopeLock Lock(&EntriesLock);
		const int32 Index = LowerBound(Added->Command);
		if (IsEntryOf(Index, Added->Command))
		{
			Replaced = Entries[Index];
			Entries[Index] = Added;
		}
		else
		{
			Entries.Insert(Added, Index);
		}
	}
}

TSharedPtr<const FAgenCommandRegistry::FEntry> FAgenCommandRegistry::Find(const FString& Command) const
{
	FScopeLock Lock(&EntriesLock);
	const int32 Index = LowerBound(Command);
	if (IsEntryOf(Index, Command))
	{
		return Entries[Index];
	}
	return nullptr;
}

int32 FAgenCommandRegistry::LowerBound(const FString& Command) const
{
	return Algo::LowerBoundBy(Entries, Command,
		[](const TSharedRef<const FEntry>& Entry) -> const FString& { return Entry->Command; },
		[](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
}

bool FAgenCommandRegistry::IsEntryOf(int32 Index, const FString& Command) const
{
	return Entries.IsValidIndex(Index) && Entries[Index]->Command.Equals(Command, ESearchCase::CaseSensitive);
}

void FAgenCommandRegistry::DispatchTo(const TSharedPtr<const FEntry>& Entry, const AgenUnLink::FBridgeRequest& Req, TFunction<void(const FString& ResponseLine)> Done) const
{
	// ping has no entry: Store() refuses it.
	if (IsAgenPingCommand(Req.Command))
	{
		Done(MakePingResponse(Req.Id));
		return;
	}
	if (!Entry.IsValid())
	{
		Done(AgenUnLink::MakeError(Req.Id, FString::Printf(TEXT("Unknown command: %s"), *Req.Command)));
		return;
	}

	// ParseRequest always fills Params; a request built by hand may not have.
	const TSharedRef<FJsonObject> Params = Req.Params.IsValid() ? Req.Params.ToSharedRef() : MakeShared<FJsonObject>();

	if (IsInGameThread())
	{
		AgenUnLink::FChatUndo::Get().NoteCommand(Req.Command, *Params);
	}

	// EntriesLock is not held here: Find() released it, and the entry is kept alive by Entry.
	if (Entry->Sync)
	{
		Done(AgenResultToResponseLine(Req.Id, Entry->Sync(*Params)));
		return;
	}

	const TSharedRef<FAgenPendingCompletion> Pending = MakeShared<FAgenPendingCompletion>(Req.Id, MoveTemp(Done));
	Entry->Async(*Params, [Pending](FAgenResult Result)
	{
		// Only the first call gets past this, whichever thread it is on.
		if (Pending->bCompleted.exchange(true))
		{
			return;
		}
		// Moved out, so what Done holds is released now and not when the handler drops its last copy of this callback.
		const TFunction<void(const FString&)> CompletedDone = MoveTemp(Pending->Done);
		CompletedDone(AgenResultToResponseLine(Pending->Id, Result));
	});
}

FString FAgenCommandRegistry::MakePingResponse(const FString& Id) const
{
	// Whole milliseconds, rounded down. The flag, the number and the verdict all come from this one value.
	const int64 IdleMs = FMath::Max<int64>(FMath::FloorToInt64(Queue.MsSinceLastPump()), 0);
	const bool bResponsive = IdleMs < AgenUnLink::MainThreadStallMs;

	const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
	Data->SetBoolField(TEXT("listenerAlive"), true);
	Data->SetStringField(TEXT("project"), ProjectFolder);
	Data->SetBoolField(TEXT("mainThreadResponsive"), bResponsive);
	Data->SetNumberField(TEXT("mainThreadIdleMs"), static_cast<double>(IdleMs));
	Data->SetNumberField(TEXT("queueDepth"), Queue.QueueDepth());
	Data->SetStringField(TEXT("verdict"), bResponsive
		? FString(TEXT("ok"))
		: FString::Printf(TEXT("main thread has not ticked for %lld ms - the editor is busy, compiling, or showing a modal dialog"), IdleMs));
	return AgenUnLink::MakeOk(Id, Data);
}
