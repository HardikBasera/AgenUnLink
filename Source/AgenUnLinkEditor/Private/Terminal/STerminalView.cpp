#include "Terminal/STerminalView.h"
#include "UI/UiFont.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Fonts/FontCache.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Rendering/DrawElements.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Terminal/TerminalImeContext.h"
#include "Terminal/TerminalSession.h"

#define LOCTEXT_NAMESPACE "AgenUnLinkTerminal"

namespace AgenUnLink
{
	namespace
	{
		constexpr int32 TermViewWheelLines = 3;
		constexpr double TermViewResizeDelay = 0.08;

		uint8 TermViewMods(const FInputEvent& Event)
		{
			return (Event.IsShiftDown() ? 1 : 0) | (Event.IsAltDown() ? 2 : 0) | (Event.IsControlDown() ? 4 : 0);
		}

		int32 TermViewButton(const FKey& Key)
		{
			return Key == EKeys::LeftMouseButton ? 0 : Key == EKeys::MiddleMouseButton ? 1 : 2;
		}

		void TermViewAppend(FString& Out, uint32 CodePoint)
		{
			if (CodePoint == 0)
			{
				Out.AppendChar(TEXT(' '));
			}
			else if (CodePoint < 0x10000)
			{
				Out.AppendChar(TCHAR(CodePoint));
			}
			else
			{
				Out.AppendChar(TCHAR(0xD800 + ((CodePoint - 0x10000) >> 10)));
				Out.AppendChar(TCHAR(0xDC00 + ((CodePoint - 0x10000) & 0x3FF)));
			}
		}

		/** Joins the character before it: accents, vowel signs outside the blocks below, joiners, variation selectors. */
		bool TermViewIsMark(uint32 C)
		{
			return (C >= 0x0300 && C <= 0x036F) || (C >= 0x1AB0 && C <= 0x1AFF) || (C >= 0x1DC0 && C <= 0x1DFF) || (C >= 0x200B && C <= 0x200F)
				|| (C >= 0x2060 && C <= 0x2064) || (C >= 0x20D0 && C <= 0x20FF) || (C >= 0xFE00 && C <= 0xFE0F) || (C >= 0xFE20 && C <= 0xFE2F)
				|| (C >= 0xE0100 && C <= 0xE01EF);
		}

		/** Letters that only read right when the font sees the whole word: Hebrew, Arabic, the scripts of India, Thai, Lao, Tibetan, Burmese, Khmer. */
		bool TermViewNeedsNeighbours(uint32 C)
		{
			return (C >= 0x0590 && C <= 0x109F) || (C >= 0x1780 && C <= 0x17FF) || (C >= 0xA8E0 && C <= 0xA8FF) || (C >= 0xFB1D && C <= 0xFDFF)
				|| (C >= 0xFE70 && C <= 0xFEFE);
		}

		/** The code point at Index, which moves behind it. */
		uint32 TermViewNext(const FString& Text, int32& Index)
		{
			const uint32 High = Text[Index++];
			if (High >= 0xD800 && High <= 0xDBFF && Index < Text.Len() && Text[Index] >= 0xDC00 && Text[Index] <= 0xDFFF)
			{
				return 0x10000 + ((High - 0xD800) << 10) + (uint32(Text[Index++]) - 0xDC00);
			}
			return High;
		}

		bool TermViewSameStyle(const FTerminalCell& A, const FTerminalCell& B)
		{
			return A.Fg == B.Fg && A.Bg == B.Bg && A.Attrs == B.Attrs;
		}

		FLinearColor TermViewColor(const FTerminalColor& Color, bool bForeground)
		{
			return FLinearColor::FromSRGBColor(ResolveTerminalColor(Color, bForeground));
		}
	}

	bool TerminalGridFor(const FVector2D& Size, const FVector2D& Cell, FIntPoint& OutGrid)
	{
		if (Size.X <= 1.0 || Size.Y <= 1.0 || Cell.X <= 0.0 || Cell.Y <= 0.0)
		{
			return false;
		}
		OutGrid = FIntPoint(FMath::Clamp(FMath::FloorToInt32(Size.X / Cell.X), 1, FScreenBuffer::MaxCols),
			FMath::Clamp(FMath::FloorToInt32(Size.Y / Cell.Y), 1, FScreenBuffer::MaxRows));
		return true;
	}

