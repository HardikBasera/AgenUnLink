#include "Terminal/ScreenBuffer.h"

#include "Containers/StringConv.h"

namespace AgenUnLink
{
	namespace ScreenBufferPrivate
	{
		/** Inclusive range of code points. */
		struct FCodePointRange
		{
			uint32 First;
			uint32 Last;
		};

		/** Width 0: control codes. Sorted. */
		constexpr FCodePointRange ZeroWidthRanges[] = {
			{0x0000, 0x001F}, {0x007F, 0x009F},
		};

		/**
		 * Width 2, as the console of Windows 11 counts (asked character by character with ESC [ 6 n, 2026-12-24). It draws
		 * the screen and moves the cursor by its own count, so ours has to be the same: one that differs shifts the rest of
		 * the line. That is why combining marks and joiners take a cell, as they do there. Sorted.
		 */
		constexpr FCodePointRange WideRanges[] = {
			{0x1100, 0x115F}, {0x231A, 0x231B}, {0x2329, 0x232A}, {0x23E9, 0x23EC}, {0x23F0, 0x23F0},
			{0x23F3, 0x23F3}, {0x25FD, 0x25FE}, {0x2614, 0x2615}, {0x2648, 0x2653}, {0x267F, 0x267F},
			{0x2693, 0x2693}, {0x26A1, 0x26A1}, {0x26AA, 0x26AB}, {0x26BD, 0x26BE}, {0x26C4, 0x26C5},
			{0x26CE, 0x26CE}, {0x26D4, 0x26D4}, {0x26EA, 0x26EA}, {0x26F2, 0x26F3}, {0x26F5, 0x26F5},
			{0x26FA, 0x26FA}, {0x26FD, 0x26FD}, {0x2705, 0x2705}, {0x270A, 0x270B}, {0x2728, 0x2728},
			{0x274C, 0x274C}, {0x274E, 0x274E}, {0x2753, 0x2755}, {0x2757, 0x2757}, {0x2795, 0x2797},
			{0x27B0, 0x27B0}, {0x27BF, 0x27BF}, {0x2B1B, 0x2B1C}, {0x2B50, 0x2B50}, {0x2B55, 0x2B55},
			{0x2E80, 0x2E99}, {0x2E9B, 0x2EF3}, {0x2F00, 0x2FD5}, {0x2FF0, 0x2FFB}, {0x3000, 0x303E},
			{0x3041, 0x3096}, {0x3099, 0x30FF}, {0x3105, 0x312F}, {0x3131, 0x318E}, {0x3190, 0x31E3},
			{0x31F0, 0x321E}, {0x3220, 0x3247}, {0x3250, 0x4DBF}, {0x4E00, 0xA48C}, {0xA490, 0xA4C6},
			{0xA960, 0xA97C}, {0xAC00, 0xD7A3}, {0xF900, 0xFAFF}, {0xFE10, 0xFE19}, {0xFE30, 0xFE52},
			{0xFE54, 0xFE66}, {0xFE68, 0xFE6B}, {0xFF01, 0xFF60}, {0xFFE0, 0xFFE6}, {0x16FE0, 0x16FE4},
			{0x16FF0, 0x16FF1}, {0x17000, 0x18D08}, {0x1AFF0, 0x1AFF3}, {0x1AFF5, 0x1AFFB}, {0x1AFFD, 0x1AFFE},
			{0x1B000, 0x1B122}, {0x1B132, 0x1B132}, {0x1B150, 0x1B152}, {0x1B155, 0x1B155}, {0x1B164, 0x1B167},
			{0x1B170, 0x1B2FB}, {0x1F004, 0x1F004}, {0x1F0CF, 0x1F0CF}, {0x1F18E, 0x1F18E}, {0x1F191, 0x1F19A},
			{0x1F1E6, 0x1F202}, {0x1F210, 0x1F23B}, {0x1F240, 0x1F248}, {0x1F250, 0x1F251}, {0x1F260, 0x1F265},
			{0x1F300, 0x1F320}, {0x1F32D, 0x1F335}, {0x1F337, 0x1F37C}, {0x1F37E, 0x1F393}, {0x1F3A0, 0x1F3CA},
			{0x1F3CF, 0x1F3D3}, {0x1F3E0, 0x1F3F0}, {0x1F3F4, 0x1F3F4}, {0x1F3F8, 0x1F43E}, {0x1F440, 0x1F440},
			{0x1F442, 0x1F4FC}, {0x1F4FF, 0x1F53D}, {0x1F54B, 0x1F54E}, {0x1F550, 0x1F567}, {0x1F57A, 0x1F57A},
			{0x1F595, 0x1F596}, {0x1F5A4, 0x1F5A4}, {0x1F5FB, 0x1F64F}, {0x1F680, 0x1F6C5}, {0x1F6CC, 0x1F6CC},
			{0x1F6D0, 0x1F6D2}, {0x1F6D5, 0x1F6D7}, {0x1F6DC, 0x1F6DF}, {0x1F6EB, 0x1F6EC}, {0x1F6F4, 0x1F6FC},
			{0x1F7E0, 0x1F7EB}, {0x1F7F0, 0x1F7F0}, {0x1F90C, 0x1F93A}, {0x1F93C, 0x1F945}, {0x1F947, 0x1F9FF},
			{0x1FA70, 0x1FA7C}, {0x1FA80, 0x1FA88}, {0x1FA90, 0x1FABD}, {0x1FABF, 0x1FAC5}, {0x1FACE, 0x1FADB},
			{0x1FAE0, 0x1FAE8}, {0x1FAF0, 0x1FAF8}, {0x20000, 0x2FFFD}, {0x30000, 0x3FFFD},
		};

