#include "Terminal/TerminalProtocol.h"
#include "Containers/StringConv.h"

namespace AgenUnLink
{
	namespace TerminalProtocolPrivate
	{
		constexpr int32 HeaderBytes = 5;

		/** Appends [Type][length, 4 bytes big-endian][Payload] to Out. */
		void AppendFrame(TArray<uint8>& Out, uint8 Type, TConstArrayView<uint8> Payload)
		{
			const uint32 Len = static_cast<uint32>(Payload.Num());
			Out.Add(Type);
			Out.Add(static_cast<uint8>(Len >> 24));
			Out.Add(static_cast<uint8>(Len >> 16));
			Out.Add(static_cast<uint8>(Len >> 8));
			Out.Add(static_cast<uint8>(Len));
			Out.Append(Payload.GetData(), Payload.Num());
		}

		uint32 ReadUint32BigEndian(const uint8* Data)
		{
			return (static_cast<uint32>(Data[0]) << 24) | (static_cast<uint32>(Data[1]) << 16)
				| (static_cast<uint32>(Data[2]) << 8) | static_cast<uint32>(Data[3]);
		}

		bool IsUtf8Continuation(uint8 Byte)
		{
			return (Byte & 0xC0) == 0x80;
		}
	}

	TArray<uint8> EncodeFrame(uint8 Type, TConstArrayView<uint8> Payload)
	{
		TArray<uint8> Out;
		Out.Reserve(TerminalProtocolPrivate::HeaderBytes + Payload.Num());
		TerminalProtocolPrivate::AppendFrame(Out, Type, Payload);
		return Out;
	}

	TArray<uint8> EncodeAuthFrame(const FString& Token)
	{
		const FTCHARToUTF8 Utf8(*Token, Token.Len());
		return EncodeFrame(TermFrame::Auth, TConstArrayView<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
	}

	TArray<uint8> EncodeInputFrames(TConstArrayView<uint8> Bytes, int32 MaxPayloadBytes)
	{
		using namespace TerminalProtocolPrivate;

		const int32 Max = FMath::Clamp(MaxPayloadBytes, 4, MaxHostFramePayloadBytes);
		const int32 Total = Bytes.Num();

		TArray<uint8> Out;
		if (Total == 0)
		{
			return Out;
		}
		// Size for cuts at the limit; cuts moved back for UTF-8 can add a few frames, which grow the array as usual.
		Out.Reserve(static_cast<int32>(FMath::Min<int64>(MAX_int32, int64(Total) + int64(HeaderBytes) * (Total / Max + 1))));
		int32 Start = 0;
		while (Start < Total)
		{
			// Total - Start cannot overflow; Start + Max is only formed when it is below Total.
			const int32 HardCut = (Total - Start > Max) ? Start + Max : Total;
			int32 Cut = HardCut;
			if (Cut < Total)
			{
				// Bytes[Cut] would start the next frame: move the cut back to the lead byte of its sequence.
				// Max >= 4 and at most 3 steps, so Cut stays above Start.
				for (int32 Step = 0; Step < 3 && IsUtf8Continuation(Bytes[Cut]); ++Step)
				{
					--Cut;
				}
				if (IsUtf8Continuation(Bytes[Cut]))
				{
					// Four continuation bytes in a row is not UTF-8: cut at the limit anyway.
					Cut = HardCut;
				}
			}
			AppendFrame(Out, TermFrame::Input, Bytes.Slice(Start, Cut - Start));
			Start = Cut;
		}
		return Out;
	}

	TArray<uint8> EncodeResizeFrame(int32 Cols, int32 Rows)
	{
		const int32 C = FMath::Clamp(Cols, 0, 65535);
		const int32 R = FMath::Clamp(Rows, 0, 65535);
		const uint8 Payload[4] = {
			static_cast<uint8>(C >> 8), static_cast<uint8>(C & 0xFF),
			static_cast<uint8>(R >> 8), static_cast<uint8>(R & 0xFF)
		};
		return EncodeFrame(TermFrame::Resize, TConstArrayView<uint8>(Payload, 4));
	}

	TArray<uint8> EncodePingFrame()
	{
		return EncodeFrame(TermFrame::Ping, TConstArrayView<uint8>());
	}

	bool DecodeHelloFrame(const FTerminalFrame& Frame, int32& OutCols, int32& OutRows)
	{
		if (Frame.Type != TermFrame::Hello || Frame.Payload.Num() < 4)
		{
			return false;
		}
		const uint8* P = Frame.Payload.GetData();
		OutCols = (static_cast<int32>(P[0]) << 8) | static_cast<int32>(P[1]);
		OutRows = (static_cast<int32>(P[2]) << 8) | static_cast<int32>(P[3]);
		return true;
	}

	bool DecodeExitFrame(const FTerminalFrame& Frame, int32& OutExitCode)
	{
		if (Frame.Type != TermFrame::Exit || Frame.Payload.Num() < 4)
		{
			return false;
		}
		OutExitCode = static_cast<int32>(TerminalProtocolPrivate::ReadUint32BigEndian(Frame.Payload.GetData()));
		return true;
	}

	bool FTerminalFrameDecoder::Push(TConstArrayView<uint8> Chunk, TArray<FTerminalFrame>& OutFrames)
	{
		using namespace TerminalProtocolPrivate;

		if (bError)
		{
			return false;
		}

		Buffer.Append(Chunk.GetData(), Chunk.Num());

		int32 Consumed = 0;
		while (Buffer.Num() - Consumed >= HeaderBytes)
		{
			const uint8* Header = Buffer.GetData() + Consumed;
			const uint32 Len = ReadUint32BigEndian(Header + 1);
			if (Len > static_cast<uint32>(MaxPayloadBytes))
			{
				bError = true;
				Buffer.Empty();
				return false;
			}
			const int32 PayloadBytes = static_cast<int32>(Len);
			if (Buffer.Num() - Consumed - HeaderBytes < PayloadBytes)
			{
				break;
			}
			FTerminalFrame& Frame = OutFrames.AddDefaulted_GetRef();
			Frame.Type = Header[0];
			Frame.Payload.Append(Header + HeaderBytes, PayloadBytes);
			Consumed += HeaderBytes + PayloadBytes;
		}

		if (Consumed > 0)
		{
			Buffer.RemoveAt(0, Consumed);
		}
		return true;
	}
}
