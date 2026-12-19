#include "Terminal/TerminalInput.h"

namespace AgenUnLink
{
	namespace
	{
		TArray<uint8> TermInputBytes(const FString& Text)
		{
			const FTCHARToUTF8 Utf8(*Text, Text.Len());
			return TArray<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		}

		/** ESC [ <final>, ESC O <final> in application mode, ESC [ 1 ; <mod> <final> with modifiers. */
		TArray<uint8> TermInputCursorKey(TCHAR Final, uint8 Mods, bool bSs3)
		{
			if (Mods != 0)
			{
				return TermInputBytes(FString::Printf(TEXT("\x1B[1;%d%c"), 1 + Mods, Final));
			}
			return TermInputBytes(FString::Printf(TEXT("\x1B%c%c"), bSs3 ? TEXT('O') : TEXT('['), Final));
		}

		/** ESC [ <number> ~, ESC [ <number> ; <mod> ~ with modifiers. */
		TArray<uint8> TermInputTildeKey(int32 Number, uint8 Mods)
		{
			return TermInputBytes(Mods != 0
				? FString::Printf(TEXT("\x1B[%d;%d~"), Number, 1 + Mods)
				: FString::Printf(TEXT("\x1B[%d~"), Number));
		}

		bool TermInputIsPrintable(uint32 C)
		{
			return C >= 0x20 && !(C >= 0x7F && C <= 0x9F) && !(C >= 0xD800 && C <= 0xDFFF) && C <= 0x10FFFF;
		}

		TArray<uint8> TermInputUtf8(uint32 C)
		{
			if (C < 0x80)
			{
				return { uint8(C) };
			}
			if (C < 0x800)
			{
				return { uint8(0xC0 | (C >> 6)), uint8(0x80 | (C & 0x3F)) };
			}
			if (C < 0x10000)
			{
				return { uint8(0xE0 | (C >> 12)), uint8(0x80 | ((C >> 6) & 0x3F)), uint8(0x80 | (C & 0x3F)) };
			}
			return { uint8(0xF0 | (C >> 18)), uint8(0x80 | ((C >> 12) & 0x3F)), uint8(0x80 | ((C >> 6) & 0x3F)), uint8(0x80 | (C & 0x3F)) };
		}

		TArray<uint8> TermInputCharacter(uint32 C, bool bShift, bool bAlt, bool bCtrl)
		{
			const bool bLetter = (C >= 'a' && C <= 'z') || (C >= 'A' && C <= 'Z');
			if (bCtrl && !bAlt)
			{
				return bLetter && !bShift ? TArray<uint8>{ uint8(C & 0x1F) } : TArray<uint8>();
			}
			if (bAlt && !bCtrl && bLetter)
			{
				// Bit 0x20 is the only difference between the cases of an ASCII letter.
				return { 0x1B, uint8(bShift ? (C & ~0x20u) : (C | 0x20u)) };
			}
			return TermInputIsPrintable(C) ? TermInputUtf8(C) : TArray<uint8>();
		}
	}