	FIntPoint TerminalCellAt(const FVector2D& Point, const FVector2D& Cell, const FIntPoint& Grid)
	{
		return FIntPoint(FMath::Clamp(FMath::FloorToInt32(Point.X / FMath::Max(Cell.X, 1.0)), 0, Grid.X - 1),
			FMath::Clamp(FMath::FloorToInt32(Point.Y / FMath::Max(Cell.Y, 1.0)), 0, Grid.Y - 1));
	}

	uint32 TerminalGlyphFor(uint32 CodePoint)
	{
		switch (CodePoint)
		{
		case 0x23F5: return 0x25B6;   // play
		case 0x23F4: return 0x25C0;   // play backwards
		case 0x23F8: return 0x2016;   // pause: double vertical line
		case 0x23F9: return 0x25A0;   // stop: square
		case 0x23FA: return 0x25CF;   // record: circle
		case 0x23BF: return 0x2514;   // corner that leads to a result line
		default: return CodePoint;
		}
	}

	TArray<FIntPoint> TerminalTextCells(const FString& Text, const FIntPoint& Start, const FIntPoint& Grid)
	{
		TArray<FIntPoint> Cells;
		Cells.Reserve(Text.Len() + 1);
		FIntPoint At = Start;
		for (int32 Index = 0; Index < Text.Len();)
		{
			const int32 First = Index;
			const int32 Width = FMath::Clamp(TerminalCharWidth(TermViewNext(Text, Index)), 0, Grid.X);
			if (At.X + Width > Grid.X)
			{
				At = FIntPoint(0, At.Y + 1);
			}
			for (int32 Unit = First; Unit < Index; ++Unit)
			{
				Cells.Add(At);
			}
			At.X += Width;
		}
		Cells.Add(At);
		if (const int32 Below = At.Y - (Grid.Y - 1); Below > 0)
		{
			for (FIntPoint& Place : Cells)
			{
				Place.Y -= Below;
			}
		}
		return Cells;
	}

	int32 TerminalPieceEnd(TConstArrayView<FTerminalCell> Cells, int32 Start, int32 End)
	{
		const auto TakeMarks = [&Cells, End](int32 At)
		{
			while (At < End && (Cells[At].Width == 0 || TermViewIsMark(Cells[At].CodePoint)))
			{
				++At;
			}
			return At;
		};
		const uint32 First = Cells[Start].CodePoint;
		int32 At = Start + 1;
		if (First < 0x80)
		{
			while (At < End && Cells[At].CodePoint < 0x80)
			{
				++At;
			}
		}
		else if (TermViewNeedsNeighbours(First))
		{
			for (;;)
			{
				while (At < End && (TermViewNeedsNeighbours(Cells[At].CodePoint) || TermViewIsMark(Cells[At].CodePoint)))
				{
					++At;
				}
				const bool bOneSpace = At + 1 < End && (Cells[At].CodePoint == ' ' || Cells[At].CodePoint == 0) && TermViewNeedsNeighbours(Cells[At + 1].CodePoint);
				if (!bOneSpace)
				{
					break;
				}
				++At;
			}
		}
		return TakeMarks(At);
	}

	ETermKey TerminalKeyFor(const FKey& Key)
	{
		static const TMap<FKey, ETermKey> Keys = {
			{ EKeys::Enter, ETermKey::Enter }, { EKeys::Escape, ETermKey::Escape }, { EKeys::Tab, ETermKey::Tab },
			{ EKeys::BackSpace, ETermKey::Backspace }, { EKeys::Delete, ETermKey::Delete }, { EKeys::Insert, ETermKey::Insert },
			{ EKeys::Up, ETermKey::Up }, { EKeys::Down, ETermKey::Down }, { EKeys::Left, ETermKey::Left }, { EKeys::Right, ETermKey::Right },
			{ EKeys::Home, ETermKey::Home }, { EKeys::End, ETermKey::End }, { EKeys::PageUp, ETermKey::PageUp }, { EKeys::PageDown, ETermKey::PageDown },
			{ EKeys::F1, ETermKey::F1 }, { EKeys::F2, ETermKey::F2 }, { EKeys::F3, ETermKey::F3 }, { EKeys::F4, ETermKey::F4 },
			{ EKeys::F5, ETermKey::F5 }, { EKeys::F6, ETermKey::F6 }, { EKeys::F7, ETermKey::F7 }, { EKeys::F8, ETermKey::F8 },
			{ EKeys::F9, ETermKey::F9 }, { EKeys::F10, ETermKey::F10 }, { EKeys::F11, ETermKey::F11 }, { EKeys::F12, ETermKey::F12 },
		};
		const ETermKey* Found = Keys.Find(Key);
		return Found != nullptr ? *Found : ETermKey::Character;
	}

