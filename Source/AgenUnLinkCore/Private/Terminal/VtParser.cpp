#include "Terminal/VtParser.h"

namespace AgenUnLink
{
	namespace VtParserPrivate
	{
		constexpr uint8 Bel = 0x07;
		constexpr uint8 Can = 0x18;
		constexpr uint8 Sub = 0x1A;
		constexpr uint8 Esc = 0x1B;
		constexpr uint8 Del = 0x7F;
		constexpr uint32 ReplacementCharacter = 0xFFFD;

		uint8 ToByte(int32 Value)
		{
			return static_cast<uint8>(FMath::Min(Value, 255));
		}

		/** One reply, built in place. The longest is a cursor position: ESC [ row ; column R. */
		struct FReplyBuilder
		{
			uint8 Bytes[32];
			int32 Num = 0;

			void Add(uint8 Byte)
			{
				Bytes[Num++] = Byte;
			}

			void AddDecimal(int32 Value)
			{
				uint8 Digits[10];
				int32 Count = 0;
				do
				{
					Digits[Count++] = static_cast<uint8>('0' + Value % 10);
					Value /= 10;
				}
				while (Value > 0);
				while (Count > 0)
				{
					Add(Digits[--Count]);
				}
			}

			TConstArrayView<uint8> View() const
			{
				return MakeConstArrayView(Bytes, Num);
			}
		};
	}

	using namespace VtParserPrivate;

	FVtParser::FVtParser(FScreenBuffer& InBuffer)
		: Buffer(InBuffer)
	{
	}

	void FVtParser::Feed(TConstArrayView<uint8> Bytes)
	{
		for (const uint8 Byte : Bytes)
		{
			Consume(Byte);
		}
	}

	const FTerminalModes& FVtParser::Modes() const
	{
		ModeState.bCursorVisible = Buffer.bCursorVisible;
		ModeState.bAltScreen = Buffer.IsAltScreen();
		return ModeState;
	}

	void FVtParser::Consume(uint8 Byte)
	{
		if (State == EState::Ground)
		{
			ConsumeGround(Byte);
			return;
		}
		if (State == EState::String)
		{
			ConsumeString(Byte);
			return;
		}

		// Inside an escape or control sequence.
		if (Byte == Esc)
		{
			State = EState::Escape;
		}
		else if (Byte == Can || Byte == Sub)
		{
			State = EState::Ground;
		}
		else if (Byte < 0x20)
		{
			ExecuteControl(Byte);
		}
		else if (Byte >= Del)
		{
			// Not part of any sequence: ignored, and the sequence goes on.
		}
		else if (State == EState::Csi)
		{
			ConsumeCsi(Byte);
		}
		else if (State == EState::Escape)
		{
			ConsumeEscape(Byte);
		}
		else if (Byte >= 0x30)
		{
			// The final byte after intermediates: charset designations and the like, none of which has an effect.
			State = EState::Ground;
		}
	}

	void FVtParser::ConsumeGround(uint8 Byte)
	{
		if (Utf8Needed > 0)
		{
			if (Byte >= Utf8Min && Byte <= Utf8Max)
			{
				Utf8Value = (Utf8Value << 6) | (Byte & 0x3F);
				Utf8Min = 0x80;
				Utf8Max = 0xBF;
				if (--Utf8Needed == 0)
				{
					Print(Utf8Value);
				}
				return;
			}
			// The sequence was cut short. This byte is not part of it and is handled on its own below.
			Utf8Needed = 0;
			Print(ReplacementCharacter);
		}

		if (Byte == Esc)
		{
			State = EState::Escape;
		}
		else if (Byte < 0x20)
		{
			ExecuteControl(Byte);
		}
		else if (Byte < Del)
		{
			Print(Byte);
		}
		else if (Byte > Del)
		{
			BeginUtf8(Byte);
		}
	}

	void FVtParser::ConsumeString(uint8 Byte)
	{
		if (Byte == Esc)
		{
			// Either the first byte of ST, whose second byte has no effect as an escape, or a new sequence.
			State = EState::Escape;
		}
		else if (Byte == Bel || Byte == Can || Byte == Sub)
		{
			State = EState::Ground;
		}
		else if (StringBytes == MaxStringBytes)
		{
			// Unterminated, or not for us: what follows is shown rather than swallowed for ever.
			State = EState::Ground;
			ConsumeGround(Byte);
		}
		else
		{
			++StringBytes;
		}
	}

