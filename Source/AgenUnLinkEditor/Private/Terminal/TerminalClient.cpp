#include "Terminal/TerminalClient.h"
#include "Containers/Queue.h"
#include "HAL/Event.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "IPAddress.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "Terminal/TerminalProtocol.h"

#include <atomic>

namespace AgenUnLink
{
	struct FTerminalClient::FConnection
	{
		/** The reader stops reading while this many bytes wait to be collected, so a busy editor holds the program back. */
		static constexpr int32 MaxPendingBytes = 8 * 1024 * 1024;

		FSocket* Socket = nullptr;
		int32 Port = 0;
		FString Token;
		int32 MaxFrameBytes = 0;

		TQueue<FTermEvent, EQueueMode::Spsc> Events;
		std::atomic<int32> PendingBytes{ 0 };
		TQueue<TArray<uint8>, EQueueMode::Spsc> Outgoing;
		FEventRef OutgoingChanged{ EEventMode::AutoReset };

		std::atomic<bool> bStop{ false };
		std::atomic<bool> bReady{ false };
		TUniquePtr<FThread> Reader;
		TUniquePtr<FThread> Writer;

		FConnection(int32 InPort, const FString& InToken, int32 InMaxFrameBytes)
			: Port(InPort)
			, Token(InToken)
			, MaxFrameBytes(InMaxFrameBytes)
		{
			Socket = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateSocket(NAME_Stream, TEXT("AgenUnLink.Terminal"), false);
			Writer = MakeUnique<FThread>(TEXT("AgenUnLink.TermWrite"), [this] { WriteLoop(); });
			Reader = MakeUnique<FThread>(TEXT("AgenUnLink.TermRead"), [this]
			{
				ReadLoop();
				bReady = false;
				Stop();
				Events.Enqueue(FTermEvent());
			});
		}

		~FConnection()
		{
			Stop();
			Reader->Join();
			Writer->Join();
			if (Socket != nullptr)
			{
				Socket->Close();
				ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Socket);
			}
		}

		void Stop()
		{
			bStop = true;
			OutgoingChanged->Trigger();
		}

		bool SendAll(const TArray<uint8>& Bytes)
		{
			int32 Sent = 0;
			while (Sent < Bytes.Num() && !bStop)
			{
				int32 Count = 0;
				if (Socket->Send(Bytes.GetData() + Sent, Bytes.Num() - Sent, Count) && Count > 0)
				{
					Sent += Count;
				}
				else if (ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->GetLastErrorCode() == SE_EWOULDBLOCK)
				{
					Socket->Wait(ESocketWaitConditions::WaitForWrite, FTimespan::FromMilliseconds(100));
				}
				else
				{
					return false;
				}
			}
			return Sent == Bytes.Num();
		}

		void WriteLoop()
		{
			while (!bStop)
			{
				OutgoingChanged->Wait(1000);
				TArray<uint8> Bytes;
				while (!bStop && bReady && Outgoing.Dequeue(Bytes))
				{
					if (!SendAll(Bytes))
					{
						return;   // the reader notices the broken connection
					}
				}
			}
		}

		void ReadLoop()
		{
			if (Socket == nullptr)
			{
				return;
			}
			const TSharedRef<FInternetAddr> Address = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->CreateInternetAddr();
			Address->SetLoopbackAddress();
			Address->SetPort(Port);
			if (!Socket->Connect(*Address))
			{
				return;
			}
			Socket->SetNoDelay(true);
			Socket->SetNonBlocking(true);
			// Alone: the host accepts few bytes before it has checked the token.
			if (!SendAll(EncodeAuthFrame(Token)))
			{
				return;
			}

			TArray<uint8> Buffer;
			Buffer.SetNumUninitialized(64 * 1024);
			FTerminalFrameDecoder Decoder(MaxFrameBytes);
			while (!bStop)
			{
				if (PendingBytes > MaxPendingBytes)
				{
					FPlatformProcess::Sleep(0.01f);
					continue;
				}
				if (!Socket->Wait(ESocketWaitConditions::WaitForRead, FTimespan::FromMilliseconds(100)))
				{
					continue;
				}
				int32 Count = 0;
				if (!Socket->Recv(Buffer.GetData(), Buffer.Num(), Count))
				{
					return;
				}
				TArray<FTerminalFrame> Frames;
				const bool bValid = Decoder.Push(MakeArrayView(Buffer.GetData(), Count), Frames);
				for (FTerminalFrame& Frame : Frames)
				{
					Handle(Frame);
				}
				if (!bValid)
				{
					return;
				}
			}
		}

		void Handle(FTerminalFrame& Frame)
		{
			FTermEvent Event;
			if (Frame.Type == TermFrame::Hello)
			{
				Event.Type = ETermEvent::Connected;
				bReady = true;
				OutgoingChanged->Trigger();
			}
			else if (Frame.Type == TermFrame::Output)
			{
				Event.Type = ETermEvent::Output;
				Event.Bytes = MoveTemp(Frame.Payload);
				PendingBytes += Event.Bytes.Num();
			}
			else if (Frame.Type == TermFrame::ChatEvent)
			{
				if (!bReady.exchange(true))   // the chat helper greets with its first message
				{
					FTermEvent Connected;
					Connected.Type = ETermEvent::Connected;
					Events.Enqueue(MoveTemp(Connected));
					OutgoingChanged->Trigger();
				}
				Event.Type = ETermEvent::Message;
				Event.Bytes = MoveTemp(Frame.Payload);
				PendingBytes += Event.Bytes.Num();
			}
			else if (DecodeExitFrame(Frame, Event.ExitCode))
			{
				Event.Type = ETermEvent::Exit;
			}
			else
			{
				return;
			}
			Events.Enqueue(MoveTemp(Event));
		}

		void Queue(TArray<uint8>&& Bytes)
		{
			if (!bStop && Bytes.Num() > 0)
			{
				Outgoing.Enqueue(MoveTemp(Bytes));
				OutgoingChanged->Trigger();
			}
		}
	};

	FTerminalClient::FTerminalClient() = default;
	FTerminalClient::~FTerminalClient() = default;

	void FTerminalClient::Connect(int32 Port, const FString& Token, int32 MaxFrameBytes)
	{
		Disconnect();
		Connection = MakeUnique<FConnection>(Port, Token, MaxFrameBytes);
	}

	void FTerminalClient::Disconnect()
	{
		Connection.Reset();
	}

	bool FTerminalClient::IsConnected() const
	{
		return Connection.IsValid() && Connection->bReady;
	}

	void FTerminalClient::SendInput(TConstArrayView<uint8> Bytes)
	{
		if (Connection.IsValid())
		{
			Connection->Queue(EncodeInputFrames(Bytes));
		}
	}

	void FTerminalClient::SendResize(int32 Cols, int32 Rows)
	{
		if (Connection.IsValid())
		{
			Connection->Queue(EncodeResizeFrame(Cols, Rows));
		}
	}

	void FTerminalClient::SendMessage(const FString& Json)
	{
		if (Connection.IsValid())
		{
			const FTCHARToUTF8 Utf8(*Json, Json.Len());
			Connection->Queue(EncodeFrame(TermFrame::ChatCommand, MakeArrayView(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length())));
		}
	}

	bool FTerminalClient::Poll(FTermEvent& OutEvent)
	{
		if (!Connection.IsValid() || !Connection->Events.Dequeue(OutEvent))
		{
			return false;
		}
		Connection->PendingBytes -= OutEvent.Bytes.Num();
		return true;
	}
}