	TArray<uint8> EncodeKey(ETermKey Key, uint8 Mods, uint32 CodePoint, const FTerminalModes& Modes)
	{
		Mods &= uint8(ETermMods::Shift | ETermMods::Alt | ETermMods::Ctrl);
		const bool bShift = (Mods & uint8(ETermMods::Shift)) != 0;
		const bool bAlt = (Mods & uint8(ETermMods::Alt)) != 0;
		const bool bCtrl = (Mods & uint8(ETermMods::Ctrl)) != 0;
		const bool bSs3 = Modes.bApplicationCursorKeys;

		switch (Key)
		{
		case ETermKey::Character: return TermInputCharacter(CodePoint, bShift, bAlt, bCtrl);
		case ETermKey::Enter:
		case ETermKey::KeypadEnter: return { '\r' };
		case ETermKey::Escape: return { 0x1B };
		case ETermKey::Tab: return bShift ? TArray<uint8>{ 0x1B, '[', 'Z' } : TArray<uint8>{ '\t' };
		case ETermKey::Backspace:
			if (bCtrl)
			{
				return { 0x17 };
			}
			return bAlt ? TArray<uint8>{ 0x1B, 0x7F } : TArray<uint8>{ 0x7F };

		case ETermKey::Up: return TermInputCursorKey(TEXT('A'), Mods, bSs3);
		case ETermKey::Down: return TermInputCursorKey(TEXT('B'), Mods, bSs3);
		case ETermKey::Right: return TermInputCursorKey(TEXT('C'), Mods, bSs3);
		case ETermKey::Left: return TermInputCursorKey(TEXT('D'), Mods, bSs3);
		case ETermKey::Home: return TermInputCursorKey(TEXT('H'), Mods, bSs3);
		case ETermKey::End: return TermInputCursorKey(TEXT('F'), Mods, bSs3);

		case ETermKey::Insert: return TermInputTildeKey(2, Mods);
		case ETermKey::Delete: return TermInputTildeKey(3, Mods);
		case ETermKey::PageUp: return bShift ? TArray<uint8>() : TermInputTildeKey(5, Mods);
		case ETermKey::PageDown: return bShift ? TArray<uint8>() : TermInputTildeKey(6, Mods);

		case ETermKey::F1: return TermInputCursorKey(TEXT('P'), Mods, true);
		case ETermKey::F2: return TermInputCursorKey(TEXT('Q'), Mods, true);
		case ETermKey::F3: return TermInputCursorKey(TEXT('R'), Mods, true);
		case ETermKey::F4: return TermInputCursorKey(TEXT('S'), Mods, true);
		case ETermKey::F5: return TermInputTildeKey(15, Mods);
		case ETermKey::F6: return TermInputTildeKey(17, Mods);
		case ETermKey::F7: return TermInputTildeKey(18, Mods);
		case ETermKey::F8: return TermInputTildeKey(19, Mods);
		case ETermKey::F9: return TermInputTildeKey(20, Mods);
		case ETermKey::F10: return TermInputTildeKey(21, Mods);
		case ETermKey::F11: return TermInputTildeKey(23, Mods);
		case ETermKey::F12: return TermInputTildeKey(24, Mods);
		}
		return {};
	}

	TArray<uint8> EncodePaste(const FString& Text, const FTerminalModes& Modes)
	{
		FString Body = Text.Replace(TEXT("\r\n"), TEXT("\r"), ESearchCase::CaseSensitive);
		Body.ReplaceCharInline(TEXT('\n'), TEXT('\r'), ESearchCase::CaseSensitive);

		// Repeated: taking one marker out can join the text around it into another one.
		const FString EndMarker = TEXT("\x1B[201~");
		const FString EndMarker8Bit = FString::Chr(TCHAR(0x9B)) + TEXT("201~");
		while (Body.ReplaceInline(*EndMarker, TEXT(""), ESearchCase::CaseSensitive) > 0
			|| Body.ReplaceInline(*EndMarker8Bit, TEXT(""), ESearchCase::CaseSensitive) > 0)
		{
		}
		if (Body.IsEmpty())
		{
			return {};
		}
		return TermInputBytes(Modes.bBracketedPaste ? TEXT("\x1B[200~") + Body + EndMarker : Body);
	}

	TArray<uint8> EncodeMouseSgr(ETermMouseEvent Event, int32 Button, int32 Col, int32 Row, uint8 Mods, const FTerminalModes& Modes)
	{
		ETerminalMouseTracking Needed = ETerminalMouseTracking::Press;
		int32 Code = Button;
		switch (Event)
		{
		case ETermMouseEvent::Press:
		case ETermMouseEvent::Release:
			break;
		case ETermMouseEvent::Drag:
			Needed = ETerminalMouseTracking::Drag;
			Code = Button + 32;
			break;
		case ETermMouseEvent::Move:
			Needed = ETerminalMouseTracking::Any;
			Code = 35;
			break;
		case ETermMouseEvent::WheelUp: Code = 64; break;
		case ETermMouseEvent::WheelDown: Code = 65; break;
		}
		const bool bUsesButton = Event == ETermMouseEvent::Press || Event == ETermMouseEvent::Release || Event == ETermMouseEvent::Drag;
		if (!Modes.bMouseSgr || Modes.MouseTracking < Needed || (bUsesButton && (Button < 0 || Button > 2)))
		{
			return {};
		}
		// ETermMods is Shift 1, Alt 2, Ctrl 4; a report has them at 4, 8 and 16.
		Code += (Mods & 7) << 2;
		return TermInputBytes(FString::Printf(TEXT("\x1B[<%d;%d;%d%c"), Code, FMath::Max(Col, 1), FMath::Max(Row, 1),
			Event == ETermMouseEvent::Release ? TEXT('m') : TEXT('M')));
	}
}
