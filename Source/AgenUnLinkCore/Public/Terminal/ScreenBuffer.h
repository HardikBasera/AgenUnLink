#pragma once

#include "CoreMinimal.h"
#include "Containers/RingBuffer.h"

namespace AgenUnLink
{
	/** Width of a code point in terminal cells: 0, 1 or 2. Pure. */
	AGENUNLINKCORE_API int32 TerminalCharWidth(uint32 CodePoint);

	enum class ETerminalColorKind : uint8 { Default = 0, Indexed16 = 1, Indexed256 = 2, Rgb = 3 };

	/** A colour as the application named it; resolved to RGB by ResolveTerminalColor. 4 bytes. */
	struct FTerminalColor
	{
		ETerminalColorKind Kind = ETerminalColorKind::Default;
		uint8 R = 0;	// Indexed16: palette index 0..15. Indexed256: index 0..255. Rgb: red. Default: 0.
		uint8 G = 0;	// Rgb: green. Otherwise 0.
		uint8 B = 0;	// Rgb: blue. Otherwise 0.

		/** Stores Index & 0x0F. */
		static FTerminalColor Indexed16(uint8 Index)
		{
			FTerminalColor Color;
			Color.Kind = ETerminalColorKind::Indexed16;
			Color.R = Index & 0x0F;
			return Color;
		}

		static FTerminalColor Indexed256(uint8 Index)
		{
			FTerminalColor Color;
			Color.Kind = ETerminalColorKind::Indexed256;
			Color.R = Index;
			return Color;
		}

		static FTerminalColor Rgb(uint8 InR, uint8 InG, uint8 InB)
		{
			FTerminalColor Color;
			Color.Kind = ETerminalColorKind::Rgb;
			Color.R = InR;
			Color.G = InG;
			Color.B = InB;
			return Color;
		}

		bool operator==(const FTerminalColor& Other) const
		{
			return Kind == Other.Kind && R == Other.R && G == Other.G && B == Other.B;
		}

		bool operator!=(const FTerminalColor& Other) const
		{
			return !(*this == Other);
		}
	};

	/**
	 * Text styles of a cell. The bit of a style is the number of the SGR code that switches it on (ECMA-48, 8.3.117):
	 * ESC [ 1 m sets bit 1, ESC [ 9 m sets bit 9. The names are the standard's.
	 */
	enum class ETerminalStyle : uint16
	{
		None       = 0,
		Bold       = 1 << 1,
		Faint      = 1 << 2,
		Italic     = 1 << 3,
		Underline  = 1 << 4,
		Reverse    = 1 << 7,
		CrossedOut = 1 << 9,
	};
	ENUM_CLASS_FLAGS(ETerminalStyle);

	/** What the next printed cell gets. Default: default colours, no attributes. */
	struct FTerminalPen
	{
		FTerminalColor Fg;
		FTerminalColor Bg;
		ETerminalStyle Attrs = ETerminalStyle::None;

		bool operator==(const FTerminalPen& Other) const
		{
			return Fg == Other.Fg && Bg == Other.Bg && Attrs == Other.Attrs;
		}

		bool operator!=(const FTerminalPen& Other) const
		{
			return !(*this == Other);
		}
	};

	struct FTerminalCell
	{
		uint32 CodePoint = 0;	// 0 = blank (drawn and copied as a space)
		FTerminalColor Fg;
		FTerminalColor Bg;
		ETerminalStyle Attrs = ETerminalStyle::None;
		uint8 Width = 1;	// 1 = normal or blank; 2 = left half of a wide character; 0 = right half (CodePoint 0)

		bool operator==(const FTerminalCell& Other) const
		{
			return CodePoint == Other.CodePoint && Fg == Other.Fg && Bg == Other.Bg && Attrs == Other.Attrs && Width == Other.Width;
		}

		bool operator!=(const FTerminalCell& Other) const
		{
			return !(*this == Other);
		}
	};

