#include "Bridge/BridgeServer.h"
#include "Bridge/BridgeEnvelope.h"
#include "Bridge/BridgeSocket.h"
#include "Bridge/CommandRegistry.h"
#include "Bridge/GameThreadQueue.h"
#include "Bridge/LineFramer.h"
#include "Bridge/BridgePort.h"
#include "AgenUnLinkLog.h"
#include "AgenUnLinkPaths.h"
#include "AgenUnLinkRuntimeGuard.h"
#include "Async/Future.h"
#include "Containers/StringConv.h"
#include "HAL/PlatformTime.h"
#include "Misc/Guid.h"
#include "Misc/ScopeLock.h"

namespace
{
	/** How long the accept thread waits for a connection before it looks at the stop flag again. */
	constexpr int32 AgenAcceptPollMs = 500;

	/** How long a connection thread waits for bytes, or for a response, before it looks at the stop flag again. */
	constexpr int32 AgenConnectionPollMs = 50;

	constexpr float AgenHealthTickSeconds = 3.0f;
	constexpr double AgenBindWarningIntervalSeconds = 30.0;

	const TCHAR* const AgenShuttingDownMessage = TEXT("The editor bridge is shutting down.");

	/** The states of a request that was queued for the game thread, shared by its job and the thread that waits for it. */
	constexpr int32 AgenRequestQueued = 0;
	constexpr int32 AgenRequestStarted = 1;
	constexpr int32 AgenRequestCancelled = 2;

	/**
	 * The response of a request that was queued for the game thread. Owned by the queued job and, once the job
	 * has dispatched, by the completion callback; never by the thread that waits. So when the job is dropped
	 * without running, or a command drops its completion callback, the last reference goes and the waiting
	 * thread gets an empty line. An engine promise must not be destroyed without a value.
	 */
	struct FAgenPendingResponse
	{
		~FAgenPendingResponse()
		{
			Fulfil(FString());
		}

		/** Any thread. Only the first call counts. */
		void Fulfil(const FString& Line)
		{
			if (!bFulfilled.exchange(true))
			{
				Promise.SetValue(Line);
			}
		}

		TPromise<FString> Promise;
		std::atomic<bool> bFulfilled{ false };
	};

	/** Whether Given is Expected, in a time that does not depend on where they differ. */
	bool AgenTokenMatches(const FString& Given, const FString& Expected)
	{
		if (Given.Len() != Expected.Len())
		{
			return false;
		}
		uint32 Difference = 0;
		for (int32 Index = 0; Index < Expected.Len(); ++Index)
		{
			Difference |= static_cast<uint32>(Given[Index]) ^ static_cast<uint32>(Expected[Index]);
		}
		return Difference == 0;
	}

	/**
	 * Queues the dispatch of Req for the game thread. The future gets the response line, or an empty string
	 * when no response will come: the request was cancelled before the job ran, or the job was dropped.
	 */
	TFuture<FString> AgenQueueDispatch(FAgenCommandRegistry& Registry, FAgenGameThreadQueue& Queue, const AgenUnLink::FBridgeRequest& Req, const TSharedRef<std::atomic<int32>>& State)
	{
		// Local, so the job holds the only reference once this function returns.
		const TSharedRef<FAgenPendingResponse> Pending = MakeShared<FAgenPendingResponse>();
		TFuture<FString> Future = Pending->Promise.GetFuture();
		Queue.Enqueue([RegistryPtr = &Registry, Req, State, Pending]
		{
			int32 Expected = AgenRequestQueued;
			if (!State->compare_exchange_strong(Expected, AgenRequestStarted))
			{
				// The caller stopped waiting and was told that the command was not run.
				Pending->Fulfil(FString());
				return;
			}
			RegistryPtr->Dispatch(Req, [Pending](const FString& ResponseLine) { Pending->Fulfil(ResponseLine); });
		});
		return Future;
	}
}

struct FAgenBridgeServer::FClient
{
	TSharedPtr<AgenUnLink::IBridgeConnection> Connection;
	TUniquePtr<FThread> Thread;
	/** Set by the connection's thread as the last thing it does. */
	std::atomic<bool> bFinished{ false };
};

FAgenBridgeServer& FAgenBridgeServer::Get()
{
	// The registry, and before it the queue, are constructed first, so they are destroyed after the server.
	static FAgenBridgeServer Instance(FAgenCommandRegistry::Get(), FAgenGameThreadQueue::Get());
	return Instance;
}

