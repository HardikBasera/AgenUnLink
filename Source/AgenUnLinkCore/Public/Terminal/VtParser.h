#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "Terminal/ScreenBuffer.h"

namespace AgenUnLink
{
	/** Mouse reporting level the application asked for. */
	enum class ETerminalMouseTracking : uint8 { None = 0, Press = 1, Drag = 2, Any = 3 };

	/** Terminal modes the view and the input encoder read. Defaults are the power-on state. */
	struct FTerminalModes
	{
		bool bCursorVisible = true;            // DECTCEM, mode 25. Owned by the buffer (FScreenBuffer::bCursorVisible).
		bool bApplicationCursorKeys = false;   // DECCKM, mode 1
		bool bAutoWrap = true;                 // DECAWM, mode 7
		bool bBracketedPaste = false;          // mode 2004
		ETerminalMouseTracking MouseTracking = ETerminalMouseTracking::None;   // modes 1000 / 1002 / 1003
		bool bMouseSgr = false;                // mode 1006
		bool bAltScreen = false;               // modes 47 / 1047 / 1049. Owned by the buffer (FScreenBuffer::IsAltScreen()).

		bool operator==(const FTerminalModes& Other) const
		{
			return bCursorVisible == Other.bCursorVisible
				&& bApplicationCursorKeys == Other.bApplicationCursorKeys
				&& bAutoWrap == Other.bAutoWrap
				&& bBracketedPaste == Other.bBracketedPaste
				&& MouseTracking == Other.MouseTracking
				&& bMouseSgr == Other.bMouseSgr
				&& bAltScreen == Other.bAltScreen;
		}

		bool operator!=(const FTerminalModes& Other) const
		{
			return !(*this == Other);
		}
	};

	/**
	 * VT/ANSI interpreter for one terminal. Owns no thread and no lock: Feed is called from one thread at a time.
	 * Holds a reference to the buffer, which must outlive the parser. Not copyable.
	 *
	 * Sequences it does not know are consumed whole and never printed. Memory use does not depend on the input.
	 */
	class AGENUNLINKCORE_API FVtParser
	{
	public:
		static constexpr int32 MaxParams = 32;               // numeric parameters kept per control sequence
		static constexpr int32 MaxParamValue = 999999999;    // largest parameter value (9 digits); larger numbers become this
		static constexpr int32 MaxStringBytes = 64 * 1024;   // bytes swallowed by one OSC/DCS/APC/PM/SOS string

		explicit FVtParser(FScreenBuffer& InBuffer);
		FVtParser(const FVtParser&) = delete;
		FVtParser& operator=(const FVtParser&) = delete;

		/**
		 * Bytes the terminal answers with (DSR, DA). The owner sends them to the PTY as INPUT. Called inside Feed,
		 * once per reply, with one complete reply; the view is valid only during the call. Unbound: replies are dropped.
		 * The callee must not call Feed.
		 */
		TFunction<void(TConstArrayView<uint8>)> OnReply;

		/** Consumes raw PTY output. Any split of the stream across calls gives the same result as one call. Empty input does nothing. */
		void Feed(TConstArrayView<uint8> Bytes);

		/**
		 * Current modes. bCursorVisible and bAltScreen are copied from the buffer on every call, so they are right
		 * even when the buffer was changed directly. The reference stays valid for the life of the parser.
		 */
		const FTerminalModes& Modes() const;

	private:
		enum class EState : uint8
		{
			Ground,
			Escape,               // after ESC
			EscapeIntermediate,   // after ESC and at least one byte 0x20-0x2F
			Csi,                  // after ESC [
			String,               // inside OSC, DCS, APC, PM or SOS
		};

		void Consume(uint8 Byte);
		void ConsumeGround(uint8 Byte);
		void ConsumeString(uint8 Byte);
		void ConsumeEscape(uint8 Byte);
		void ConsumeCsi(uint8 Byte);

		/** CR, LF, VT, FF, BS and HT act; every other control does nothing. */
		void ExecuteControl(uint8 Byte);

		/** A byte at or above 0x80 with no UTF-8 sequence pending. */
		void BeginUtf8(uint8 Byte);
		void Print(uint32 CodePoint);

		void BeginCsi();
		/** Starts the next parameter; bIsSub when it follows a colon. From the 33rd on they are dropped. */
		void AddParam(bool bIsSub);
		/** Parameter Index, or Default when it is missing, empty or 0. */
		int32 Param(int32 Index, int32 Default) const;
		void DispatchCsi(uint8 Final);
		void SetPrivateModes(bool bOn);

		void ApplySgr();
		void ApplySgrCode(int32 Code, bool bGroupStartsWithZero);
		/** Reads the colour in the parameters [Start, End) that followed 38, 48 or 58 with colons. False when they are no colour. */
		bool ParseColonColor(int32 Start, int32 End, FTerminalColor& OutColor) const;
		/** Reads the colour at Start that followed 38, 48 or 58 with a semicolon. Returns how many parameters it took; 0 when they are no colour. */
		int32 ParseSemicolonColor(int32 Start, FTerminalColor& OutColor) const;

		void ReplyStatus();
		void ReplyCursorPosition();
		void ReplyDeviceAttributes();
		void Reply(TConstArrayView<uint8> Bytes);

		FScreenBuffer& Buffer;
		/** Mutable so that Modes() can refresh the two fields the buffer owns. */
		mutable FTerminalModes ModeState;
		EState State = EState::Ground;

		// UTF-8 decoding, in Ground only.
		int32 Utf8Needed = 0;        // continuation bytes still missing; 0 = nothing pending
		uint32 Utf8Value = 0;
		uint8 Utf8Min = 0x80;        // allowed range of the next continuation byte
		uint8 Utf8Max = 0xBF;

		// The control sequence being collected.
		int32 Params[MaxParams] = {};
		bool SubParam[MaxParams] = {};   // the parameter followed a colon
		int32 ParamCount = 0;
		uint8 Prefix = 0;                // 0, or one of < = > ?
		bool bDroppingParam = false;     // the current parameter is beyond MaxParams
		bool bIntermediate = false;
		bool bColon = false;
		bool bInvalid = false;

		int32 StringBytes = 0;
	};
}