	void STerminalView::Construct(const FArguments& InArgs, FTerminalSession& InSession)
	{
		Session = &InSession;
		SeenLinesAdded = Session->Screen().ScrollbackLinesAdded();
		SetFontSize(13);
		SetCanTick(true);
		SetClipping(EWidgetClipping::ClipToBounds);
		ChangedHandle = Session->OnChanged.AddLambda([this] { Invalidate(EInvalidateWidgetReason::Paint); });

		Ime = MakeShared<FTerminalImeContext>();
		Ime->OnCommit = [this](const FString& Text)
		{
			int32 At = INDEX_NONE;
			if (Text.FindChar(TEXT('\r'), At) || Text.FindChar(TEXT('\t'), At))
			{
				// Several lines, from dictation for example: as one paste, so that no line is sent off by itself.
				Send(EncodePaste(Text, Session->Modes()));
				return;
			}
			const FTCHARToUTF8 Utf8(*Text, Text.Len());
			Send(TArray<uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
		};
		Ime->OnChanged = [this]
		{
			ScrollLines = 0;
			Invalidate(EInvalidateWidgetReason::Paint);
		};
	}

	STerminalView::~STerminalView()
	{
		// Windows may hold the context a little longer than the view lives.
		Ime->OnCommit = nullptr;
		Ime->OnChanged = nullptr;
		ITextInputMethodSystem* const System = FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetTextInputMethodSystem() : nullptr;
		if (System != nullptr && ImeNotifier.IsValid())
		{
			if (System->IsActiveContext(Ime.ToSharedRef()))
			{
				System->DeactivateContext(Ime.ToSharedRef());
			}
			System->UnregisterContext(Ime.ToSharedRef());
		}
		if (Session != nullptr)
		{
			Session->OnChanged.Remove(ChangedHandle);
		}
	}

	void STerminalView::SetFontSize(int32 Size)
	{
		// Slate sizes are points at 96 dpi; the setting is pixels, as in the Unity edition.
		Font = UiFont("Mono", FMath::RoundToInt32(FMath::Clamp(Size, 8, 28) * 0.75f));
		Shaped.Reset();
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	FVector2D STerminalView::CellSize(float Scale) const
	{
		// Measured over many characters at the scale it is drawn at, so that the grid and a drawn run of text agree.
		static const FString Sample = FString::ChrN(64, TEXT('M'));
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return FVector2D(Measure->Measure(Sample, Font, Scale).X / 64.0 / Scale, double(Measure->GetMaxCharacterHeight(Font, Scale)) / Scale);
	}

	FReply STerminalView::OnFocusReceived(const FGeometry& Geometry, const FFocusEvent& Event)
	{
		if (ITextInputMethodSystem* const System = FSlateApplication::Get().GetTextInputMethodSystem())
		{
			if (!ImeNotifier.IsValid())
			{
				ImeNotifier = System->RegisterContext(Ime.ToSharedRef());
			}
			if (ImeNotifier.IsValid())
			{
				Ime->SetWindow(FSlateApplication::Get().FindWidgetWindow(SharedThis(this)));
				// As the engine's own text boxes do: the window needs the focus of Windows too.
				if (const TSharedPtr<FGenericWindow> Native = Ime->GetWindow())
				{
					Native->SetWindowFocus();
				}
				System->ActivateContext(Ime.ToSharedRef());
			}
		}
		return FReply::Handled();
	}

	void STerminalView::OnFocusLost(const FFocusEvent& Event)
	{
		ITextInputMethodSystem* const System = FSlateApplication::Get().GetTextInputMethodSystem();
		if (System != nullptr && ImeNotifier.IsValid() && System->IsActiveContext(Ime.ToSharedRef()))
		{
			// Text that is being composed is typed, as in other programs, not lost.
			if (Ime->IsComposing())
			{
				ImeNotifier->CancelComposition();
			}
			System->DeactivateContext(Ime.ToSharedRef());
		}
	}

	void STerminalView::UpdateIme(const FGeometry& Geometry)
	{
		const FScreenBuffer& Screen = Session->Screen();
		const bool bMoved = Ime->Place(Geometry, CellSize(Geometry.Scale), FIntPoint(Screen.CursorCol(), Screen.CursorRow()), FIntPoint(Screen.Cols(), Screen.Rows()));
		const int32 Removed = Ime->Settle();
		if (!ImeNotifier.IsValid())
		{
			return;
		}
		if (Removed > 0)
		{
			ImeNotifier->NotifyTextChanged(0, Removed, 0);
			ImeNotifier->NotifySelectionChanged();
		}
		if (bMoved && HasKeyboardFocus())
		{
			ImeNotifier->NotifyLayoutChanged(ITextInputMethodChangeNotifier::ELayoutChangeType::Changed);
		}
	}

	FShapedGlyphSequenceRef STerminalView::ShapedPiece(const FString& Piece, float Scale) const
	{
		if (Scale != ShapedScale || Shaped.Num() > 500)
		{
			Shaped.Reset();
			ShapedScale = Scale;
		}
		const FShapedGlyphSequencePtr* const Known = Shaped.Find(Piece);
		if (Known == nullptr || (*Known)->IsDirty())
		{
			const FShapedGlyphSequenceRef Made = FSlateApplication::Get().GetRenderer()->GetFontCache()->ShapeBidirectionalText(
				Piece, Font, Scale, TextBiDi::ETextDirection::LeftToRight, ETextShapingMethod::FullShaping);
			Shaped.Add(Piece, Made);
			return Made;
		}
		return Known->ToSharedRef();
	}

	int64 STerminalView::FirstLine() const
	{
		return Session->Screen().ScrollbackLinesAdded() - Session->Screen().ScrollbackCount();
	}

	void STerminalView::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
	{
		// While scrolled up, the same lines stay in view as output arrives below.
		const FScreenBuffer& Screen = Session->Screen();
		const int64 Added = Screen.ScrollbackLinesAdded();
		if (ScrollLines > 0 && Added > SeenLinesAdded)
		{
			ScrollLines += int32(Added - SeenLinesAdded);
		}
		SeenLinesAdded = Added;
		ScrollLines = FMath::Clamp(ScrollLines, 0, Screen.ScrollbackCount());
		UpdateIme(AllottedGeometry);

		FIntPoint Grid;
		if (!TerminalGridFor(FVector2D(AllottedGeometry.GetLocalSize()), CellSize(AllottedGeometry.Scale), Grid))
		{
			return;
		}
		if (Grid != WantedGrid)
		{
			WantedSince = WantedGrid == FIntPoint::ZeroValue ? 0.0 : InCurrentTime;
			WantedGrid = Grid;
		}
		// Not at every step while the user drags an edge.
		if (InCurrentTime - WantedSince >= TermViewResizeDelay)
		{
			Session->Resize(Grid.X, Grid.Y);
		}
	}

	int32 STerminalView::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
	{
		const FScreenBuffer& Screen = Session->Screen();
		const FVector2D Cell = CellSize(AllottedGeometry.Scale);
		const FSlateBrush* White = FAppStyle::GetBrush("WhiteBrush");
		const int32 BackLayer = LayerId;
		const int32 SelectionLayer = LayerId + 1;
		const int32 TextLayer = LayerId + 2;
		const int32 TopLayer = LayerId + 3;

		const auto Box = [&](int32 Layer, double X, double Y, double W, double H, const FLinearColor& Color)
		{
			FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(FVector2f(W, H), FSlateLayoutTransform(FVector2f(X, Y))), White, ESlateDrawEffect::None, Color);
		};
		const auto Text = [&](double X, double Y, double W, const FString& String, const FSlateFontInfo& TextFont, const FLinearColor& Color, int32 Layer)
		{
			FSlateDrawElement::MakeText(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(FVector2f(W, Cell.Y), FSlateLayoutTransform(FVector2f(X, Y))), String, TextFont, ESlateDrawEffect::None, Color);
		};

		const FVector2D Size(AllottedGeometry.GetLocalSize());
		Box(BackLayer, 0, 0, Size.X, Size.Y, TermViewColor(FTerminalColor(), false));

		const int32 TopLine = Screen.ViewportTopLine(ScrollLines);
		const int64 TopId = FirstLine() + TopLine;
		const FAnchor SelMin = SelectionEnd < SelectionStart ? SelectionEnd : SelectionStart;
		const FAnchor SelMax = SelectionEnd < SelectionStart ? SelectionStart : SelectionEnd;

		/** Cells next to each other in one row, from column FirstCol on. */
		const auto DrawCells = [&](TConstArrayView<FTerminalCell> Cells, int32 FirstCol, double Y, int32 PaperLayer, int32 InkLayer)
		{
			for (int32 Start = 0; Start < Cells.Num();)
			{
				const FTerminalCell& Style = Cells[Start];
				int32 End = Start + 1;
				while (End < Cells.Num() && TermViewSameStyle(Cells[End], Style))
				{
					++End;
				}
				const bool bReverse = EnumHasAnyFlags(Style.Attrs, ETerminalStyle::Reverse);
				FLinearColor Fore = bReverse ? TermViewColor(Style.Bg, false) : TermViewColor(Style.Fg, true);
				if (bReverse || Style.Bg.Kind != ETerminalColorKind::Default)
				{
					Box(PaperLayer, (FirstCol + Start) * Cell.X, Y, (End - Start) * Cell.X, Cell.Y, bReverse ? TermViewColor(Style.Fg, true) : TermViewColor(Style.Bg, false));
				}
				if (EnumHasAnyFlags(Style.Attrs, ETerminalStyle::Faint))
				{
					Fore.A = 0.6f;
				}
				const bool bBold = EnumHasAnyFlags(Style.Attrs, ETerminalStyle::Bold);

				for (int32 Col = Start; Col < End;)
				{
					const int32 PieceStart = Col;
					Col = TerminalPieceEnd(Cells, PieceStart, End);
					FString Piece;
					bool bInk = false;
					for (int32 Index = PieceStart; Index < Col; ++Index)
					{
						if (Cells[Index].Width > 0)
						{
							TermViewAppend(Piece, TerminalGlyphFor(Cells[Index].CodePoint));
							bInk |= Cells[Index].CodePoint > 0x20;
						}
					}
					if (!bInk)
					{
						continue;
					}
					const double X = (FirstCol + PieceStart) * Cell.X;
					// Characters beyond 16 bits as well: the plain way to draw text takes them for two.
					const bool bShape = Cells[PieceStart].CodePoint > 0xFFFF || TermViewNeedsNeighbours(Cells[PieceStart].CodePoint) || TermViewIsMark(Cells[Col - 1].CodePoint);
					const auto Ink = [&](double Left)
					{
						if (bShape)
						{
							FSlateDrawElement::MakeShapedText(OutDrawElements, InkLayer, AllottedGeometry.ToPaintGeometry(FVector2f((Col - PieceStart + 1) * Cell.X, Cell.Y), FSlateLayoutTransform(FVector2f(Left, Y))),
								ShapedPiece(Piece, AllottedGeometry.Scale), ESlateDrawEffect::None, Fore, Fore);
						}
						else
						{
							Text(Left, Y, (Col - PieceStart + 1) * Cell.X, Piece, Font, Fore, InkLayer);
						}
					};
					Ink(X);
					if (bBold)
					{
						// The font has no bold face: drawn twice, a little apart.
						Ink(X + 0.6);
					}
				}
				if (EnumHasAnyFlags(Style.Attrs, ETerminalStyle::Underline))
				{
					Box(InkLayer, (FirstCol + Start) * Cell.X, Y + Cell.Y - 1.0, (End - Start) * Cell.X, 1.0, Fore);
				}
				if (EnumHasAnyFlags(Style.Attrs, ETerminalStyle::CrossedOut))
				{
					Box(InkLayer, (FirstCol + Start) * Cell.X, Y + Cell.Y * 0.5, (End - Start) * Cell.X, 1.0, Fore);
				}
				Start = End;
			}
		};

		TArray<FTerminalCell> Cells;
		Cells.SetNum(Screen.Cols());
		for (int32 Row = 0; Row < Screen.Rows(); ++Row)
		{
			const double Y = Row * Cell.Y;
			for (int32 Col = 0; Col < Cells.Num(); ++Col)
			{
				Cells[Col] = Screen.CellAtAbsolute(TopLine + Row, Col);
			}

			DrawCells(Cells, 0, Y, BackLayer, TextLayer);

			const int64 Id = TopId + Row;
			if (bHasSelection && Id >= SelMin.Line && Id <= SelMax.Line)
			{
				const int32 First = Id == SelMin.Line ? FMath::Clamp(SelMin.Col, 0, Screen.Cols() - 1) : 0;
				const int32 Last = Id == SelMax.Line ? FMath::Clamp(SelMax.Col, 0, Screen.Cols() - 1) : Screen.Cols() - 1;
				Box(SelectionLayer, First * Cell.X, Y, (Last - First + 1) * Cell.X, Cell.Y, FLinearColor(0.03f, 0.17f, 0.69f, 0.45f));
			}
		}

		const FString Composed = Ime->Pending();
		if (ScrollLines == 0 && !Composed.IsEmpty())
		{
			// What an input method is composing: over the screen, from the cursor on, underlined.
			const TArray<FIntPoint> Places = TerminalTextCells(Composed, FIntPoint(Screen.CursorCol(), Screen.CursorRow()), FIntPoint(Screen.Cols(), Screen.Rows()));
			for (int32 Index = 0; Index < Composed.Len();)
			{
				const FIntPoint From = Places[Index];
				Cells.Reset();
				while (Index < Composed.Len() && Places[Index].Y == From.Y)
				{
					FTerminalCell& Added = Cells.AddDefaulted_GetRef();
					Added.CodePoint = TermViewNext(Composed, Index);
					Added.Bg = FTerminalColor::Indexed256(236);
					Added.Attrs = ETerminalStyle::Underline;
					if (TerminalCharWidth(Added.CodePoint) == 2)
					{
						FTerminalCell Half = Added;
						Half.CodePoint = 0;
						Half.Width = 0;
						Cells.Last().Width = 2;
						Cells.Add(Half);
					}
				}
				if (From.Y >= 0)
				{
					DrawCells(Cells, From.X, From.Y * Cell.Y, TopLayer, TopLayer + 1);
				}
			}
			const FIntPoint Caret = Places[Ime->PendingCaret()];
			Box(TopLayer + 1, FMath::Min(Caret.X * Cell.X, Size.X - 2.0), Caret.Y * Cell.Y, 2.0, Cell.Y, FLinearColor(0.8f, 0.8f, 0.8f));
		}
		else if (ScrollLines == 0 && Screen.bCursorVisible)
		{
			const int32 Col = FMath::Min(Screen.CursorCol(), Screen.Cols() - 1);
			Box(TopLayer, Col * Cell.X, Screen.CursorRow() * Cell.Y, Cell.X, Cell.Y, FLinearColor(0.6f, 0.6f, 0.6f, HasKeyboardFocus() ? 0.5f : 0.2f));
		}
		if (ScrollLines > 0)
		{
			const FString Message = FString::Printf(TEXT("%d line%s up - scroll down or type to return"), ScrollLines, ScrollLines == 1 ? TEXT("") : TEXT("s"));
			const FSlateFontInfo Small = FCoreStyle::GetDefaultFontStyle("Regular", 8);
			const FVector2D Extent(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Message, Small));
			const double X = Size.X - Extent.X - 14.0;
			Box(TopLayer, X, 4, Extent.X + 8, Extent.Y + 4, FLinearColor(0, 0, 0, 0.75f));
			Text(X + 4, 6, Extent.X + 8, Message, Small, FLinearColor(0.7f, 0.7f, 0.8f), TopLayer + 1);
		}
		return TopLayer + 1;
	}