		template <SIZE_T N>
		constexpr bool IsSortedAndDisjoint(const FCodePointRange (&Ranges)[N])
		{
			for (SIZE_T i = 0; i < N; ++i)
			{
				if (Ranges[i].First > Ranges[i].Last || (i > 0 && Ranges[i].First <= Ranges[i - 1].Last))
				{
					return false;
				}
			}
			return true;
		}

		// The binary search below needs both tables in ascending order with no overlap.
		static_assert(IsSortedAndDisjoint(ZeroWidthRanges), "ZeroWidthRanges must be sorted and disjoint");
		static_assert(IsSortedAndDisjoint(WideRanges), "WideRanges must be sorted and disjoint");

		template <SIZE_T N>
		bool ContainsCodePoint(const FCodePointRange (&Ranges)[N], uint32 CodePoint)
		{
			int32 Low = 0;
			int32 High = static_cast<int32>(N) - 1;
			while (Low <= High)
			{
				const int32 Mid = (Low + High) / 2;
				if (CodePoint < Ranges[Mid].First)
				{
					High = Mid - 1;
				}
				else if (CodePoint > Ranges[Mid].Last)
				{
					Low = Mid + 1;
				}
				else
				{
					return true;
				}
			}
			return false;
		}

		struct FRgb
		{
			uint8 R;
			uint8 G;
			uint8 B;
		};

		/** The 16 ANSI colours (0-7 normal, 8-15 bright). */
		constexpr FRgb Palette16[16] = {
			{0, 0, 0}, {205, 49, 49}, {13, 188, 121}, {229, 229, 16},
			{36, 114, 200}, {188, 63, 188}, {17, 168, 205}, {229, 229, 229},
			{102, 102, 102}, {241, 76, 76}, {35, 209, 139}, {245, 245, 67},
			{59, 142, 234}, {214, 112, 214}, {41, 184, 219}, {255, 255, 255},
		};

		FColor PaletteColor(uint8 Index)
		{
			const FRgb& Entry = Palette16[Index & 0x0F];
			return FColor(Entry.R, Entry.G, Entry.B, 255);
		}