FAgenBridgeServer::FAgenBridgeServer(FAgenCommandRegistry& InRegistry, FAgenGameThreadQueue& InQueue)
	: Registry(InRegistry)
	, Queue(InQueue)
	, SessionToken(FGuid::NewGuid().ToString(EGuidFormats::Digits))
	, ProjectFolder(AgenUnLink::ProjectRoot())
{
}

FAgenBridgeServer::~FAgenBridgeServer()
{
	Stop();
}

bool FAgenBridgeServer::Start(int32 Port, bool bForceStart)
{
	check(IsInGameThread());
	if (!bForceStart && !AgenUnLink::ShouldRunEditorServices())
	{
		return false;
	}
	// Port 0 asks for any port, and a server that is listening has one.
	if (IsListening() && (Port == 0 || Port == BoundPort.load()))
	{
		return true;
	}

	CloseListenerAndConnections();
	bWanted = true;
	WantedPort = Port;
	BindFailingSinceSeconds = -1.0;
	if (!HealthTickHandle.IsValid())
	{
		HealthTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FAgenBridgeServer::HealthTick), AgenHealthTickSeconds);
	}
	return OpenListener(Port);
}

void FAgenBridgeServer::Stop()
{
	bWanted = false;
	if (HealthTickHandle.IsValid())
	{
		FTSTicker::RemoveTicker(HealthTickHandle);
		HealthTickHandle.Reset();
	}
	CloseListenerAndConnections();
}

bool FAgenBridgeServer::IsListening() const
{
	return BoundPort.load() != 0 && bAcceptThreadAlive.load();
}

int32 FAgenBridgeServer::Port() const
{
	return BoundPort.load();
}

const FString& FAgenBridgeServer::Token() const
{
	return SessionToken;
}

FString FAgenBridgeServer::StatusText() const
{
	if (IsListening())
	{
		FScopeLock Lock(&StatusLock);
		if (!BoundAddress.IsEmpty())
		{
			return FString::Printf(TEXT("listening on %s:%d"), *BoundAddress, BoundPort.load());
		}
	}
	return TEXT("stopped");
}

bool FAgenBridgeServer::OpenListener(int32 Port)
{
	FString Error;
	TUniquePtr<AgenUnLink::IBridgeListener> NewListener = AgenUnLink::ListenOnLoopback(Port, Error);
	if (!NewListener.IsValid())
	{
		// The health tick tries again every few seconds; the log gets one line per interval, not one per attempt.
		const double Now = FPlatformTime::Seconds();
		if (BindFailingSinceSeconds < 0.0)
		{
			BindFailingSinceSeconds = Now;
		}
		if (LastBindWarningSeconds < 0.0 || Now - LastBindWarningSeconds >= AgenBindWarningIntervalSeconds)
		{
			LastBindWarningSeconds = Now;
			UE_LOG(LogAgenUnLink, Warning, TEXT("[AgenUnLink] %s"), *AgenUnLink::BridgeBindFailureText(Port, Error, Now - BindFailingSinceSeconds));
		}
		return false;
	}

	BindFailingSinceSeconds = -1.0;
	Listener = MoveTemp(NewListener);
	const FString Address = Listener->Address();
	const int32 ActualPort = Listener->Port();
	// A restart by the health tick goes to the port the OS chose, not to another one.
	WantedPort = ActualPort;
	{
		FScopeLock Lock(&StatusLock);
		BoundAddress = Address;
	}
	bStopRequested.store(false);
	bAcceptThreadAlive.store(true);
	BoundPort.store(ActualPort);
	AcceptThread = MakeUnique<FThread>(TEXT("AgenUnLinkBridgeAccept"), [this] { AcceptLoop(); });
	UE_LOG(LogAgenUnLink, Log, TEXT("[AgenUnLink] Listening on %s:%d"), *Address, ActualPort);
	return true;
}

