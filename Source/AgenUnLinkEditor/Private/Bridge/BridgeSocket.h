#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"

// The sockets of the bridge server. Internal to this module; implemented on WinSock in BridgeSocketWin.cpp.
//
// The engine's FSocket is not used on the server side: the bridge needs an exclusive bind (set before bind)
// and handles that child processes do not inherit, and the public FSocket API gives no access to the native
// socket short of releasing it.

namespace AgenUnLink
{
	enum class EBridgeSocketWait : uint8
	{
		/** Receive: bytes were read. Accept: a connection was accepted. */
		Ready,
		/** Nothing happened within the timeout. */
		TimedOut,
		/** Receive: the peer closed the connection, or the socket failed or was interrupted. Accept: the listener is dead. */
		Failed
	};

	/** One accepted connection. Owned by one thread; only Interrupt() may be called from another. */
	class IBridgeConnection
	{
	public:
		virtual ~IBridgeConnection() = default;

		/** Waits up to TimeoutMs for bytes. On Ready, OutBytesRead bytes (at least one) are in Buffer. */
		virtual EBridgeSocketWait Receive(uint8* Buffer, int32 BufferSize, int32& OutBytesRead, int32 TimeoutMs) = 0;

		/** Sends all Count bytes. False when the connection failed before the last byte was taken. */
		virtual bool SendAll(const uint8* Data, int32 Count) = 0;

		/** Any thread. Makes the owner's current and later Receive() and SendAll() fail. Does not release the socket. */
		virtual void Interrupt() = 0;

		/**
		 * Releases the socket. Graceful: what was sent is delivered and the peer is given a moment to close its
		 * side. Otherwise, and when the peer does not close in time, the connection is reset. Either way no
		 * connection is left behind that could keep the port from being bound again.
		 */
		virtual void Close(bool bGraceful) = 0;
	};

	/** A listening socket bound exclusively to 127.0.0.1. Used by one thread at a time. */
	class IBridgeListener
	{
	public:
		virtual ~IBridgeListener() = default;

		/** The port the socket is bound to, as the socket reports it. */
		virtual int32 Port() const = 0;

		/** The address the socket is bound to, as the socket reports it: "127.0.0.1". */
		virtual FString Address() const = 0;

		/** Waits up to TimeoutMs for a connection. On Ready, OutConnection is the accepted connection. */
		virtual EBridgeSocketWait Accept(int32 TimeoutMs, TSharedPtr<IBridgeConnection>& OutConnection) = 0;

		/** Releases the socket and with it the port. */
		virtual void Close() = 0;
	};

	/**
	 * Listens on 127.0.0.1:Port; Port 0 lets the OS choose. The bind is exclusive: it fails while any other
	 * socket is bound to the port, and no other socket can bind to it afterwards. Neither the listener nor a
	 * connection it accepts is inherited by child processes. Null, with OutError filled, when it fails.
	 */
	TUniquePtr<IBridgeListener> ListenOnLoopback(int32 Port, FString& OutError);
}
