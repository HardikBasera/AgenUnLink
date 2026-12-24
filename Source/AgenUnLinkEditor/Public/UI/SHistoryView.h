#pragma once

#include "Async/Future.h"
#include "CoreMinimal.h"
#include "History/HistoryList.h"
#include "Widgets/SCompoundWidget.h"

class FSlateStyleSet;
class SScrollBox;
class SVerticalBox;

namespace AgenUnLink
{
	/** The History page: the project's conversations with all CLIs, to filter, search, read and resume. */
	class SHistoryView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SHistoryView) {}
			/** A conversation has been resumed in the terminal. */
			SLATE_EVENT(FSimpleDelegate, OnResumed)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		virtual ~SHistoryView() override;

	private:
		using FConversations = TSharedPtr<const TArray<FConversation>>;

		/** Reads the files on a background thread, then shows them. */
		void Reload();
		/** Builds the list for the present filters. */
		void Refresh();
		void ScrollToNewest();
		TSharedRef<SWidget> MakeToolbar();
		TSharedRef<SWidget> MakeCard(int32 Index);
		TSharedRef<SWidget> MakeCardHead(int32 Index, TSharedRef<SVerticalBox> Body);
		/** Fills the open card with its last NumTurns rows. */
		void FillBody(int32 Index, TSharedRef<SVerticalBox> Body, int32 NumTurns);
		TSharedRef<SWidget> MakeMessage(int32 Index, int32 Turn);
		TSharedRef<SWidget> MakeAction(const FHistoryTurn& Turn);
		void Resume(int32 Index);

		FSimpleDelegate OnResumed;
		FHistoryQuery Query;
		FConversations Conversations;   // newest first; null until the first load is over
		TFuture<TArray<FConversation>> Loading;
		TSet<int32> OpenCards;
		bool bOlderOpen = false;
		TSharedPtr<SScrollBox> List;
		TSharedPtr<FSlateStyleSet> RichStyle;
	};
}
