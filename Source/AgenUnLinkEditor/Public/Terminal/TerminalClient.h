#pragma once

#include "CoreMinimal.h"
#include "Terminal/TerminalProtocol.h"
#include "Templates/UniquePtr.h"

namespace AgenUnLink
{
	enum class ETermEvent : uint8
	{
		Connected,     // the host accepted the token
		Output,        // Bytes
		Exit,          // ExitCode: the program in the terminal has ended
		Message,       // Bytes: one message of the chat helper, JSON in UTF-8
		Disconnected   // always the last event of a connection, also of one that never came about
	};

	struct FTermEvent
	{
		ETermEvent Type = ETermEvent::Disconnected;
		TArray<uint8> Bytes;
		int32 ExitCode = 0;
	};

	/**
	 * The editor's end of a connection to the terminal host or the chat helper. All calls come from one thread and none of them waits for the network:
	 * reading and writing have threads of their own, and what arrives is collected with Poll().
	 */
	class AGENUNLINKEDITOR_API FTerminalClient
	{
	public:
		FTerminalClient();
		~FTerminalClient();
		UE_NONCOPYABLE(FTerminalClient);

		/** Drops a connection there is, then connects to 127.0.0.1:Port. The outcome is an event. */
		void Connect(int32 Port, const FString& Token, int32 MaxFrameBytes = FTerminalFrameDecoder::MaxPayloadBytes);

		/** Ends the connection; its events that were not collected are dropped. */
		void Disconnect();

		/** Whether the host has accepted the connection and it still stands. */
		bool IsConnected() const;

		/** Sent in order, once the host has accepted the connection. Dropped when there is none. */
		void SendInput(TConstArrayView<uint8> Bytes);
		void SendResize(int32 Cols, int32 Rows);
		/** A command for the chat helper. */
		void SendMessage(const FString& Json);

		/** The next event, oldest first. False when there is none now. */
		bool Poll(FTermEvent& OutEvent);

	private:
		struct FConnection;
		TUniquePtr<FConnection> Connection;
	};
}