	void STerminalView::Send(const TArray<uint8>& Bytes)
	{
		if (Bytes.Num() > 0)
		{
			ScrollLines = 0;
			Session->SendBytes(Bytes);
		}
	}

	void STerminalView::ScrollBy(int32 Lines)
	{
		ScrollLines = FMath::Clamp(ScrollLines + Lines, 0, Session->Screen().ScrollbackCount());
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	FReply STerminalView::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
	{
		const FKey Key = Event.GetKey();
		const bool bCtrl = Event.IsControlDown();
		const bool bAlt = Event.IsAltDown();
		const bool bShift = Event.IsShiftDown();
		if (Ime->IsComposing())
		{
			// The key belongs to the input method.
			return FReply::Handled();
		}
		if (bCtrl && bShift && !bAlt && Key == EKeys::C)
		{
			CopySelection();
		}
		else if (bCtrl && !bAlt && Key == EKeys::V)
		{
			Paste();
		}
		else if (bShift && (Key == EKeys::PageUp || Key == EKeys::PageDown))
		{
			ScrollBy(Key == EKeys::PageUp ? Session->Screen().Rows() : -Session->Screen().Rows());
		}
		else if (TerminalKeyFor(Key) != ETermKey::Character)
		{
			Send(EncodeKey(TerminalKeyFor(Key), TermViewMods(Event), 0, Session->Modes()));
		}
		else if (bCtrl != bAlt)
		{
			// With Ctrl or Alt alone a letter is a command, not text. Everything else comes as text, in OnKeyChar.
			const FString Name = Key.GetFName().ToString();
			if (Name.Len() == 1 && FChar::IsUpper(Name[0]))
			{
				Send(EncodeKey(ETermKey::Character, TermViewMods(Event), FChar::ToLower(Name[0]), Session->Modes()));
			}
		}
		return FReply::Handled();
	}

	FReply STerminalView::OnKeyChar(const FGeometry& Geometry, const FCharacterEvent& Event)
	{
		// With Ctrl or Alt alone OnKeyDown has dealt with the key. Both together are AltGr.
		if (Event.IsControlDown() != Event.IsAltDown())
		{
			return FReply::Handled();
		}
		const TCHAR C = Event.GetCharacter();
		uint32 CodePoint = C;
		if (C >= 0xD800 && C <= 0xDBFF)
		{
			HighSurrogate = C;
			return FReply::Handled();
		}
		if (C >= 0xDC00 && C <= 0xDFFF && HighSurrogate != 0)
		{
			CodePoint = 0x10000 + ((uint32(HighSurrogate) - 0xD800) << 10) + (uint32(C) - 0xDC00);
		}
		HighSurrogate = 0;
		Send(EncodeKey(ETermKey::Character, TermViewMods(Event), CodePoint, Session->Modes()));
		return FReply::Handled();
	}

	STerminalView::FAnchor STerminalView::AnchorAt(const FGeometry& Geometry, const FPointerEvent& Event) const
	{
		const FScreenBuffer& Screen = Session->Screen();
		const FIntPoint At = TerminalCellAt(FVector2D(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition())), CellSize(Geometry.Scale), FIntPoint(Screen.Cols(), Screen.Rows()));
		return { FirstLine() + Screen.ViewportTopLine(ScrollLines) + At.Y, At.X };
	}