void FAgenBridgeServer::CloseListenerAndConnections()
{
	bStopRequested.store(true);

	// The accept thread looks at the flag at least every AgenAcceptPollMs. Once it has ended no client is added.
	if (AcceptThread.IsValid())
	{
		AcceptThread->Join();
		AcceptThread.Reset();
	}
	bAcceptThreadAlive.store(false);
	BoundPort.store(0);
	if (Listener.IsValid())
	{
		Listener->Close();
		Listener.Reset();
	}
	{
		FScopeLock Lock(&StatusLock);
		BoundAddress.Reset();
	}

	TArray<TUniquePtr<FClient>> Closing;
	{
		FScopeLock Lock(&ClientsLock);
		Closing = MoveTemp(Clients);
		Clients.Reset();
	}
	// A connection thread never waits for long without looking at the flag; the interrupt ends a blocked send.
	for (const TUniquePtr<FClient>& Client : Closing)
	{
		Client->Connection->Interrupt();
	}
	for (const TUniquePtr<FClient>& Client : Closing)
	{
		Client->Thread->Join();
	}
	Closing.Empty();

	bStopRequested.store(false);
}

bool FAgenBridgeServer::HealthTick(float DeltaSeconds)
{
	// Only the listener is looked after here: no request is answered and nothing is pumped.
	if (bWanted && !IsListening())
	{
		CloseListenerAndConnections();
		OpenListener(WantedPort);
	}
	return true;
}

void FAgenBridgeServer::AcceptLoop()
{
	while (!bStopRequested.load())
	{
		TSharedPtr<AgenUnLink::IBridgeConnection> Connection;
		const AgenUnLink::EBridgeSocketWait Result = Listener->Accept(AgenAcceptPollMs, Connection);
		if (Result == AgenUnLink::EBridgeSocketWait::Failed)
		{
			if (!bStopRequested.load())
			{
				UE_LOG(LogAgenUnLink, Warning, TEXT("[AgenUnLink] The bridge listener failed; it will be started again."));
			}
			break;
		}
		ReapFinishedClients();
		if (Result != AgenUnLink::EBridgeSocketWait::Ready || !Connection.IsValid())
		{
			continue;
		}
		if (bStopRequested.load())
		{
			Connection->Close(false);
			break;
		}

		TUniquePtr<FClient> Client = MakeUnique<FClient>();
		Client->Connection = Connection;
		FClient* const ClientPtr = Client.Get();
		// The client outlives its thread: it is destroyed only after the thread was joined.
		Client->Thread = MakeUnique<FThread>(TEXT("AgenUnLinkBridgeClient"), [this, ClientPtr] { ServeClient(*ClientPtr); });
		FScopeLock Lock(&ClientsLock);
		Clients.Add(MoveTemp(Client));
	}
	// Seen by IsListening() and by the health tick.
	bAcceptThreadAlive.store(false);
}

void FAgenBridgeServer::ReapFinishedClients()
{
	TArray<TUniquePtr<FClient>> Finished;
	{
		FScopeLock Lock(&ClientsLock);
		for (int32 Index = Clients.Num() - 1; Index >= 0; --Index)
		{
			if (Clients[Index]->bFinished.load())
			{
				Finished.Add(MoveTemp(Clients[Index]));
				Clients.RemoveAtSwap(Index);
			}
		}
	}
	// Outside the lock. Each of these threads is at its very end, so the joins return at once.
	for (const TUniquePtr<FClient>& Client : Finished)
	{
		Client->Thread->Join();
	}
}

void FAgenBridgeServer::ServeClient(FClient& Client)
{
	AgenUnLink::IBridgeConnection& Connection = *Client.Connection;
	AgenUnLink::FLineFramer Framer;
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(64 * 1024);
	TArray<FString> Lines;

	bool bOpen = true;
	while (bOpen && !bStopRequested.load())
	{
		int32 BytesRead = 0;
		const AgenUnLink::EBridgeSocketWait Result = Connection.Receive(Buffer.GetData(), Buffer.Num(), BytesRead, AgenConnectionPollMs);
		if (Result == AgenUnLink::EBridgeSocketWait::TimedOut)
		{
			continue;
		}
		if (Result == AgenUnLink::EBridgeSocketWait::Failed)
		{
			break;
		}

		Lines.Reset();
		// False for a line over the limit: the lines before it are still answered, then the connection is closed without a reply.
		const bool bWithinLimit = Framer.Push(MakeArrayView(Buffer.GetData(), BytesRead), Lines);
		for (const FString& Line : Lines)
		{
			if (bStopRequested.load() || !HandleLine(Connection, Line))
			{
				bOpen = false;
				break;
			}
		}
		bOpen = bOpen && bWithinLimit;
	}

	// While stopping, connections are reset so that none of them lingers on the port the listener gives back.
	Connection.Close(!bStopRequested.load());
	Client.bFinished.store(true);
}