	/** RGB for a cell colour, alpha 255. bForeground selects which default applies. Pure. */
	AGENUNLINKCORE_API FColor ResolveTerminalColor(const FTerminalColor& Color, bool bForeground);

	/**
	 * Terminal screen: primary and alternate grids, cursor, pen, scroll region, scrollback.
	 * No locking: every call comes from one thread. Rows and columns are 0-based everywhere.
	 * "Absolute line" space: [0, ScrollbackCount()) is scrollback, oldest first;
	 * [ScrollbackCount(), ScrollbackCount() + Rows()) is the active screen.
	 */
	class AGENUNLINKCORE_API FScreenBuffer
	{
	public:
		static constexpr int32 DefaultMaxScrollback = 5000;
		static constexpr int32 MaxCols = 1000;
		static constexpr int32 MaxRows = 500;

		/** Sizes are clamped to 1..MaxCols and 1..MaxRows; InMaxScrollback below 0 is 0 (no scrollback). */
		FScreenBuffer(int32 InCols, int32 InRows, int32 InMaxScrollback = DefaultMaxScrollback);

		/** Current pen. The parser reads and writes it directly. */
		FTerminalPen Pen;
		/** DECTCEM state. The buffer stores it and never reads it. */
		bool bCursorVisible = true;

		int32 Cols() const { return NumCols; }
		int32 Rows() const { return NumRows; }
		int32 CursorRow() const { return CurRow; }	// 0..Rows()-1
		int32 CursorCol() const { return CurCol; }	// 0..Cols(); Cols() means "wrap pending": the next printed character wraps first
		bool IsAltScreen() const { return bAltScreen; }
		int32 ScrollTop() const { return RegionTop; }	// first row of the scroll region
		int32 ScrollBottom() const { return RegionBottom; }	// last row of the scroll region, inclusive
		int32 ScrollbackCount() const { return Scrollback.Num(); }
		/** Lines ever appended to scrollback. Never decreases: not when the oldest line is dropped, not on clear. */
		int64 ScrollbackLinesAdded() const { return NumScrollbackLinesAdded; }

		/** Cell of the active screen; a default FTerminalCell when Row or Col is out of range. */
		FTerminalCell CellAt(int32 Row, int32 Col) const;
		/**
		 * Cell in absolute-line space. A default FTerminalCell when AbsLine or Col is out of range, or when the
		 * scrollback line was captured at a width of Col or less. A wide character of a scrollback line whose
		 * right half lies beyond Cols() reads as a blank cell of width 1; the stored line is not changed.
		 */
		FTerminalCell CellAtAbsolute(int32 AbsLine, int32 Col) const;
		/** Absolute line shown on viewport row 0 when the view is scrolled back by ScrollOffset lines. */
		int32 ViewportTopLine(int32 ScrollOffset) const;
		/**
		 * Cell at (Row, Col) of the viewport when the view is scrolled back by ScrollOffset lines:
		 * CellAtAbsolute(ViewportTopLine(ScrollOffset) + Row, Col). A default FTerminalCell when Row is outside 0..Rows()-1.
		 */
		FTerminalCell ViewportCell(int32 ScrollOffset, int32 Row, int32 Col) const;
		/**
		 * Text of an inclusive cell range in absolute-line space. The two ends may come in either order and are
		 * clamped to the existing lines and columns. A blank cell reads as a space; trailing spaces of each line
		 * are removed; lines are joined with '\n'.
		 */
		FString SelectionText(int32 StartLine, int32 StartCol, int32 EndLine, int32 EndCol) const;

		void Resize(int32 NewCols, int32 NewRows);
		void Put(uint32 CodePoint);
		void CarriageReturn();
		void LineFeed();
		void Backspace();
		void Tab();
		void MoveTo(int32 Row, int32 Col);
		void MoveBy(int32 DeltaRow, int32 DeltaCol);
		void EraseInLine(int32 Mode);
		void EraseInDisplay(int32 Mode);
		void ClearScrollback();
		void SetAltScreen(bool bOn);
		void ResetPen();