		/** One channel of the 6x6x6 colour cube; Level is 0..5. */
		uint8 CubeStep(int32 Level)
		{
			return static_cast<uint8>(Level == 0 ? 0 : 55 + Level * 40);
		}
	}

	int32 TerminalCharWidth(uint32 CodePoint)
	{
		using namespace ScreenBufferPrivate;

		// Printable ASCII is in neither table; answer it without searching.
		if (CodePoint >= 0x20 && CodePoint < 0x7F)
		{
			return 1;
		}
		if (ContainsCodePoint(ZeroWidthRanges, CodePoint))
		{
			return 0;
		}
		if (ContainsCodePoint(WideRanges, CodePoint))
		{
			return 2;
		}
		return 1;
	}

	FColor ResolveTerminalColor(const FTerminalColor& Color, bool bForeground)
	{
		using namespace ScreenBufferPrivate;

		switch (Color.Kind)
		{
		case ETerminalColorKind::Indexed16:
			return PaletteColor(Color.R);

		case ETerminalColorKind::Indexed256:
		{
			const int32 Index = Color.R;
			if (Index < 16)
			{
				return PaletteColor(Color.R);
			}
			if (Index <= 231)
			{
				const int32 Cube = Index - 16;
				return FColor(CubeStep(Cube / 36), CubeStep((Cube / 6) % 6), CubeStep(Cube % 6), 255);
			}
			const uint8 Grey = static_cast<uint8>(8 + (Index - 232) * 10);
			return FColor(Grey, Grey, Grey, 255);
		}

		case ETerminalColorKind::Rgb:
			return FColor(Color.R, Color.G, Color.B, 255);

		case ETerminalColorKind::Default:
		default:
			return bForeground ? FColor(200, 200, 200, 255) : FColor(0, 0, 0, 255);
		}
	}

	FScreenBuffer::FScreenBuffer(int32 InCols, int32 InRows, int32 InMaxScrollback)
		: NumCols(FMath::Clamp(InCols, 1, MaxCols))
		, NumRows(FMath::Clamp(InRows, 1, MaxRows))
		, MaxScrollback(FMath::Max(InMaxScrollback, 0))
		, RegionBottom(NumRows - 1)
	{
		ResizeGrid(PrimaryGrid, NumCols, NumRows);
		ResizeGrid(AltGrid, NumCols, NumRows);
	}

	// ---- Reads ----

	FTerminalCell FScreenBuffer::CellAt(int32 Row, int32 Col) const
	{
		if (Row < 0 || Row >= NumRows || Col < 0 || Col >= NumCols)
		{
			return FTerminalCell();
		}
		return ActiveGrid()[Row][Col];
	}

	FTerminalCell FScreenBuffer::CellAtAbsolute(int32 AbsLine, int32 Col) const
	{
		if (Col < 0 || Col >= NumCols || AbsLine < 0)
		{
			return FTerminalCell();
		}
		if (AbsLine >= Scrollback.Num())
		{
			return CellAt(AbsLine - Scrollback.Num(), Col);
		}

		const FLine& Line = Scrollback[AbsLine];
		if (Col >= Line.Num())
		{
			return FTerminalCell();
		}
		FTerminalCell Cell = Line[Col];
		if (Cell.Width == 2 && Col == NumCols - 1)
		{
			// The line is wider than the screen is now and the right half is out of view.
			Cell.CodePoint = 0;
			Cell.Width = 1;
		}
		return Cell;
	}

	int32 FScreenBuffer::ViewportTopLine(int32 ScrollOffset) const
	{
		return Scrollback.Num() - FMath::Clamp(ScrollOffset, 0, Scrollback.Num());
	}

	FTerminalCell FScreenBuffer::ViewportCell(int32 ScrollOffset, int32 Row, int32 Col) const
	{
		if (Row < 0 || Row >= NumRows)
		{
			return FTerminalCell();
		}
		return CellAtAbsolute(ViewportTopLine(ScrollOffset) + Row, Col);
	}