bool FAgenBridgeServer::HandleLine(AgenUnLink::IBridgeConnection& Connection, const FString& Line)
{
	AgenUnLink::FBridgeRequest Req;
	FString ParseError;
	if (!AgenUnLink::ParseRequest(Line, Req, ParseError))
	{
		// Req.Id is empty, and the reply's id null, unless the line was a JSON object with a string id.
		return SendLine(Connection, AgenUnLink::MakeError(Req.Id, ParseError));
	}

	// Every command, ping included.
	if (Req.Token.IsEmpty() || !AgenTokenMatches(Req.Token, SessionToken))
	{
		SendLine(Connection, AgenUnLink::MakeError(Req.Id, TEXT("unauthorized")));
		return false;
	}

	FString Reply;
	if (Registry.TryHandleOffGameThread(Req, Reply))
	{
		return SendLine(Connection, Reply);
	}

	// A mix-up between the user's own projects, not a break-in: the token was right, so the connection stays.
	if (!Req.Project.IsEmpty() && !AgenUnLink::IsFolderWithin(Req.Project, ProjectFolder))
	{
		return SendLine(Connection, AgenUnLink::MakeError(Req.Id, FString::Printf(
			TEXT("This AI session belongs to another project (%s); this editor has %s open. Start the session from the AgenUnLink tab of the project you want to work on."),
			*Req.Project, *ProjectFolder)));
	}

	const bool bKeepOpen = DispatchAndWait(Req, Reply);
	return SendLine(Connection, Reply) && bKeepOpen;
}

bool FAgenBridgeServer::DispatchAndWait(const AgenUnLink::FBridgeRequest& Req, FString& OutReply)
{
	LastRequest = FPlatformTime::Seconds();
	const TSharedRef<std::atomic<int32>> State = MakeShared<std::atomic<int32>>(AgenRequestQueued);
	const int32 BudgetMs = FMath::Max(Registry.WaitBudgetMs(Req.Command), 0);
	const double Deadline = FPlatformTime::Seconds() + BudgetMs / 1000.0;
	const TFuture<FString> Future = AgenQueueDispatch(Registry, Queue, Req, State);

	// In short waits, so that Stop() does not have to wait for the budget of a request.
	bool bStopping = false;
	while (!Future.IsReady())
	{
		const double RemainingMs = (Deadline - FPlatformTime::Seconds()) * 1000.0;
		bStopping = bStopRequested.load();
		if (RemainingMs <= 0.0 || bStopping)
		{
			break;
		}
		Future.WaitFor(FTimespan::FromMilliseconds(FMath::Min(RemainingMs, static_cast<double>(AgenConnectionPollMs))));
	}

	if (Future.IsReady())
	{
		// Empty when the job was dropped by a queue that is refusing work, or when the command gave up its completion callback.
		const FString ResponseLine = Future.Get();
		OutReply = ResponseLine.IsEmpty() ? AgenUnLink::MakeError(Req.Id, AgenShuttingDownMessage) : ResponseLine;
		return true;
	}

	// Not answered in time. If the job has not started it never will: it sees Cancelled and does not dispatch.
	int32 Expected = AgenRequestQueued;
	const bool bNeverStarted = State->compare_exchange_strong(Expected, AgenRequestCancelled);
	if (bStopping)
	{
		OutReply = AgenUnLink::MakeError(Req.Id, AgenShuttingDownMessage);
		return false;
	}
	OutReply = AgenUnLink::MakeError(FString(), bNeverStarted
		? FString::Printf(TEXT("The editor main thread did not run \"%s\" within %d ms (it last ticked %lld ms ago: busy, compiling, or showing a modal dialog). The command was not run. Try again shortly."),
			*Req.Command, BudgetMs, FMath::RoundToInt64(Queue.MsSinceLastPump()))
		: FString::Printf(TEXT("\"%s\" did not finish within %d ms. It is still running and may complete; check the result before retrying."),
			*Req.Command, BudgetMs));
	return true;
}

bool FAgenBridgeServer::SendLine(AgenUnLink::IBridgeConnection& Connection, const FString& Line)
{
	const FTCHARToUTF8 Utf8(*Line);
	TArray<uint8> Bytes;
	Bytes.Reserve(Utf8.Length() + 1);
	Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	Bytes.Add(static_cast<uint8>('\n'));
	return Connection.SendAll(Bytes.GetData(), Bytes.Num());
}
