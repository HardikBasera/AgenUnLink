#include "Bridge/LineFramer.h"
#include "Containers/StringConv.h"

namespace AgenUnLink
{
	namespace
	{
		/** Decodes one line (the bytes before its '\n') and appends it, unless it is empty. */
		void AppendFramedLine(TConstArrayView<uint8> Line, TArray<FString>& OutLines)
		{
			if (Line.Num() > 0 && Line.Last() == '\r')
			{
				Line.LeftChopInline(1);
			}
			if (Line.Num() > 0)
			{
				const FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(Line.GetData()), Line.Num());
				// Not FString(int32, const TCHAR*): that constructor yields an empty string when the
				// first character is NUL.
				OutLines.Add(FString::ConstructFromPtrSize(Conv.Get(), Conv.Length()));
			}
		}
	}

	FLineFramer::FLineFramer(int32 InMaxLineBytes)
		: MaxLineBytes(InMaxLineBytes)
	{
	}

	bool FLineFramer::Push(TConstArrayView<uint8> Bytes, TArray<FString>& OutLines)
	{
		if (bPoisoned)
		{
			return false;
		}

		// Buffer holds the start of a line whose '\n' has not arrived yet, so it never contains one.
		// Only the new bytes are searched: every byte is tested once, however the stream is chunked.
		TConstArrayView<uint8> Rest = Bytes;
		while (Rest.Num() > 0)
		{
			const int32 NewlineAt = Rest.Find(uint8('\n'));
			const int32 PieceNum = (NewlineAt == INDEX_NONE) ? Rest.Num() : NewlineAt;

			// The piece belongs to the current line, complete or not. Checked before anything is
			// copied, so Buffer never grows past MaxLineBytes.
			if (PieceNum > MaxLineBytes - Buffer.Num())
			{
				bPoisoned = true;
				Buffer.Empty();
				return false;
			}

			if (NewlineAt == INDEX_NONE)
			{
				Buffer.Append(Rest.GetData(), PieceNum);
				break;
			}

			if (Buffer.Num() == 0)
			{
				AppendFramedLine(Rest.Left(PieceNum), OutLines);
			}
			else
			{
				Buffer.Append(Rest.GetData(), PieceNum);
				AppendFramedLine(Buffer, OutLines);
				Buffer.Reset();
			}
			Rest.RightChopInline(NewlineAt + 1);
		}
		return true;
	}
}