	FString FScreenBuffer::SelectionText(int32 StartLine, int32 StartCol, int32 EndLine, int32 EndCol) const
	{
		if (EndLine < StartLine || (EndLine == StartLine && EndCol < StartCol))
		{
			Swap(StartLine, EndLine);
			Swap(StartCol, EndCol);
		}

		const int32 LastLine = Scrollback.Num() + NumRows - 1;
		if (EndLine < 0 || StartLine > LastLine)
		{
			return FString();
		}
		if (StartLine < 0)
		{
			StartLine = 0;
			StartCol = 0;
		}
		if (EndLine > LastLine)
		{
			EndLine = LastLine;
			EndCol = NumCols - 1;
		}

		FString Text;
		for (int32 Line = StartLine; Line <= EndLine; ++Line)
		{
			int32 FirstCol = FMath::Clamp(Line == StartLine ? StartCol : 0, 0, NumCols - 1);
			const int32 LastCol = FMath::Clamp(Line == EndLine ? EndCol : NumCols - 1, 0, NumCols - 1);
			if (FirstCol > 0 && CellAtAbsolute(Line, FirstCol).Width == 0)
			{
				// The selection starts on the right half of a wide character: take the character.
				--FirstCol;
			}

			const int32 LineStart = Text.Len();
			for (int32 Col = FirstCol; Col <= LastCol; ++Col)
			{
				const FTerminalCell Cell = CellAtAbsolute(Line, Col);
				if (Cell.Width == 0)
				{
					continue;
				}
				if (Cell.CodePoint == 0)
				{
					Text.AppendChar(TEXT(' '));
				}
				else if (Cell.CodePoint > 0xFFFF)
				{
					uint16 HighSurrogate = 0;
					uint16 LowSurrogate = 0;
					StringConv::DecodeSurrogate(Cell.CodePoint, HighSurrogate, LowSurrogate);
					Text.AppendChar(static_cast<TCHAR>(HighSurrogate));
					Text.AppendChar(static_cast<TCHAR>(LowSurrogate));
				}
				else
				{
					Text.AppendChar(static_cast<TCHAR>(Cell.CodePoint));
				}
			}

			int32 LineEnd = Text.Len();
			while (LineEnd > LineStart && Text[LineEnd - 1] == TEXT(' '))
			{
				--LineEnd;
			}
			Text.LeftInline(LineEnd);
			if (Line != EndLine)
			{
				Text.AppendChar(TEXT('\n'));
			}
		}
		return Text;
	}

	// ---- Size and screens ----

	void FScreenBuffer::Resize(int32 NewCols, int32 NewRows)
	{
		NumCols = FMath::Clamp(NewCols, 1, MaxCols);
		NumRows = FMath::Clamp(NewRows, 1, MaxRows);
		ResizeGrid(PrimaryGrid, NumCols, NumRows);
		ResizeGrid(AltGrid, NumCols, NumRows);
		CurCol = FMath::Min(CurCol, NumCols - 1);
		CurRow = FMath::Min(CurRow, NumRows - 1);
		RegionTop = 0;
		RegionBottom = NumRows - 1;
	}

	void FScreenBuffer::SetAltScreen(bool bOn)
	{
		if (bOn == bAltScreen)
		{
			return;
		}
		bAltScreen = bOn;
		RegionTop = 0;
		RegionBottom = NumRows - 1;
		if (bOn)
		{
			EraseRows(0, NumRows - 1);
			MoveTo(0, 0);
		}
	}

	// ---- Printing and cursor ----

