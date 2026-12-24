#pragma once

#include "Chat/ChatSession.h"
#include "Chat/ChatUpdate.h"
#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SBorder;
class SBox;
class SMultiLineEditableTextBox;
class SScrollBox;
class SVerticalBox;
class SWrapBox;

namespace AgenUnLink
{
	struct FChatLook;

	/** The Chat page: the conversation, the message box and the menus. Draws what FChatSession holds. */
	class AGENUNLINKEDITOR_API SChatView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SChatView) : _Session(nullptr), _Update(nullptr), _bAutoStart(true) {}
			/** Null = the editor's own. */
			SLATE_ARGUMENT(FChatSession*, Session)
			/** Null = the editor's own, or none for another session. */
			SLATE_ARGUMENT(FChatUpdate*, Update)
			/** Whether the AI starts as soon as the page is on the screen. */
			SLATE_ARGUMENT(bool, bAutoStart)
			/** The user wants to see what to install or update. */
			SLATE_EVENT(FSimpleDelegate, OnOpenSetup)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		virtual ~SChatView() override;

		void FocusInput();

		virtual FReply OnDragOver(const FGeometry& Geometry, const FDragDropEvent& Event) override;
		virtual void OnDragLeave(const FDragDropEvent& Event) override;
		virtual FReply OnDrop(const FGeometry& Geometry, const FDragDropEvent& Event) override;

		// What the menus hold. Public for tests.
		TSharedRef<SWidget> MenuAdd();
		TSharedRef<SWidget> MenuMode();
		TSharedRef<SWidget> MenuModel();
		TSharedRef<SWidget> MenuAccount();

		/** "high" is High, "xhigh" is Extra high. */
		static FString EffortName(const FString& Id);
		/** Without what is in brackets: "Default (recommended)" is too long for a button. */
		static FString ShortName(const FString& Label);

	private:
		struct FSteps
		{
			FString Id;
			TSharedPtr<SVerticalBox> List;
			int32 Count = 0;
			bool bDone = false;
			bool bOpen = true;
		};
		using FObject = TSharedRef<FJsonObject>;

		void Build();
		/** After a start that failed for a missing program: starts as soon as it is there. */
		void StartWhenInstalled();
		void Refresh();
		void DrawProblem();
		void DrawUpdate();
		TSharedRef<SWidget> MakeHead();
		TSharedRef<SWidget> MakeComposer();

		// the conversation
		void RebuildThread();
		void ItemChanged(const FChatItem& Item, bool bNew);
		void Place(const FChatItem& Item);
		void FinishSteps();
		void ScrollToEnd();
		TSharedRef<SWidget> Draw(const FChatItem& Item);
		TSharedRef<SWidget> DrawUser(const FChatItem& Item);
		TSharedRef<SWidget> DrawText(const FChatItem& Item);
		TSharedRef<SWidget> DrawStep(const FChatItem& Item);
		TSharedRef<SWidget> DrawAsk(const FChatItem& Item);
		TSharedRef<SWidget> DrawQuestion(const FChatItem& Item);
		TSharedRef<SWidget> DrawChanges(const FChatItem& Item);
		TSharedRef<SWidget> DrawEmpty();

		// the message box
		void RefreshAttachments();
		void SendOrStop();
		FReply OnKey(const FGeometry& Geometry, const FKeyEvent& Event);
		/** Adds what it can and explains the first thing it couldn't. */
		void Attach(TConstArrayView<TFunction<TSharedPtr<FJsonObject>(FString&)>> Makers);
		void AttachFiles(const TArray<FString>& Files);
		void AttachSelection();
		void Paste();

		TSharedRef<SWidget> Button(const FString& Text, TFunction<void()> Click, int32 Kind = 0, TAttribute<bool> Enabled = true, const FString& Tip = FString()) const;
		TSharedRef<SWidget> Option(const FString& Name, const FString& Hint, bool bOn, TFunction<void()> Pick, bool bEnabled = true) const;
		TSharedRef<SWidget> Selectable(const FString& Text, bool bRich, int32 Size = 0) const;
		void Command(const TCHAR* Type, TFunctionRef<void(FJsonObject&)> Fill) const;

		FChatSession* Session = nullptr;
		FChatUpdate* Update = nullptr;
		FSimpleDelegate OnOpenSetup;
		bool bAutoStart = true;

		const FChatLook* Look = nullptr;
		FString LookOf;
		TSharedPtr<SBorder> Root;
		TSharedPtr<SBox> Problem;
		FString ProblemShown;
		TSharedPtr<SBox> Newer;         // about a newer version of the AI
		FString NewerShown;
		TSharedPtr<SScrollBox> Scroll;
		TSharedPtr<SVerticalBox> Column;
		TMap<FString, TSharedPtr<SBox>> Rows;
		TArray<TSharedRef<FSteps>> Steps;
		TSharedPtr<FSteps> OpenSteps;   // the group at the end of the conversation
		TSet<FString> ShowCode;
		TSet<FString> OpenedSteps;
		bool bDetails = false;
		FString LateItem;               // a long reply that is drawn again a little later
		FString UndoState;
		bool bWasMissing = false;       // a needed program, at the last look
		bool bDropping = false;         // something that can be added is over the page
		TSharedPtr<SMultiLineEditableTextBox> Input;
		TSharedPtr<SWrapBox> Tiles;
		TSharedPtr<FString> Code;       // from the browser, while signing in
		FDelegateHandle ResetHandle, ItemHandle, ChangedHandle;
	};
}
