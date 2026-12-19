#include "Bridge/BridgeSocket.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeLock.h"

#include <atomic>

#if PLATFORM_WINDOWS

#include "Windows/WindowsHWrapper.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include "Windows/HideWindowsPlatformTypes.h"

namespace AgenUnLink
{
	namespace
	{
		/** How long a graceful close waits for the peer to close its side before it resets the connection. */
		constexpr double GracefulCloseSeconds = 1.0;

		/** WinSock is started once and stays started: sockets of this file can be closed during process exit. */
		bool EnsureWinSockStarted()
		{
			static const bool bStarted = []
			{
				WSADATA Data;
				return ::WSAStartup(MAKEWORD(2, 2), &Data) == 0;
			}();
			return bStarted;
		}

		/** A child process started with handle inheritance must not get this socket: it would keep the port bound. */
		void ClearHandleInheritance(SOCKET Socket)
		{
			::SetHandleInformation(reinterpret_cast<HANDLE>(Socket), HANDLE_FLAG_INHERIT, 0);
		}

		/** 1 when Socket is readable (data, a pending connection, or a closed peer), 0 after TimeoutMs, below 0 on failure. */
		int WaitReadable(SOCKET Socket, int32 TimeoutMs)
		{
			fd_set ReadSet;
			FD_ZERO(&ReadSet);
			FD_SET(Socket, &ReadSet);
			timeval Timeout;
			Timeout.tv_sec = TimeoutMs / 1000;
			Timeout.tv_usec = (TimeoutMs % 1000) * 1000;
			return ::select(0, &ReadSet, nullptr, nullptr, &Timeout);
		}

		/** Closing with this set resets the connection at once and leaves nothing lingering on the port. */
		void SetAbortiveClose(SOCKET Socket)
		{
			linger Linger;
			Linger.l_onoff = 1;
			Linger.l_linger = 0;
			::setsockopt(Socket, SOL_SOCKET, SO_LINGER, reinterpret_cast<const char*>(&Linger), sizeof(Linger));
		}

		class FBridgeConnectionWin final : public IBridgeConnection
		{
		public:
			explicit FBridgeConnectionWin(SOCKET InSocket)
				: Socket(InSocket)
			{
			}

			virtual ~FBridgeConnectionWin() override
			{
				Close(false);
			}

			virtual EBridgeSocketWait Receive(uint8* Buffer, int32 BufferSize, int32& OutBytesRead, int32 TimeoutMs) override
			{
				OutBytesRead = 0;
				if (Socket == INVALID_SOCKET || bInterrupted.load())
				{
					return EBridgeSocketWait::Failed;
				}
				const int Readable = WaitReadable(Socket, TimeoutMs);
				if (Readable == 0)
				{
					return EBridgeSocketWait::TimedOut;
				}
				if (Readable < 0)
				{
					return EBridgeSocketWait::Failed;
				}
				// 0 is the peer's orderly close; below 0 is a failure.
				const int Read = ::recv(Socket, reinterpret_cast<char*>(Buffer), BufferSize, 0);
				if (Read <= 0 || bInterrupted.load())
				{
					return EBridgeSocketWait::Failed;
				}
				OutBytesRead = Read;
				return EBridgeSocketWait::Ready;
			}

			virtual bool SendAll(const uint8* Data, int32 Count) override
			{
				int32 Total = 0;
				while (Total < Count)
				{
					if (Socket == INVALID_SOCKET || bInterrupted.load())
					{
						return false;
					}
					const int Sent = ::send(Socket, reinterpret_cast<const char*>(Data + Total), Count - Total, 0);
					if (Sent <= 0)
					{
						return false;
					}
					Total += Sent;
				}
				return true;
			}

			virtual void Interrupt() override
			{
				bInterrupted.store(true);
				// Under the lock Close() releases the handle under: the handle is this connection's while it is used here.
				FScopeLock Lock(&HandleLock);
				if (Socket != INVALID_SOCKET)
				{
					::shutdown(Socket, SD_BOTH);
				}
			}