	void FScreenBuffer::Put(uint32 CodePoint)
	{
		if ((CodePoint >= 0xD800 && CodePoint <= 0xDFFF) || CodePoint > 0x10FFFF)
		{
			CodePoint = 0xFFFD;
		}
		int32 Width = TerminalCharWidth(CodePoint);
		if (Width == 0)
		{
			return;
		}
		if (Width == 2 && NumCols < 2)
		{
			Width = 1;
		}
		if (CurCol + Width > NumCols)
		{
			CurCol = 0;
			LineFeed();
		}

		FLine& Line = ActiveGrid()[CurRow];
		SplitWideAt(Line, CurCol);
		SplitWideAt(Line, CurCol + Width);

		FTerminalCell Cell;
		Cell.CodePoint = CodePoint;
		Cell.Fg = Pen.Fg;
		Cell.Bg = Pen.Bg;
		Cell.Attrs = Pen.Attrs;
		Cell.Width = static_cast<uint8>(Width);
		Line[CurCol] = Cell;
		if (Width == 2)
		{
			Cell.CodePoint = 0;
			Cell.Width = 0;
			Line[CurCol + 1] = Cell;
		}
		CurCol += Width;
	}

	void FScreenBuffer::CarriageReturn()
	{
		CurCol = 0;
	}

	void FScreenBuffer::LineFeed()
	{
		if (CurRow == RegionBottom)
		{
			ScrollUp(1);
		}
		else if (CurRow < NumRows - 1)
		{
			++CurRow;
		}
	}

	void FScreenBuffer::Backspace()
	{
		if (CurCol > 0)
		{
			--CurCol;
		}
	}

	void FScreenBuffer::Tab()
	{
		CurCol = FMath::Min(NumCols, (CurCol / 8 + 1) * 8);
	}

	void FScreenBuffer::MoveTo(int32 Row, int32 Col)
	{
		CurRow = FMath::Clamp(Row, 0, NumRows - 1);
		CurCol = FMath::Clamp(Col, 0, NumCols - 1);
	}

	void FScreenBuffer::MoveBy(int32 DeltaRow, int32 DeltaCol)
	{
		// 64-bit sums: a delta of MAX_int32 must saturate, not wrap.
		const int64 Row = FMath::Clamp<int64>(int64(CurRow) + DeltaRow, 0, NumRows - 1);
		const int64 Col = FMath::Clamp<int64>(int64(CurCol) + DeltaCol, 0, NumCols - 1);
		CurRow = static_cast<int32>(Row);
		CurCol = static_cast<int32>(Col);
	}

	void FScreenBuffer::ResetPen()
	{
		Pen = FTerminalPen();
	}

	void FScreenBuffer::SaveCursor()
	{
		FSavedCursor Saved;
		Saved.Row = CurRow;
		Saved.Col = CurCol;
		Saved.bWrapPending = CurCol == NumCols;
		Saved.Pen = Pen;
		ActiveSavedCursor() = Saved;
	}

	void FScreenBuffer::RestoreCursor()
	{
		const TOptional<FSavedCursor>& Saved = ActiveSavedCursor();
		if (!Saved.IsSet())
		{
			MoveTo(0, 0);
			ResetPen();
			return;
		}
		CurRow = FMath::Min(Saved->Row, NumRows - 1);
		// The wrap is pending again only when the saved column is still the column past the last one.
		CurCol = (Saved->bWrapPending && Saved->Col == NumCols) ? NumCols : FMath::Min(Saved->Col, NumCols - 1);
		Pen = Saved->Pen;
	}

	// ---- Erasing ----

	void FScreenBuffer::EraseInLine(int32 Mode)
	{
		switch (Mode)
		{
		case 0:
			EraseCells(CurRow, CurCol, NumCols);
			break;
		case 1:
			EraseCells(CurRow, 0, FMath::Min(CurCol + 1, NumCols));
			break;
		default:
			EraseCells(CurRow, 0, NumCols);
			break;
		}
	}

	void FScreenBuffer::EraseInDisplay(int32 Mode)
	{
		switch (Mode)
		{
		case 0:
			EraseInLine(0);
			EraseRows(CurRow + 1, NumRows - 1);
			break;
		case 1:
			EraseRows(0, CurRow - 1);
			EraseInLine(1);
			break;
		case 3:
			ClearScrollback();
			EraseRows(0, NumRows - 1);
			break;
		default:
			EraseRows(0, NumRows - 1);
			break;
		}
	}

