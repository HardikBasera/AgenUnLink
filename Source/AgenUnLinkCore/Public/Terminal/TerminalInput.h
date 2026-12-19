#pragma once

#include "CoreMinimal.h"
#include "Terminal/VtParser.h"

namespace AgenUnLink
{
	/** The keys a terminal encodes. Character is any key that stands for a printable character. F1 to F12 are consecutive. */
	enum class ETermKey : uint8
	{
		Character,
		Enter, KeypadEnter, Escape, Tab, Backspace, Delete, Insert,
		Up, Down, Left, Right, Home, End, PageUp, PageDown,
		F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12
	};

	/** Modifier flags. The values are xterm's: the modifier parameter of a control sequence is 1 + the sum of the flags. */
	enum class ETermMods : uint8 { None = 0, Shift = 1, Alt = 2, Ctrl = 4 };
	ENUM_CLASS_FLAGS(ETermMods);

	enum class ETermMouseEvent : uint8 { Press, Release, Drag, Move, WheelUp, WheelDown };

	/**
	 * Bytes a key press sends to the PTY; empty = the terminal does not handle it. Mods is a sum of ETermMods.
	 * CodePoint is read for ETermKey::Character only: the character typed, or the letter of the key with Ctrl or Alt.
	 * Ctrl and Alt together are AltGr: the character itself is sent. Shift+PageUp and Shift+PageDown are empty: the
	 * view scrolls its scrollback with them. Ctrl+Shift with a letter is empty: those are shortcuts of the view. Pure.
	 */
	AGENUNLINKCORE_API TArray<uint8> EncodeKey(ETermKey Key, uint8 Mods, uint32 CodePoint, const FTerminalModes& Modes);

	/**
	 * Bytes that paste Text: UTF-8, line ends as CR, between ESC [ 200 ~ and ESC [ 201 ~ when the application asked for
	 * bracketed paste. An end marker inside Text is removed, so pasted text cannot leave the brackets. Empty when nothing is left. Pure.
	 */
	AGENUNLINKCORE_API TArray<uint8> EncodePaste(const FString& Text, const FTerminalModes& Modes);

	/**
	 * SGR (1006) report of a mouse event; empty when the application did not ask for this event or not for SGR reports.
	 * Button: 0 left, 1 middle, 2 right; not read for Move and the wheel. Col and Row are 1-based; lower values become 1. Pure.
	 */
	AGENUNLINKCORE_API TArray<uint8> EncodeMouseSgr(ETermMouseEvent Event, int32 Button, int32 Col, int32 Row, uint8 Mods, const FTerminalModes& Modes);
}