			virtual void Close(bool bGraceful) override
			{
				if (Socket == INVALID_SOCKET)
				{
					return;
				}
				// Graceful: send what is buffered and our end-of-stream, then read until the peer ends its side.
				// A connection closed that way is gone; one closed while the peer is still open would linger.
				bool bPeerClosed = false;
				if (bGraceful && !bInterrupted.load() && ::shutdown(Socket, SD_SEND) == 0)
				{
					const double Deadline = FPlatformTime::Seconds() + GracefulCloseSeconds;
					char Discarded[4096];
					while (!bPeerClosed && !bInterrupted.load())
					{
						const double RemainingMs = (Deadline - FPlatformTime::Seconds()) * 1000.0;
						if (RemainingMs <= 0.0)
						{
							break;
						}
						// Short waits, so an Interrupt() from another thread ends the wait soon.
						const int Readable = WaitReadable(Socket, FMath::Min(FMath::CeilToInt32(RemainingMs), 50));
						if (Readable < 0)
						{
							break;
						}
						if (Readable == 0)
						{
							continue;
						}
						// What the peer still sends is discarded; 0 is its end-of-stream.
						const int Read = ::recv(Socket, Discarded, sizeof(Discarded), 0);
						if (Read == 0)
						{
							bPeerClosed = true;
						}
						else if (Read < 0)
						{
							break;
						}
					}
				}
				FScopeLock Lock(&HandleLock);
				if (!bPeerClosed)
				{
					SetAbortiveClose(Socket);
				}
				::closesocket(Socket);
				Socket = INVALID_SOCKET;
			}

		private:
			/** Read and written by the owner thread; Interrupt() reads it under HandleLock. */
			SOCKET Socket;

			/** Held while the handle is released, and while another thread uses it in Interrupt(). */
			FCriticalSection HandleLock;

			std::atomic<bool> bInterrupted{ false };
		};

		class FBridgeListenerWin final : public IBridgeListener
		{
		public:
			FBridgeListenerWin(SOCKET InSocket, int32 InPort, FString InAddress)
				: Socket(InSocket)
				, BoundPort(InPort)
				, BoundAddress(MoveTemp(InAddress))
			{
			}

			virtual ~FBridgeListenerWin() override
			{
				Close();
			}

			virtual int32 Port() const override
			{
				return BoundPort;
			}

			virtual FString Address() const override
			{
				return BoundAddress;
			}

			virtual EBridgeSocketWait Accept(int32 TimeoutMs, TSharedPtr<IBridgeConnection>& OutConnection) override
			{
				if (Socket == INVALID_SOCKET)
				{
					return EBridgeSocketWait::Failed;
				}
				const int Readable = WaitReadable(Socket, TimeoutMs);
				if (Readable == 0)
				{
					return EBridgeSocketWait::TimedOut;
				}
				if (Readable < 0)
				{
					return EBridgeSocketWait::Failed;
				}
				const SOCKET Accepted = ::accept(Socket, nullptr, nullptr);
				if (Accepted == INVALID_SOCKET)
				{
					// The listener does not block, so a connection that went away before it was accepted ends here.
					const int Error = ::WSAGetLastError();
					const bool bListenerBroken = Error == WSAENOTSOCK || Error == WSAEINVAL || Error == WSAENETDOWN || Error == WSANOTINITIALISED;
					return bListenerBroken ? EBridgeSocketWait::Failed : EBridgeSocketWait::TimedOut;
				}
				ClearHandleInheritance(Accepted);
				// An accepted socket takes over the listener's non-blocking mode; a connection is used blocking.
				u_long Blocking = 0;
				::ioctlsocket(Accepted, FIONBIO, &Blocking);
				// Requests and replies are single short lines: send each at once.
				const BOOL bNoDelay = 1;
				::setsockopt(Accepted, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&bNoDelay), sizeof(bNoDelay));
				OutConnection = MakeShared<FBridgeConnectionWin>(Accepted);
				return EBridgeSocketWait::Ready;
			}

