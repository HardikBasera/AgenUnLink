#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/ITextInputMethodSystem.h"
#include "Layout/Geometry.h"

class SWindow;

namespace AgenUnLink
{
	/**
	 * What a Windows input method (Japanese, Chinese, Korean, the emoji panel, dictation) needs from the terminal: a small
	 * text of its own. It holds what is being composed, shown at the cursor by the view, and is typed when the composing ends.
	 * All positions are UTF-16 units, as Windows counts them.
	 */
	class AGENUNLINKEDITOR_API FTerminalImeContext : public ITextInputMethodContext
	{
	public:
		/** Text to type into the program. */
		TFunction<void(const FString&)> OnCommit;
		/** The composed text or its caret changed. */
		TFunction<void()> OnChanged;

		void SetWindow(const TSharedPtr<SWindow>& InWindow) { Window = InWindow; }
		/** Where the terminal is and where its cursor stands. True when that changed. */
		bool Place(const FGeometry& InGeometry, const FVector2D& InCell, const FIntPoint& InCursor, const FIntPoint& InGrid);
		/** The text that is composed and not typed yet. */
		FString Pending() const { return Text.Mid(Typed); }
		/** The caret in Pending(). */
		int32 PendingCaret() const { return FMath::Clamp(Caret - Typed, 0, Text.Len() - Typed); }
		/**
		 * To be called once per frame. Types text that was inserted without composing, and forgets typed text.
		 * Returns how many units were removed from the start of the text: Windows has to be told.
		 */
		int32 Settle();

		virtual bool IsComposing() override { return bComposing; }
		virtual bool IsReadOnly() override { return false; }
		virtual uint32 GetTextLength() override { return Text.Len(); }
		virtual void GetSelectionRange(uint32& OutBeginIndex, uint32& OutLength, ECaretPosition& OutCaretPosition) override;
		virtual void SetSelectionRange(const uint32 InBeginIndex, const uint32 InLength, const ECaretPosition InCaretPosition) override;
		virtual void GetTextInRange(const uint32 InBeginIndex, const uint32 InLength, FString& OutString) override;
		virtual void SetTextInRange(const uint32 InBeginIndex, const uint32 InLength, const FString& InString) override;
		virtual int32 GetCharacterIndexFromPoint(const FVector2D& InPoint) override { return INDEX_NONE; }
		virtual bool GetTextBounds(const uint32 InBeginIndex, const uint32 InLength, FVector2D& OutPosition, FVector2D& OutSize) override;
		virtual void GetScreenBounds(FVector2D& OutPosition, FVector2D& OutSize) override;
		virtual TSharedPtr<FGenericWindow> GetWindow() override;
		virtual void BeginComposition() override;
		virtual void UpdateCompositionRange(const int32 InBeginIndex, const uint32 InLength) override;
		virtual void EndComposition() override;

	private:
		void Changed() const;
		/** Types what is pending, with line ends as the Enter key sends them. */
		void TypePending();

		FString Text;
		/** Units at the start of Text that were typed already. They stay until Settle: Windows still counts them. */
		int32 Typed = 0;
		int32 SelectionBegin = 0;
		int32 SelectionLength = 0;
		int32 Caret = 0;
		bool bComposing = false;
		/** Windows named the range that is composed: it will also say when the composing ends. */
		bool bRangeKnown = false;
		int32 QuietFrames = 0;

		TWeakPtr<SWindow> Window;
		FGeometry Geometry;
		FVector2D Cell = FVector2D(8.0, 16.0);
		FIntPoint Cursor = FIntPoint::ZeroValue;
		FIntPoint Grid = FIntPoint(1, 1);
	};
}