	void FVtParser::ConsumeEscape(uint8 Byte)
	{
		if (Byte < 0x30)
		{
			State = EState::EscapeIntermediate;
			return;
		}

		State = EState::Ground;
		switch (Byte)
		{
		case '[':
			BeginCsi();
			break;
		case ']': // OSC
		case 'P': // DCS
		case '_': // APC
		case '^': // PM
		case 'X': // SOS
			StringBytes = 0;
			State = EState::String;
			break;
		case '7':
			Buffer.SaveCursor();
			break;
		case '8':
			Buffer.RestoreCursor();
			break;
		case 'D': // index
			Buffer.LineFeed();
			break;
		case 'E': // next line
			Buffer.CarriageReturn();
			Buffer.LineFeed();
			break;
		case 'M': // reverse index
			if (Buffer.CursorRow() == Buffer.ScrollTop())
			{
				Buffer.ScrollDown(1);
			}
			else
			{
				Buffer.MoveBy(-1, 0);
			}
			break;
		default:
			break;
		}
	}

	void FVtParser::ExecuteControl(uint8 Byte)
	{
		switch (Byte)
		{
		case '\r':
			Buffer.CarriageReturn();
			break;
		case '\n':
		case '\v':
		case '\f':
			Buffer.LineFeed();
			break;
		case '\b':
			Buffer.Backspace();
			break;
		case '\t':
			Buffer.Tab();
			break;
		default:
			break;
		}
	}

	void FVtParser::BeginUtf8(uint8 Byte)
	{
		// The narrowed range after some lead bytes excludes overlong forms, surrogates and values above U+10FFFF.
		Utf8Min = 0x80;
		Utf8Max = 0xBF;
		if (Byte >= 0xC2 && Byte <= 0xDF)
		{
			Utf8Needed = 1;
			Utf8Value = Byte & 0x1F;
		}
		else if (Byte >= 0xE0 && Byte <= 0xEF)
		{
			Utf8Needed = 2;
			Utf8Value = Byte & 0x0F;
			if (Byte == 0xE0)
			{
				Utf8Min = 0xA0;
			}
			else if (Byte == 0xED)
			{
				Utf8Max = 0x9F;
			}
		}
		else if (Byte >= 0xF0 && Byte <= 0xF4)
		{
			Utf8Needed = 3;
			Utf8Value = Byte & 0x07;
			if (Byte == 0xF0)
			{
				Utf8Min = 0x90;
			}
			else if (Byte == 0xF4)
			{
				Utf8Max = 0x8F;
			}
		}
		else
		{
			Print(ReplacementCharacter);
		}
	}

	void FVtParser::Print(uint32 CodePoint)
	{
		if (!ModeState.bAutoWrap)
		{
			// Without wrapping, printing past the edge overwrites the last cell, or the last two for a wide character.
			int32 Width = TerminalCharWidth(CodePoint);
			if (Width == 2 && Buffer.Cols() < 2)
			{
				Width = 1;
			}
			if (Width > 0 && Buffer.CursorCol() + Width > Buffer.Cols())
			{
				Buffer.MoveTo(Buffer.CursorRow(), Buffer.Cols() - Width);
			}
		}
		Buffer.Put(CodePoint);
	}

	void FVtParser::BeginCsi()
	{
		State = EState::Csi;
		ParamCount = 0;
		Prefix = 0;
		bDroppingParam = false;
		bIntermediate = false;
		bColon = false;
		bInvalid = false;
	}

	void FVtParser::AddParam(bool bIsSub)
	{
		if (ParamCount == MaxParams)
		{
			bDroppingParam = true;
			return;
		}
		Params[ParamCount] = 0;
		SubParam[ParamCount] = bIsSub;
		++ParamCount;
	}

	void FVtParser::ConsumeCsi(uint8 Byte)
	{
		if (Byte >= 0x40)
		{
			State = EState::Ground;
			DispatchCsi(Byte);
		}
		else if (Byte < 0x30)
		{
			bIntermediate = true;
		}
		else if (Byte >= 0x3C) // < = > ?
		{
			if (Prefix == 0 && ParamCount == 0 && !bIntermediate && !bInvalid)
			{
				Prefix = Byte;
			}
			else
			{
				bInvalid = true;
			}
		}
		else if (bIntermediate)
		{
			bInvalid = true; // parameters come before intermediates
		}
		else
		{
			if (ParamCount == 0)
			{
				AddParam(false);
			}
			if (Byte == ';' || Byte == ':')
			{
				bColon |= Byte == ':';
				AddParam(Byte == ':');
			}
			else if (!bDroppingParam)
			{
				int32& Value = Params[ParamCount - 1];
				Value = static_cast<int32>(FMath::Min<int64>(static_cast<int64>(Value) * 10 + (Byte - '0'), MaxParamValue));
			}
		}
	}

	int32 FVtParser::Param(int32 Index, int32 Default) const
	{
		return Index < ParamCount && Params[Index] > 0 ? Params[Index] : Default;
	}