		/** DECSTBM. False (and nothing changes) when the clamped region has fewer than two rows. */
		bool SetScrollRegion(int32 Top, int32 Bottom);
		void ScrollUp(int32 Count);
		void ScrollDown(int32 Count);
		void InsertLines(int32 Count);
		void DeleteLines(int32 Count);
		void InsertChars(int32 Count);
		void DeleteChars(int32 Count);
		void EraseChars(int32 Count);
		/** Saves row, column (a pending wrap included) and pen in the slot of the active screen; one slot per screen. */
		void SaveCursor();
		/** Restores from the slot of the active screen and keeps the slot; with an empty slot: cursor (0, 0) and the default pen. */
		void RestoreCursor();

	private:
		/** One row of a grid (always Cols() cells) or one scrollback line (the width it had when it left the screen). */
		using FLine = TArray<FTerminalCell>;

		struct FSavedCursor
		{
			int32 Row = 0;
			int32 Col = 0;
			bool bWrapPending = false;
			FTerminalPen Pen;
		};

		TArray<FLine>& ActiveGrid() { return bAltScreen ? AltGrid : PrimaryGrid; }
		const TArray<FLine>& ActiveGrid() const { return bAltScreen ? AltGrid : PrimaryGrid; }
		TOptional<FSavedCursor>& ActiveSavedCursor() { return SavedCursors[bAltScreen ? 1 : 0]; }

		/** What an erased or scrolled-in cell becomes: no character, the pen's colours, no attributes. */
		FTerminalCell PenBlank() const;
		/**
		 * Keeps wide characters whole across a boundary: when the cell at Col is the right half of a wide character,
		 * both halves become blank cells of width 1 (colours and attributes kept). Called for both ends of a range
		 * before its cells are written or moved.
		 */
		static void SplitWideAt(FLine& Line, int32 Col);
		/** Gives Grid the size Cols x Rows: keeps the top-left cells, fills the rest with default cells. */
		static void ResizeGrid(TArray<FLine>& Grid, int32 Cols, int32 Rows);
		static bool IsBlankLine(const FLine& Line);

		/** Cells [BeginCol, EndCol) of a row of the active screen become pen blanks. */
		void EraseCells(int32 Row, int32 BeginCol, int32 EndCol);
		/** Rows FirstRow..LastRow of the active screen become pen blanks. */
		void EraseRows(int32 FirstRow, int32 LastRow);
		/** Rows Top..Bottom of the active screen move up by Count (1..row count); the last Count become pen blanks. */
		void ShiftRowsUp(int32 Top, int32 Bottom, int32 Count);
		/** Rows Top..Bottom of the active screen move down by Count (1..row count); the first Count become pen blanks. */
		void ShiftRowsDown(int32 Top, int32 Bottom, int32 Count);
		/** A row leaving the top of the primary screen: stored unless it would lead or repeat a blank line. */
		void OfferToScrollback(const FLine& Line);
		/**
		 * Start of InsertChars, DeleteChars and EraseChars: 0 when Count is 0 or less (nothing changes); otherwise
		 * ends a pending wrap and returns the number of cells to act on, 1..(cells from the cursor to the end of the row).
		 */
		int32 BeginCharOperation(int32 Count);

		int32 NumCols;
		int32 NumRows;
		int32 MaxScrollback;
		TArray<FLine> PrimaryGrid;
		TArray<FLine> AltGrid;
		TRingBuffer<FLine> Scrollback;	// oldest first
		int64 NumScrollbackLinesAdded = 0;
		int32 CurRow = 0;
		int32 CurCol = 0;	// NumCols = wrap pending
		int32 RegionTop = 0;
		int32 RegionBottom = 0;
		bool bAltScreen = false;
		TOptional<FSavedCursor> SavedCursors[2];	// [0] primary screen, [1] alternate screen
	};
}
