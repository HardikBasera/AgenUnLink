#include "Terminal/TerminalImeContext.h"
#include "Terminal/STerminalView.h"
#include "Widgets/SWindow.h"

namespace AgenUnLink
{
	void FTerminalImeContext::Changed() const
	{
		if (OnChanged)
		{
			OnChanged();
		}
	}

	bool FTerminalImeContext::Place(const FGeometry& InGeometry, const FVector2D& InCell, const FIntPoint& InCursor, const FIntPoint& InGrid)
	{
		if (InGeometry == Geometry && InCell == Cell && InCursor == Cursor && InGrid == Grid)
		{
			return false;
		}
		Geometry = InGeometry;
		Cell = InCell;
		Cursor = InCursor;
		Grid = InGrid;
		return true;
	}

	int32 FTerminalImeContext::Settle()
	{
		if (bComposing)
		{
			// Text that comes in one piece, from the emoji panel for example: the engine calls BeginComposition for it, and
			// nobody calls EndComposition. A real input method names its range within the same message.
			QuietFrames = bRangeKnown || Pending().IsEmpty() ? 0 : QuietFrames + 1;
			if (QuietFrames < 2)
			{
				return 0;
			}
			bComposing = false;
		}
		TypePending();
		const int32 Removed = Text.Len();
		if (Removed > 0)
		{
			Text.Reset();
			Typed = SelectionBegin = SelectionLength = Caret = 0;
		}
		return Removed;
	}

	void FTerminalImeContext::TypePending()
	{
		FString Now = Pending().Replace(TEXT("\r\n"), TEXT("\r")).Replace(TEXT("\n"), TEXT("\r"));
		// Text is only text: a control character in it would be a key press or a command for the program.
		Now.GetCharArray().RemoveAll([](TCHAR C) { return (C != 0 && C < 0x20 && C != TEXT('\r') && C != TEXT('\t')) || (C >= 0x7F && C <= 0x9F); });
		Typed = Text.Len();
		if (!Now.IsEmpty() && OnCommit)
		{
			OnCommit(Now);
		}
	}

	void FTerminalImeContext::GetSelectionRange(uint32& OutBeginIndex, uint32& OutLength, ECaretPosition& OutCaretPosition)
	{
		OutBeginIndex = SelectionBegin;
		OutLength = SelectionLength;
		OutCaretPosition = SelectionLength > 0 && Caret == SelectionBegin ? ECaretPosition::Beginning : ECaretPosition::Ending;
	}

	void FTerminalImeContext::SetSelectionRange(const uint32 InBeginIndex, const uint32 InLength, const ECaretPosition InCaretPosition)
	{
		SelectionBegin = int32(FMath::Min<uint32>(InBeginIndex, Text.Len()));
		SelectionLength = int32(FMath::Min<uint32>(InLength, Text.Len() - SelectionBegin));
		Caret = InCaretPosition == ECaretPosition::Beginning ? SelectionBegin : SelectionBegin + SelectionLength;
		Changed();
	}

	void FTerminalImeContext::GetTextInRange(const uint32 InBeginIndex, const uint32 InLength, FString& OutString)
	{
		const int32 Begin = int32(FMath::Min<uint32>(InBeginIndex, Text.Len()));
		OutString = Text.Mid(Begin, int32(FMath::Min<uint32>(InLength, Text.Len() - Begin)));
	}

	void FTerminalImeContext::SetTextInRange(const uint32 InBeginIndex, const uint32 InLength, const FString& InString)
	{
		const int32 Begin = int32(FMath::Min<uint32>(InBeginIndex, Text.Len()));
		const int32 Length = int32(FMath::Min<uint32>(InLength, Text.Len() - Begin));
		Text = Text.Left(Begin) + InString + Text.Mid(Begin + Length);
		// What was typed cannot be taken back; only a change before its end moves the border.
		Typed = FMath::Min(Typed, Begin);
		SelectionBegin = Caret = Begin + InString.Len();
		SelectionLength = 0;
		QuietFrames = 0;
		Changed();
	}

	bool FTerminalImeContext::GetTextBounds(const uint32 InBeginIndex, const uint32 InLength, FVector2D& OutPosition, FVector2D& OutSize)
	{
		const FString Shown = Pending();
		const TArray<FIntPoint> Cells = TerminalTextCells(Shown, Cursor, Grid);
		const int32 First = FMath::Clamp(int32(FMath::Min<uint32>(InBeginIndex, Text.Len())) - Typed, 0, Shown.Len());
		const int32 Last = FMath::Clamp(int32(FMath::Min<uint32>(InLength, Shown.Len() - First)) + First, First, Shown.Len());
		FIntPoint From = Cells[First];
		FIntPoint Size(Cells[Last].X - From.X, 1);
		if (Cells[Last].Y != From.Y)
		{
			From.X = 0;
			Size = FIntPoint(Grid.X, Cells[Last].Y - From.Y + 1);
		}
		OutPosition = FVector2D(Geometry.LocalToAbsolute(FVector2D(From) * Cell));
		OutSize = FVector2D(Size) * Cell * Geometry.Scale;
		return false;	// not cut off
	}

	void FTerminalImeContext::GetScreenBounds(FVector2D& OutPosition, FVector2D& OutSize)
	{
		OutPosition = FVector2D(Geometry.GetAbsolutePosition());
		OutSize = FVector2D(Geometry.GetAbsoluteSize());
	}

	TSharedPtr<FGenericWindow> FTerminalImeContext::GetWindow()
	{
		const TSharedPtr<SWindow> Owner = Window.Pin();
		return Owner.IsValid() ? Owner->GetNativeWindow() : nullptr;
	}

	void FTerminalImeContext::BeginComposition()
	{
		bComposing = true;
		bRangeKnown = false;
		QuietFrames = 0;
		Changed();
	}

	void FTerminalImeContext::UpdateCompositionRange(const int32 InBeginIndex, const uint32 InLength)
	{
		bRangeKnown = true;
	}

	void FTerminalImeContext::EndComposition()
	{
		if (bComposing)
		{
			bComposing = false;
			TypePending();
			Changed();
		}
	}
}
