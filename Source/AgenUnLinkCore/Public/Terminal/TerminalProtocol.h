#pragma once

#include "CoreMinimal.h"

namespace AgenUnLink
{
	/** Frame type codes. Wire layout of every frame: [1 byte type][4 bytes payload length, unsigned big-endian][payload]. */
	namespace TermFrame
	{
		inline constexpr uint8 Auth   = 0x00;	// editor -> host: token, UTF-8
		inline constexpr uint8 Input  = 0x01;	// editor -> host: bytes for the PTY
		inline constexpr uint8 Resize = 0x02;	// editor -> host: cols uint16 BE, rows uint16 BE
		inline constexpr uint8 Ping   = 0x03;	// editor -> host: empty
		inline constexpr uint8 ChatCommand = 0x10;	// editor -> chat helper: JSON, UTF-8
		inline constexpr uint8 Hello  = 0x80;	// host -> editor: cols uint16 BE, rows uint16 BE
		inline constexpr uint8 Output = 0x81;	// host -> editor: raw PTY bytes
		inline constexpr uint8 Exit   = 0x82;	// host -> editor: exit code int32 BE
		inline constexpr uint8 Pong   = 0x83;	// host -> editor: empty
		inline constexpr uint8 ChatEvent = 0x90;	// chat helper -> editor: JSON, UTF-8
	}

	/** Largest payload the pty-host accepts in one frame (protocol.js MAX_FRAME_PAYLOAD). */
	inline constexpr int32 MaxHostFramePayloadBytes = 1024 * 1024;
	/** Default largest payload of one INPUT frame produced by EncodeInputFrames. */
	inline constexpr int32 MaxInputFramePayloadBytes = 64 * 1024;

	struct FTerminalFrame
	{
		uint8 Type = 0;
		TArray<uint8> Payload;
	};

	/** One frame: 5 + Payload.Num() bytes. Any type code, any payload size. Pure. */
	AGENUNLINKCORE_API TArray<uint8> EncodeFrame(uint8 Type, TConstArrayView<uint8> Payload);

	/** AUTH frame; payload = Token as UTF-8, no terminator. An empty token gives a 5-byte frame. */
	AGENUNLINKCORE_API TArray<uint8> EncodeAuthFrame(const FString& Token);

	/**
	 * Zero or more INPUT frames, concatenated, ready for one socket send. Every payload has at most
	 * MaxPayloadBytes bytes (the argument is clamped to 4..MaxHostFramePayloadBytes) and no cut falls
	 * inside a UTF-8 sequence. Empty Bytes gives an empty array (no frame).
	 */
	AGENUNLINKCORE_API TArray<uint8> EncodeInputFrames(TConstArrayView<uint8> Bytes, int32 MaxPayloadBytes = MaxInputFramePayloadBytes);

	/** RESIZE frame; Cols and Rows are each saturated to 0..65535 and written as uint16 big-endian. */
	AGENUNLINKCORE_API TArray<uint8> EncodeResizeFrame(int32 Cols, int32 Rows);

	/** PING frame: 03 00 00 00 00. */
	AGENUNLINKCORE_API TArray<uint8> EncodePingFrame();

	/** True when Frame.Type is Hello and the payload has at least 4 bytes; outputs are untouched on false. */
	AGENUNLINKCORE_API bool DecodeHelloFrame(const FTerminalFrame& Frame, int32& OutCols, int32& OutRows);

	/** True when Frame.Type is Exit and the payload has at least 4 bytes (signed big-endian); output untouched on false. */
	AGENUNLINKCORE_API bool DecodeExitFrame(const FTerminalFrame& Frame, int32& OutExitCode);

	/** Incremental decoder for the host -> editor stream. Not thread-safe: one thread calls Push. */
	class AGENUNLINKCORE_API FTerminalFrameDecoder
	{
	public:
		/** Largest payload length a header may announce unless the constructor is told otherwise: 16 MiB. */
		static constexpr int32 MaxPayloadBytes = 16 * 1024 * 1024;

		explicit FTerminalFrameDecoder(int32 InMaxPayload = MaxPayloadBytes) : MaxPayload(InMaxPayload) {}

		/**
		 * Appends every frame completed by Chunk to OutFrames (existing elements are kept) and keeps the
		 * incomplete tail for the next call. Returns false once a header announces more than the limit:
		 * frames completed before that header in the same call are still appended, the buffer is discarded,
		 * and every later call returns false and appends nothing.
		 */
		bool Push(TConstArrayView<uint8> Chunk, TArray<FTerminalFrame>& OutFrames);

		bool HasError() const { return bError; }
		/** Bytes received and not yet returned as a frame. 0 after an error. */
		int32 BufferedBytes() const { return Buffer.Num(); }

	private:
		TArray<uint8> Buffer;
		int32 MaxPayload;
		bool bError = false;
	};
}