	bool STerminalView::ReportMouse(const FGeometry& Geometry, const FPointerEvent& Event, ETermMouseEvent Kind, int32 Button) const
	{
		const FScreenBuffer& Screen = Session->Screen();
		const FIntPoint At = TerminalCellAt(FVector2D(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition())), CellSize(Geometry.Scale), FIntPoint(Screen.Cols(), Screen.Rows()));
		const TArray<uint8> Bytes = EncodeMouseSgr(Kind, Button, At.X + 1, At.Y + 1, TermViewMods(Event), Session->Modes());
		Session->SendBytes(Bytes);
		return Bytes.Num() > 0;
	}

	FReply STerminalView::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		const FReply Reply = FReply::Handled().SetUserFocus(SharedThis(this), EFocusCause::Mouse);
		if (Event.GetEffectingButton() == EKeys::RightMouseButton)
		{
			ShowMenu(Event);
			return Reply;
		}
		const int32 Button = TermViewButton(Event.GetEffectingButton());
		if (!Event.IsShiftDown() && ReportMouse(Geometry, Event, ETermMouseEvent::Press, Button))
		{
			ReportedButton = Button;
			ReportedCell = FIntPoint(-1, -1);
			return FReply(Reply).CaptureMouse(SharedThis(this));
		}
		if (Event.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return Reply;
		}
		SelectionStart = SelectionEnd = AnchorAt(Geometry, Event);
		bSelecting = true;
		bHasSelection = false;
		Invalidate(EInvalidateWidgetReason::Paint);
		return FReply(Reply).CaptureMouse(SharedThis(this));
	}

	FReply STerminalView::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		if (bSelecting)
		{
			SelectionEnd = AnchorAt(Geometry, Event);
			bHasSelection = !(SelectionStart == SelectionEnd);
			Invalidate(EInvalidateWidgetReason::Paint);
			return FReply::Handled();
		}
		if (Session->Modes().MouseTracking >= ETerminalMouseTracking::Drag && !Event.IsShiftDown())
		{
			// Once per cell, not once per pixel.
			const FAnchor At = AnchorAt(Geometry, Event);
			const FIntPoint CellNow(At.Col, int32(At.Line));
			if (CellNow != ReportedCell)
			{
				ReportedCell = CellNow;
				ReportMouse(Geometry, Event, ReportedButton >= 0 ? ETermMouseEvent::Drag : ETermMouseEvent::Move, FMath::Max(ReportedButton, 0));
			}
		}
		return ReportedButton >= 0 ? FReply::Handled() : FReply::Unhandled();
	}

	FReply STerminalView::OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		if (ReportedButton >= 0 && TermViewButton(Event.GetEffectingButton()) == ReportedButton)
		{
			ReportMouse(Geometry, Event, ETermMouseEvent::Release, ReportedButton);
			ReportedButton = -1;
			return FReply::Handled().ReleaseMouseCapture();
		}
		if (bSelecting && Event.GetEffectingButton() == EKeys::LeftMouseButton)
		{
			bSelecting = false;
			return FReply::Handled().ReleaseMouseCapture();
		}
		return FReply::Handled();
	}

	FReply STerminalView::OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event)
	{
		const float Delta = Event.GetWheelDelta();
		const int32 Notches = FMath::Clamp(FMath::RoundToInt32(FMath::Abs(Delta)), 1, 4);
		const ETermMouseEvent Kind = Delta > 0 ? ETermMouseEvent::WheelUp : ETermMouseEvent::WheelDown;
		// A program that asked for the mouse scrolls its own content.
		if (!Event.IsShiftDown() && ReportMouse(Geometry, Event, Kind, 0))
		{
			for (int32 Index = 1; Index < Notches; ++Index)
			{
				ReportMouse(Geometry, Event, Kind, 0);
			}
			return FReply::Handled();
		}
		ScrollBy(Delta > 0 ? TermViewWheelLines * Notches : -TermViewWheelLines * Notches);
		return FReply::Handled();
	}

	FCursorReply STerminalView::OnCursorQuery(const FGeometry& Geometry, const FPointerEvent& Event) const
	{
		return FCursorReply::Cursor(EMouseCursor::TextEditBeam);
	}

	void STerminalView::CopySelection() const
	{
		if (!bHasSelection)
		{
			return;
		}
		const int64 First = FirstLine();
		const FString Text = Session->Screen().SelectionText(int32(SelectionStart.Line - First), SelectionStart.Col, int32(SelectionEnd.Line - First), SelectionEnd.Col);
		if (!Text.IsEmpty())
		{
			FPlatformApplicationMisc::ClipboardCopy(*Text);
		}
	}

	void STerminalView::CopyAll() const
	{
		const FScreenBuffer& Screen = Session->Screen();
		FPlatformApplicationMisc::ClipboardCopy(*Screen.SelectionText(0, 0, Screen.ScrollbackCount() + Screen.Rows() - 1, Screen.Cols() - 1));
	}

	void STerminalView::SelectAll()
	{
		const FScreenBuffer& Screen = Session->Screen();
		SelectionStart = { FirstLine(), 0 };
		SelectionEnd = { FirstLine() + Screen.ScrollbackCount() + Screen.Rows() - 1, Screen.Cols() - 1 };
		bHasSelection = true;
		Invalidate(EInvalidateWidgetReason::Paint);
	}

	void STerminalView::Paste()
	{
		FString Text;
		FPlatformApplicationMisc::ClipboardPaste(Text);
		Send(EncodePaste(Text, Session->Modes()));
	}

	void STerminalView::ShowMenu(const FPointerEvent& Event)
	{
		const TSharedRef<STerminalView> Self = SharedThis(this);
		FMenuBuilder Menu(true, nullptr);
		Menu.AddMenuEntry(LOCTEXT("Copy", "Copy"), FText::GetEmpty(), FSlateIcon(),
			FUIAction(FExecuteAction::CreateSP(Self, &STerminalView::CopySelection), FCanExecuteAction::CreateLambda([this] { return bHasSelection; })));
		Menu.AddMenuEntry(LOCTEXT("CopyAll", "Copy all"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(Self, &STerminalView::CopyAll)));
		Menu.AddMenuEntry(LOCTEXT("SelectAll", "Select all"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(Self, &STerminalView::SelectAll)));
		Menu.AddMenuSeparator();
		Menu.AddMenuEntry(LOCTEXT("Paste", "Paste"), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateSP(Self, &STerminalView::Paste)));
		const FWidgetPath Path = Event.GetEventPath() != nullptr ? *Event.GetEventPath() : FWidgetPath();
		FSlateApplication::Get().PushMenu(Self, Path, Menu.MakeWidget(), Event.GetScreenSpacePosition(), FPopupTransitionEffect::ContextMenu);
	}
}

#undef LOCTEXT_NAMESPACE