	void FScreenBuffer::ClearScrollback()
	{
		Scrollback.Empty();
	}

	// ---- Scroll region and line operations ----

	bool FScreenBuffer::SetScrollRegion(int32 Top, int32 Bottom)
	{
		const int32 ClampedTop = FMath::Max(Top, 0);
		const int32 ClampedBottom = FMath::Min(Bottom, NumRows - 1);
		if (ClampedTop >= ClampedBottom)
		{
			return false;
		}
		RegionTop = ClampedTop;
		RegionBottom = ClampedBottom;
		MoveTo(0, 0);
		return true;
	}

	void FScreenBuffer::ScrollUp(int32 Count)
	{
		const int32 NumLines = FMath::Min(Count, RegionBottom - RegionTop + 1);
		if (NumLines <= 0)
		{
			return;
		}
		if (!bAltScreen && RegionTop == 0)
		{
			for (int32 Row = 0; Row < NumLines; ++Row)
			{
				OfferToScrollback(PrimaryGrid[Row]);
			}
		}
		ShiftRowsUp(RegionTop, RegionBottom, NumLines);
	}

	void FScreenBuffer::ScrollDown(int32 Count)
	{
		const int32 NumLines = FMath::Min(Count, RegionBottom - RegionTop + 1);
		if (NumLines <= 0)
		{
			return;
		}
		ShiftRowsDown(RegionTop, RegionBottom, NumLines);
	}

	void FScreenBuffer::InsertLines(int32 Count)
	{
		if (Count <= 0 || CurRow < RegionTop || CurRow > RegionBottom)
		{
			return;
		}
		ShiftRowsDown(CurRow, RegionBottom, FMath::Min(Count, RegionBottom - CurRow + 1));
		CurCol = 0;
	}

	void FScreenBuffer::DeleteLines(int32 Count)
	{
		if (Count <= 0 || CurRow < RegionTop || CurRow > RegionBottom)
		{
			return;
		}
		ShiftRowsUp(CurRow, RegionBottom, FMath::Min(Count, RegionBottom - CurRow + 1));
		CurCol = 0;
	}

	// ---- Character operations in the cursor row ----

	void FScreenBuffer::InsertChars(int32 Count)
	{
		const int32 NumCells = BeginCharOperation(Count);
		if (NumCells == 0)
		{
			return;
		}
		FLine& Line = ActiveGrid()[CurRow];
		SplitWideAt(Line, CurCol);
		SplitWideAt(Line, NumCols - NumCells);
		for (int32 Col = NumCols - 1; Col >= CurCol + NumCells; --Col)
		{
			Line[Col] = Line[Col - NumCells];
		}
		const FTerminalCell Blank = PenBlank();
		for (int32 Col = CurCol; Col < CurCol + NumCells; ++Col)
		{
			Line[Col] = Blank;
		}
	}

	void FScreenBuffer::DeleteChars(int32 Count)
	{
		const int32 NumCells = BeginCharOperation(Count);
		if (NumCells == 0)
		{
			return;
		}
		FLine& Line = ActiveGrid()[CurRow];
		SplitWideAt(Line, CurCol);
		SplitWideAt(Line, CurCol + NumCells);
		for (int32 Col = CurCol; Col + NumCells < NumCols; ++Col)
		{
			Line[Col] = Line[Col + NumCells];
		}
		const FTerminalCell Blank = PenBlank();
		for (int32 Col = NumCols - NumCells; Col < NumCols; ++Col)
		{
			Line[Col] = Blank;
		}
	}

	void FScreenBuffer::EraseChars(int32 Count)
	{
		const int32 NumCells = BeginCharOperation(Count);
		if (NumCells == 0)
		{
			return;
		}
		EraseCells(CurRow, CurCol, CurCol + NumCells);
	}

	// ---- Private ----

