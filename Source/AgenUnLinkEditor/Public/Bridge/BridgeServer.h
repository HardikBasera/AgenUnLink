#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "HAL/CriticalSection.h"
#include "HAL/Thread.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

#include <atomic>

class FAgenCommandRegistry;
class FAgenGameThreadQueue;

namespace AgenUnLink
{
	class IBridgeConnection;
	class IBridgeListener;
	struct FBridgeRequest;
}

/**
 * The bridge the MCP server connects to: a TCP listener on 127.0.0.1 that answers newline-terminated JSON
 * request lines with one JSON response line each.
 *
 * The listener is bound exclusively and to the loopback address only, and neither it nor a connection is
 * inherited by child processes, so the port is free again as soon as the server stops. Every request must
 * carry Token(); a request that does not is answered "unauthorized" and its connection is closed. A request that
 * names another project than the one that is open is refused, except for ping, which says which one that is.
 *
 * One thread accepts connections and each connection has a thread of its own. ping is answered on the
 * connection's thread. Every other command is queued for the game thread and the connection's thread waits
 * for the response as long as the command's wait budget allows.
 *
 * Start(), Stop() and the destructor are for the game thread. Everything else may be called from any thread.
 */
class AGENUNLINKEDITOR_API FAgenBridgeServer
{
public:
	/** The process-wide server, bound to FAgenCommandRegistry::Get() and FAgenGameThreadQueue::Get(). */
	static FAgenBridgeServer& Get();

	/** InRegistry and InQueue must outlive the server, and InRegistry everything the server queued on InQueue. */
	FAgenBridgeServer(FAgenCommandRegistry& InRegistry, FAgenGameThreadQueue& InQueue);

	/** Does what Stop() does. */
	~FAgenBridgeServer();

	UE_NONCOPYABLE(FAgenBridgeServer);

	/**
	 * Listens on 127.0.0.1:Port; Port 0 lets the OS choose a port. Does nothing and returns false unless
	 * AgenUnLink::ShouldRunEditorServices() or bForceStart. Returns true at once when already listening on Port,
	 * and moves to Port when listening on another.
	 *
	 * @return Whether the server is listening. After a failed bind it is not, a warning is logged (at most one
	 *         per 30 s), and the bind is tried again every 3 s until it succeeds or Stop() is called.
	 */
	bool Start(int32 Port, bool bForceStart = false);

	/**
	 * Closes the listener and every connection and ends every thread of the server before it returns. A
	 * request that is waiting for the game thread is not run later. Safe to call when not started, and twice.
	 */
	void Stop();

	bool IsListening() const;

	/** The port the listener is bound to: the one the OS chose after Start(0). 0 when not listening. */
	int32 Port() const;

	/** What every request must carry: 32 hexadecimal digits, made when the server is constructed and never changed. */
	const FString& Token() const;

	/** "listening on 127.0.0.1:<port>", from the address the socket is bound to, or "stopped". */
	FString StatusText() const;

	/** Whether a request came in the last few seconds: more are likely to follow. */
	bool IsInUse() const { return FPlatformTime::Seconds() - LastRequest.load() < 5.0; }

private:
	struct FClient;

	/** Binds the listener and starts the accept thread. False, with the rate-limited warning, when the bind fails. */
	bool OpenListener(int32 Port);

	/** Ends the accept thread and every connection thread and closes all sockets. */
	void CloseListenerAndConnections();

	/** Every 3 s on the game thread: brings a listener back that should be there and is not. Runs no command work. */
	bool HealthTick(float DeltaSeconds);

	void AcceptLoop();
	void ServeClient(FClient& Client);

	/** Answers one request line. False when the connection is to be closed. */
	bool HandleLine(AgenUnLink::IBridgeConnection& Connection, const FString& Line);

	/** Queues Req for the game thread and waits for its response line; fills OutReply with what to send. False when the server is stopping. */
	bool DispatchAndWait(const AgenUnLink::FBridgeRequest& Req, FString& OutReply);

	/** Joins and destroys the connection threads that have ended. */
	void ReapFinishedClients();

	static bool SendLine(AgenUnLink::IBridgeConnection& Connection, const FString& Line);

	FAgenCommandRegistry& Registry;
	FAgenGameThreadQueue& Queue;
	const FString SessionToken;
	std::atomic<double> LastRequest{ -1000.0 };
	/** AgenUnLink::ProjectRoot(), read on the game thread for the threads of the connections. */
	const FString ProjectFolder;

	/** Game thread only: whether a listener should exist, where, and the ticker that sees to it. */
	bool bWanted = false;
	int32 WantedPort = 0;
	FTSTicker::FDelegateHandle HealthTickHandle;

	/** On the FPlatformTime::Seconds() clock; below zero before the first warning. Game thread only. */
	double LastBindWarningSeconds = -1.0;
	/** On the same clock: since when the bind has been failing; below zero while it is not. Game thread only. */
	double BindFailingSinceSeconds = -1.0;

	/** Used by the accept thread while it runs; created before it starts and closed after it has ended. */
	TUniquePtr<AgenUnLink::IBridgeListener> Listener;
	TUniquePtr<FThread> AcceptThread;

	/** False once the accept thread has ended, whatever the reason. */
	std::atomic<bool> bAcceptThreadAlive{ false };

	/** Tells every thread of the server to end. */
	std::atomic<bool> bStopRequested{ false };

	/** 0 when not listening. */
	std::atomic<int32> BoundPort{ 0 };

	/** Guards BoundAddress. */
	mutable FCriticalSection StatusLock;
	FString BoundAddress;

	/** Guards Clients. */
	FCriticalSection ClientsLock;
	TArray<TUniquePtr<FClient>> Clients;
};