			virtual void Close() override
			{
				if (Socket != INVALID_SOCKET)
				{
					::closesocket(Socket);
					Socket = INVALID_SOCKET;
				}
			}

		private:
			SOCKET Socket;
			int32 BoundPort;
			FString BoundAddress;
		};

		FString LastSocketError(const TCHAR* What)
		{
			return FString::Printf(TEXT("%s failed (WinSock error %d)"), What, ::WSAGetLastError());
		}
	}

	TUniquePtr<IBridgeListener> ListenOnLoopback(int32 Port, FString& OutError)
	{
		if (Port < 0 || Port > 65535)
		{
			OutError = FString::Printf(TEXT("%d is not a port number"), Port);
			return nullptr;
		}
		if (!EnsureWinSockStarted())
		{
			OutError = TEXT("WinSock could not be started");
			return nullptr;
		}

		// Created not inheritable, so there is no moment in which a child process could get the listener.
		const SOCKET Socket = ::WSASocketW(AF_INET, SOCK_STREAM, IPPROTO_TCP, nullptr, 0, WSA_FLAG_OVERLAPPED | WSA_FLAG_NO_HANDLE_INHERIT);
		if (Socket == INVALID_SOCKET)
		{
			OutError = LastSocketError(TEXT("socket"));
			return nullptr;
		}
		ClearHandleInheritance(Socket);

		const auto Fail = [Socket, &OutError](const TCHAR* What) -> TUniquePtr<IBridgeListener>
		{
			OutError = LastSocketError(What);
			::closesocket(Socket);
			return nullptr;
		};

		// Before bind: nothing else may share the port, and SO_REUSEADDR is never set.
		const BOOL bExclusive = 1;
		if (::setsockopt(Socket, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&bExclusive), sizeof(bExclusive)) != 0)
		{
			return Fail(TEXT("SO_EXCLUSIVEADDRUSE"));
		}

		sockaddr_in Loopback;
		FMemory::Memzero(Loopback);
		Loopback.sin_family = AF_INET;
		Loopback.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
		Loopback.sin_port = htons(static_cast<u_short>(Port));
		if (::bind(Socket, reinterpret_cast<const sockaddr*>(&Loopback), sizeof(Loopback)) != 0)
		{
			return Fail(TEXT("bind"));
		}
		if (::listen(Socket, 8) != 0)
		{
			return Fail(TEXT("listen"));
		}
		// Non-blocking, so accept() returns when the connection select() reported is already gone.
		u_long NonBlocking = 1;
		if (::ioctlsocket(Socket, FIONBIO, &NonBlocking) != 0)
		{
			return Fail(TEXT("ioctlsocket"));
		}

		// The address and the port are read back from the socket, not repeated from the arguments.
		sockaddr_in Bound;
		FMemory::Memzero(Bound);
		int BoundSize = sizeof(Bound);
		if (::getsockname(Socket, reinterpret_cast<sockaddr*>(&Bound), &BoundSize) != 0)
		{
			return Fail(TEXT("getsockname"));
		}
		char AddressText[INET_ADDRSTRLEN] = {};
		if (!::inet_ntop(AF_INET, &Bound.sin_addr, AddressText, sizeof(AddressText)))
		{
			return Fail(TEXT("inet_ntop"));
		}
		return MakeUnique<FBridgeListenerWin>(Socket, static_cast<int32>(ntohs(Bound.sin_port)), FString(ANSI_TO_TCHAR(AddressText)));
	}
}

#else

namespace AgenUnLink
{
	TUniquePtr<IBridgeListener> ListenOnLoopback(int32 Port, FString& OutError)
	{
		OutError = TEXT("the bridge server is implemented for Windows only");
		return nullptr;
	}
}

#endif