	void FVtParser::DispatchCsi(uint8 Final)
	{
		if (bInvalid || bIntermediate || (bColon && Final != 'm'))
		{
			return;
		}

		if (Prefix == '?')
		{
			switch (Final)
			{
			case 'h':
			case 'l':
				SetPrivateModes(Final == 'h');
				break;
			case 'J':
				Buffer.EraseInDisplay(Param(0, 0));
				break;
			case 'K':
				Buffer.EraseInLine(Param(0, 0));
				break;
			default:
				break;
			}
			return;
		}
		if (Prefix != 0)
		{
			return;
		}

		const int32 Count = Param(0, 1);
		switch (Final)
		{
		case 'H':
		case 'f':
			Buffer.MoveTo(Param(0, 1) - 1, Param(1, 1) - 1);
			break;
		case 'A':
			Buffer.MoveBy(-Count, 0);
			break;
		case 'B':
			Buffer.MoveBy(Count, 0);
			break;
		case 'C':
			Buffer.MoveBy(0, Count);
			break;
		case 'D':
			Buffer.MoveBy(0, -Count);
			break;
		case 'J':
			Buffer.EraseInDisplay(Param(0, 0));
			break;
		case 'K':
			Buffer.EraseInLine(Param(0, 0));
			break;
		case 'm':
			ApplySgr();
			break;
		case 'r':
			Buffer.SetScrollRegion(Param(0, 1) - 1, Param(1, Buffer.Rows()) - 1);
			break;
		case 'L':
			Buffer.InsertLines(Count);
			break;
		case 'M':
			Buffer.DeleteLines(Count);
			break;
		case '@':
			Buffer.InsertChars(Count);
			break;
		case 'P':
			Buffer.DeleteChars(Count);
			break;
		case 'X':
			Buffer.EraseChars(Count);
			break;
		case 'S':
			Buffer.ScrollUp(Count);
			break;
		case 'T':
			// With more parameters this is xterm's highlight tracking.
			if (ParamCount <= 1)
			{
				Buffer.ScrollDown(Count);
			}
			break;
		case 's':
			if (ParamCount == 0)
			{
				Buffer.SaveCursor();
			}
			break;
		case 'u':
			if (ParamCount == 0)
			{
				Buffer.RestoreCursor();
			}
			break;
		case 'n':
			if (Param(0, 0) == 5)
			{
				ReplyStatus();
			}
			else if (Param(0, 0) == 6)
			{
				ReplyCursorPosition();
			}
			break;
		case 'c':
			if (Param(0, 0) == 0)
			{
				ReplyDeviceAttributes();
			}
			break;
		default:
			break;
		}
	}

	void FVtParser::SetPrivateModes(bool bOn)
	{
		for (int32 Index = 0; Index < ParamCount; ++Index)
		{
			switch (Params[Index])
			{
			case 1:
				ModeState.bApplicationCursorKeys = bOn;
				break;
			case 7:
				ModeState.bAutoWrap = bOn;
				break;
			case 25:
				Buffer.bCursorVisible = bOn;
				break;
			case 47:
			case 1047:
			case 1049:
				Buffer.SetAltScreen(bOn);
				break;
			case 1000:
				ModeState.MouseTracking = bOn ? ETerminalMouseTracking::Press : ETerminalMouseTracking::None;
				break;
			case 1002:
				ModeState.MouseTracking = bOn ? ETerminalMouseTracking::Drag : ETerminalMouseTracking::None;
				break;
			case 1003:
				ModeState.MouseTracking = bOn ? ETerminalMouseTracking::Any : ETerminalMouseTracking::None;
				break;
			case 1006:
				ModeState.bMouseSgr = bOn;
				break;
			case 2004:
				ModeState.bBracketedPaste = bOn;
				break;
			default:
				break;
			}
		}
	}

	void FVtParser::ApplySgr()
	{
		if (ParamCount == 0)
		{
			Buffer.ResetPen();
			return;
		}

		int32 Index = 0;
		while (Index < ParamCount)
		{
			const int32 Code = Params[Index];
			const int32 GroupStart = Index + 1;
			int32 GroupEnd = GroupStart; // the colon-separated values that belong to Code
			while (GroupEnd < ParamCount && SubParam[GroupEnd])
			{
				++GroupEnd;
			}
			Index = GroupEnd;

			if (Code != 38 && Code != 48 && Code != 58)
			{
				ApplySgrCode(Code, GroupEnd > GroupStart && Params[GroupStart] == 0);
				continue;
			}

			FTerminalColor Color;
			if (GroupEnd > GroupStart)
			{
				if (!ParseColonColor(GroupStart, GroupEnd, Color))
				{
					continue;
				}
			}
			else
			{
				const int32 Taken = ParseSemicolonColor(GroupStart, Color);
				if (Taken == 0)
				{
					// How many of the numbers belong to the broken colour is unknown: read as codes they would set attributes.
					return;
				}
				Index = GroupStart + Taken;
			}

			if (Code == 38)
			{
				Buffer.Pen.Fg = Color;
			}
			else if (Code == 48)
			{
				Buffer.Pen.Bg = Color;
			}
			// 58 is the underline colour, which is not drawn.
		}
	}