	FTerminalCell FScreenBuffer::PenBlank() const
	{
		FTerminalCell Cell;
		Cell.Fg = Pen.Fg;
		Cell.Bg = Pen.Bg;
		return Cell;
	}

	void FScreenBuffer::SplitWideAt(FLine& Line, int32 Col)
	{
		if (Col <= 0 || Col >= Line.Num() || Line[Col].Width != 0)
		{
			return;
		}
		Line[Col - 1].CodePoint = 0;
		Line[Col - 1].Width = 1;
		Line[Col].CodePoint = 0;
		Line[Col].Width = 1;
	}

	void FScreenBuffer::ResizeGrid(TArray<FLine>& Grid, int32 Cols, int32 Rows)
	{
		Grid.SetNum(Rows);
		for (FLine& Line : Grid)
		{
			Line.SetNum(Cols);
			// A wide character whose right half was cut off does not survive.
			FTerminalCell& LastCell = Line[Cols - 1];
			if (LastCell.Width == 2)
			{
				LastCell.CodePoint = 0;
				LastCell.Width = 1;
			}
		}
	}

	bool FScreenBuffer::IsBlankLine(const FLine& Line)
	{
		for (const FTerminalCell& Cell : Line)
		{
			if (Cell.CodePoint != 0 && Cell.CodePoint != 0x20)
			{
				return false;
			}
		}
		return true;
	}

	void FScreenBuffer::EraseCells(int32 Row, int32 BeginCol, int32 EndCol)
	{
		if (BeginCol >= EndCol)
		{
			return;
		}
		FLine& Line = ActiveGrid()[Row];
		SplitWideAt(Line, BeginCol);
		SplitWideAt(Line, EndCol);
		const FTerminalCell Blank = PenBlank();
		for (int32 Col = BeginCol; Col < EndCol; ++Col)
		{
			Line[Col] = Blank;
		}
	}

	void FScreenBuffer::EraseRows(int32 FirstRow, int32 LastRow)
	{
		TArray<FLine>& Grid = ActiveGrid();
		const FTerminalCell Blank = PenBlank();
		for (int32 Row = FirstRow; Row <= LastRow; ++Row)
		{
			Grid[Row].Init(Blank, NumCols);
		}
	}

	void FScreenBuffer::ShiftRowsUp(int32 Top, int32 Bottom, int32 Count)
	{
		// Swapping moves each staying row into place and leaves the leaving rows, in some order, in the last Count rows.
		TArray<FLine>& Grid = ActiveGrid();
		for (int32 Row = Top; Row + Count <= Bottom; ++Row)
		{
			Swap(Grid[Row], Grid[Row + Count]);
		}
		EraseRows(Bottom - Count + 1, Bottom);
	}

	void FScreenBuffer::ShiftRowsDown(int32 Top, int32 Bottom, int32 Count)
	{
		TArray<FLine>& Grid = ActiveGrid();
		for (int32 Row = Bottom; Row - Count >= Top; --Row)
		{
			Swap(Grid[Row], Grid[Row - Count]);
		}
		EraseRows(Top, Top + Count - 1);
	}

	void FScreenBuffer::OfferToScrollback(const FLine& Line)
	{
		// Runs of empty rows (startup padding, frame redraws) would show as gaps in the history:
		// a blank line is not stored first, nor directly after another blank line.
		if (IsBlankLine(Line) && (Scrollback.IsEmpty() || IsBlankLine(Scrollback.Last())))
		{
			return;
		}
		if (MaxScrollback <= 0)
		{
			return;
		}
		Scrollback.Add(Line);
		++NumScrollbackLinesAdded;
		if (Scrollback.Num() > MaxScrollback)
		{
			Scrollback.PopFront();
		}
	}

	int32 FScreenBuffer::BeginCharOperation(int32 Count)
	{
		if (Count <= 0)
		{
			return 0;
		}
		CurCol = FMath::Min(CurCol, NumCols - 1);
		return FMath::Min(Count, NumCols - CurCol);
	}
}
