#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Terminal/TerminalInput.h"
#include "Widgets/SLeafWidget.h"

struct FKey;

namespace AgenUnLink
{
	class FTerminalSession;

	/** Columns and rows of whole cells in Size, at least one each. False, OutGrid unchanged, when there is no real size yet. Pure. */
	AGENUNLINKEDITOR_API bool TerminalGridFor(const FVector2D& Size, const FVector2D& Cell, FIntPoint& OutGrid);
	/** The cell at a point of the widget, X = column, Y = row; the nearest one when the point is outside. Pure. */
	AGENUNLINKEDITOR_API FIntPoint TerminalCellAt(const FVector2D& Point, const FVector2D& Cell, const FIntPoint& Grid);
	/** What to draw for CodePoint: a look-alike for symbols that AI CLIs use and the engine fonts do not have, otherwise itself. Pure. */
	AGENUNLINKEDITOR_API uint32 TerminalGlyphFor(uint32 CodePoint);
	/** The terminal key of a Slate key; Character when it has none of its own. Pure. */
	AGENUNLINKEDITOR_API ETermKey TerminalKeyFor(const FKey& Key);

	/**
	 * Shows the screen of a session and sends it keys, pasted text and mouse reports. While it has the focus it takes
	 * every key, so no editor shortcut fires. Scrollback with the wheel or Shift+PageUp/PageDown; selection by dragging
	 * (with Shift when the program asked for the mouse); Ctrl+Shift+C copies, Ctrl+V pastes, the right button has a menu.
	 */
	class AGENUNLINKEDITOR_API STerminalView : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(STerminalView) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, FTerminalSession& InSession);
		virtual ~STerminalView() override;

		void SetFontSize(int32 Size);

		virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
		virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(200, 100); }
		virtual bool SupportsKeyboardFocus() const override { return true; }
		virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;
		virtual FReply OnKeyUp(const FGeometry& Geometry, const FKeyEvent& Event) override { return FReply::Handled(); }
		virtual FReply OnKeyChar(const FGeometry& Geometry, const FCharacterEvent& Event) override;
		virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
		virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
		virtual FReply OnMouseButtonDoubleClick(const FGeometry& Geometry, const FPointerEvent& Event) override { return OnMouseButtonDown(Geometry, Event); }
		virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
		virtual FReply OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override;
		virtual FCursorReply OnCursorQuery(const FGeometry& Geometry, const FPointerEvent& Event) const override;

	private:
		/** A cell by a line number that stays with its line while output scrolls. */
		struct FAnchor
		{
			int64 Line = 0;
			int32 Col = 0;
			bool operator<(const FAnchor& Other) const { return Line != Other.Line ? Line < Other.Line : Col < Other.Col; }
			bool operator==(const FAnchor& Other) const { return Line == Other.Line && Col == Other.Col; }
		};

		FVector2D CellSize(float Scale) const;
		/** The line number of the first line the buffer still has. */
		int64 FirstLine() const;
		FAnchor AnchorAt(const FGeometry& Geometry, const FPointerEvent& Event) const;
		/** Sends a mouse report. False when the program did not ask for it. */
		bool ReportMouse(const FGeometry& Geometry, const FPointerEvent& Event, ETermMouseEvent Kind, int32 Button) const;
		void ScrollBy(int32 Lines);
		void Send(const TArray<uint8>& Bytes);
		void CopySelection() const;
		void CopyAll() const;
		void SelectAll();
		void Paste();
		void ShowMenu(const FPointerEvent& Event);

		FTerminalSession* Session = nullptr;
		FDelegateHandle ChangedHandle;
		FSlateFontInfo Font;

		/** Lines the view is scrolled up from the newest; 0 = follows the output. */
		int32 ScrollLines = 0;
		int64 SeenLinesAdded = 0;

		FAnchor SelectionStart;
		FAnchor SelectionEnd;
		bool bHasSelection = false;
		bool bSelecting = false;
		/** The button whose press was reported to the program; -1 = none. */
		int32 ReportedButton = -1;
		FIntPoint ReportedCell = FIntPoint(-1, -1);

		FIntPoint WantedGrid = FIntPoint::ZeroValue;
		double WantedSince = 0.0;
		TCHAR HighSurrogate = 0;
	};
}