	void FVtParser::ApplySgrCode(int32 Code, bool bGroupStartsWithZero)
	{
		FTerminalPen& Pen = Buffer.Pen;
		switch (Code)
		{
		case 0:
			Buffer.ResetPen();
			return;
		case 1:
		case 2:
		case 3:
		case 7:
		case 9:
			// The bit of a style is the number of its code.
			EnumAddFlags(Pen.Attrs, static_cast<ETerminalStyle>(1 << Code));
			return;
		case 4:
			if (bGroupStartsWithZero) // 4:0 is "no underline"
			{
				EnumRemoveFlags(Pen.Attrs, ETerminalStyle::Underline);
			}
			else
			{
				EnumAddFlags(Pen.Attrs, ETerminalStyle::Underline);
			}
			return;
		case 22:
			EnumRemoveFlags(Pen.Attrs, ETerminalStyle::Bold | ETerminalStyle::Faint);
			return;
		case 23:
			EnumRemoveFlags(Pen.Attrs, ETerminalStyle::Italic);
			return;
		case 24:
			EnumRemoveFlags(Pen.Attrs, ETerminalStyle::Underline);
			return;
		case 27:
			EnumRemoveFlags(Pen.Attrs, ETerminalStyle::Reverse);
			return;
		case 29:
			EnumRemoveFlags(Pen.Attrs, ETerminalStyle::CrossedOut);
			return;
		case 39:
			Pen.Fg = FTerminalColor();
			return;
		case 49:
			Pen.Bg = FTerminalColor();
			return;
		default:
			break;
		}

		if (Code >= 30 && Code <= 37)
		{
			Pen.Fg = FTerminalColor::Indexed16(static_cast<uint8>(Code - 30));
		}
		else if (Code >= 40 && Code <= 47)
		{
			Pen.Bg = FTerminalColor::Indexed16(static_cast<uint8>(Code - 40));
		}
		else if (Code >= 90 && Code <= 97)
		{
			Pen.Fg = FTerminalColor::Indexed16(static_cast<uint8>(Code - 90 + 8));
		}
		else if (Code >= 100 && Code <= 107)
		{
			Pen.Bg = FTerminalColor::Indexed16(static_cast<uint8>(Code - 100 + 8));
		}
	}

	bool FVtParser::ParseColonColor(int32 Start, int32 End, FTerminalColor& OutColor) const
	{
		const int32 Num = End - Start;
		const int32* const Values = Params + Start;
		if (Values[0] == 5 && Num >= 2)
		{
			OutColor = FTerminalColor::Indexed256(ToByte(Values[1]));
			return true;
		}
		if (Values[0] == 2 && Num >= 4)
		{
			// With five values or more the second one is the colour space id.
			const int32* const Rgb = Values + (Num == 4 ? 1 : 2);
			OutColor = FTerminalColor::Rgb(ToByte(Rgb[0]), ToByte(Rgb[1]), ToByte(Rgb[2]));
			return true;
		}
		return false;
	}

	int32 FVtParser::ParseSemicolonColor(int32 Start, FTerminalColor& OutColor) const
	{
		const int32 Num = ParamCount - Start;
		const int32* const Values = Params + Start;
		if (Num >= 2 && Values[0] == 5)
		{
			OutColor = FTerminalColor::Indexed256(ToByte(Values[1]));
			return 2;
		}
		if (Num >= 4 && Values[0] == 2)
		{
			OutColor = FTerminalColor::Rgb(ToByte(Values[1]), ToByte(Values[2]), ToByte(Values[3]));
			return 4;
		}
		return 0;
	}

	void FVtParser::ReplyStatus()
	{
		const uint8 Bytes[] = { Esc, '[', '0', 'n' }; // "ready"
		Reply(Bytes);
	}

	void FVtParser::ReplyCursorPosition()
	{
		FReplyBuilder Builder;
		Builder.Add(Esc);
		Builder.Add('[');
		Builder.AddDecimal(Buffer.CursorRow() + 1);
		Builder.Add(';');
		// With a wrap pending the cursor is past the last column, which is what is reported.
		Builder.AddDecimal(FMath::Min(Buffer.CursorCol(), Buffer.Cols() - 1) + 1);
		Builder.Add('R');
		Reply(Builder.View());
	}

	void FVtParser::ReplyDeviceAttributes()
	{
		const uint8 Bytes[] = { Esc, '[', '?', '1', ';', '2', 'c' }; // a VT100 with advanced video
		Reply(Bytes);
	}

	void FVtParser::Reply(TConstArrayView<uint8> Bytes)
	{
		if (OnReply)
		{
			OnReply(Bytes);
		}
	}
}
