#include "UI/SHistoryView.h"
#include "AgenUnLinkPaths.h"
#include "Algo/Count.h"
#include "Async/Async.h"
#include "Cli/CliProviders.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Framework/Text/RichTextLayoutMarshaller.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformMisc.h"
#include "Misc/MessageDialog.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateStyle.h"
#include "UI/UiFont.h"
#include "Terminal/TerminalSession.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSearchBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"

namespace AgenUnLink
{
	namespace
	{
		/** A long conversation opens with its end; each click shows as many rows more. */
		constexpr int32 HistViewPage = 100;
		constexpr float HistViewTextWidth = 720.0f;

		FText HistViewText(const FString& Text)
		{
			return FText::FromString(Text);
		}

		FSlateColor HistViewColor(uint8 R, uint8 G, uint8 B)
		{
			return FSlateColor(FLinearColor(FColor(R, G, B)));
		}

		/** The folder with the CLIs' own files. The variable is for pictures and tests with made-up conversations. */
		FString HistViewHome()
		{
			const FString Other = FPlatformMisc::GetEnvironmentVariable(TEXT("AGENUNLINK_HISTORY_HOME"));
			return Other.IsEmpty() ? FPlatformMisc::GetEnvironmentVariable(TEXT("USERPROFILE")) : Other;
		}

		FString HistViewAgentName(const FString& Agent)
		{
			const FCliProviderInfo* Provider = FindCliProvider(Agent);
			return Provider != nullptr ? Provider->DisplayName : FString(TEXT("Analysis"));
		}

		FSlateColor HistViewAgentColor(const FString& Agent)
		{
			const FCliProviderInfo* Provider = FindCliProvider(Agent);
			return Provider != nullptr ? FSlateColor(FLinearColor(Provider->AccentColor)) : HistViewColor(0xE2, 0xB1, 0x4E);
		}

		TSharedRef<SWidget> HistViewHint(const FString& Text)
		{
			return SNew(SBox).Padding(8.0f)[SNew(STextBlock).Text(HistViewText(Text)).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground())];
		}

		TSharedRef<STextBlock> HistViewSmall(const FString& Text, const FSlateColor& Color)
		{
			return SNew(STextBlock).Text(HistViewText(Text)).TextStyle(&UiTextStyle("SmallText")).ColorAndOpacity(Color);
		}

		TSharedRef<SWidget> HistViewArrow(TAttribute<bool> Open)
		{
			return SNew(SImage).ColorAndOpacity(FSlateColor::UseForeground())
				.Image_Lambda([Open] { return FAppStyle::GetBrush(Open.Get() ? "TreeArrow_Expanded" : "TreeArrow_Collapsed"); });
		}

		/** As wide as the page, but not wider than text is easy to read. */
		TSharedRef<SWidget> HistViewColumn(TSharedRef<SWidget> Content)
		{
			return SNew(SHorizontalBox) + SHorizontalBox::Slot().FillWidth(1.0f).MaxWidth(HistViewTextWidth)[Content];
		}
	}

	void SHistoryView::Construct(const FArguments& InArgs)
	{
		OnResumed = InArgs._OnResumed;

		RichStyle = MakeShared<FSlateStyleSet>("AgenUnLinkHistoryStyle");
		const FTextBlockStyle Normal = UiTextStyle("NormalText");
		const int32 Size = FMath::RoundToInt32(Normal.Font.Size);
		const auto Add = [this, &Normal, Size](FName Name, const ANSICHAR* Face)
		{
			RichStyle->Set(Name, FTextBlockStyle(Normal).SetFont(UiFont(Face, Size)));
		};
		Add("b", "Bold");
		Add("i", "Italic");
		Add("bi", "BoldItalic");
		RichStyle->Set("code", FTextBlockStyle(Normal).SetFont(UiFont("Mono", Size)).SetColorAndOpacity(HistViewColor(0xC6, 0xA0, 0xF6)));

		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)[MakeToolbar()]
			+ SVerticalBox::Slot().FillHeight(1.0f)[SAssignNew(List, SScrollBox)]
		];
		Refresh();
		// Timers run only while the page is on the screen, so nothing is read before somebody opens it.
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float)
		{
			Reload();
			return EActiveTimerReturnType::Stop;
		}));
	}

	SHistoryView::~SHistoryView()
	{
		// The thread runs this module's code, which may be unloaded next.
		if (Loading.IsValid())
		{
			Loading.Wait();
		}
	}

	void SHistoryView::Reload()
	{
		if (Loading.IsValid())
		{
			return;
		}
		Conversations.Reset();
		Refresh();
		Loading = Async(EAsyncExecution::Thread, [Home = HistViewHome(), Root = ProjectRoot(), Data = ProjectDataDir()]
		{
			return LoadHistory(Home, Root, Data);
		});
		RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float)
		{
			if (!Loading.IsReady())
			{
				return EActiveTimerReturnType::Continue;
			}
			Conversations = MakeShared<const TArray<FConversation>>(Loading.Consume());
			OpenCards = { 0 };
			Refresh();
			ScrollToNewest();
			return EActiveTimerReturnType::Stop;
		}));
	}

	void SHistoryView::ScrollToNewest()
	{
		if (Query.bNewestFirst)
		{
			List->ScrollToStart();
			return;
		}
		// The height of new text is known only after it has been drawn and wrapped, so the end moves for a few frames.
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda([this, Frames = 0](double, float) mutable
		{
			List->ScrollToEnd();
			return ++Frames < 5 && !Query.bNewestFirst ? EActiveTimerReturnType::Continue : EActiveTimerReturnType::Stop;
		}));
	}

	TSharedRef<SWidget> SHistoryView::MakeToolbar()
	{
		const auto Choice = [this](const TCHAR* Label, TArray<FString> Names, TFunction<int32()> Get, TFunction<void(int32)> Set) -> TSharedRef<SWidget>
		{
			return SNew(SComboButton).ToolTipText(HistViewText(Label))
				.ButtonContent()[SNew(STextBlock).Text_Lambda([Names, Get] { return HistViewText(Names[Get()]); })]
				.OnGetMenuContent_Lambda([this, Names, Get, Set]
				{
					FMenuBuilder Menu(true, nullptr);
					for (int32 Index = 0; Index < Names.Num(); ++Index)
					{
						Menu.AddMenuEntry(HistViewText(Names[Index]), FText::GetEmpty(), FSlateIcon(), FUIAction(
							FExecuteAction::CreateLambda([this, Set, Index] { Set(Index); Refresh(); ScrollToNewest(); }), FCanExecuteAction(),
							FIsActionChecked::CreateLambda([Get, Index] { return Get() == Index; })), NAME_None, EUserInterfaceActionType::RadioButton);
					}
					return Menu.MakeWidget();
				});
		};

		TArray<FString> Agents = { TEXT("All AIs") };
		for (const FCliProviderInfo& Provider : CliProviders())
		{
			Agents.Add(Provider.DisplayName);
		}
		Agents.Add(TEXT("Analysis"));
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				Choice(TEXT("Date"), { TEXT("All dates"), TEXT("Today"), TEXT("Last 7 days"), TEXT("Last 30 days") },
					[this] { return int32(Query.Dates); }, [this](int32 Index) { Query.Dates = EHistoryDates(Index); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				Choice(TEXT("AI"), Agents,
					[this] { return Query.Agent == HistoryAgent::Analysis ? int32(CliProviders().Num()) + 1 : int32(CliProviders().IndexOfByPredicate([this](const FCliProviderInfo& Provider) { return Provider.Id == Query.Agent; })) + 1; },
					[this](int32 Index) { Query.Agent = Index == 0 ? FString() : Index <= int32(CliProviders().Num()) ? FString(CliProviders()[Index - 1].Id) : FString(HistoryAgent::Analysis); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				Choice(TEXT("Order"), { TEXT("Oldest first"), TEXT("Newest first") },
					[this] { return Query.bNewestFirst ? 1 : 0; }, [this](int32 Index) { Query.bNewestFirst = Index == 1; })
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(0, 0, 4, 0)
			[
				SNew(SSearchBox).HintText(HistViewText(TEXT("Search titles and messages"))).DelayChangeNotificationsWhileTyping(true)
				.OnTextChanged_Lambda([this](const FText& Text) { Query.Search = Text.ToString(); Refresh(); ScrollToNewest(); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(HistViewText(TEXT("Refresh"))).IsEnabled_Lambda([this] { return !Loading.IsValid(); })
				.OnClicked_Lambda([this] { Reload(); return FReply::Handled(); })
			];
	}

	void SHistoryView::Refresh()
	{
		List->ClearChildren();
		if (!Conversations.IsValid())
		{
			List->AddSlot()[HistViewHint(TEXT("Loading conversations\u2026"))];
			return;
		}
		if (Conversations->IsEmpty())
		{
			List->AddSlot()[HistViewHint(TEXT("No conversations found for this project yet. They are listed here once you have talked to an AI in the chat or the terminal."))];
			return;
		}
		const FDateTime NowUtc = FDateTime::UtcNow();
		const TArray<int32> Shown = FilterHistory(*Conversations, Query, NowUtc);
		if (Shown.IsEmpty())
		{
			List->AddSlot()[HistViewHint(TEXT("No conversation matches the search and the filters."))];
			return;
		}

		const FDateTime Now = HistoryLocalTime(NowUtc);
		const auto GroupOf = [this, &Now](int32 Index) { return HistoryDateGroup(HistoryLocalTime((*Conversations)[Index].StartedAt), Now); };
		const FString Older = TEXT("Older");
		const int32 NumOlder = Algo::CountIf(Shown, [&](int32 Index) { return GroupOf(Index) == Older; });
		// What was searched for must not hide in a closed group, and a page with nothing but a closed group looks empty.
		const bool bCanClose = Query.Search.TrimStartAndEnd().IsEmpty() && NumOlder < Shown.Num();
		FString LastGroup;
		for (const int32 Index : Shown)
		{
			const FString Group = GroupOf(Index);
			if (Group != LastGroup)
			{
				LastGroup = Group;
				TSharedRef<SWidget> Head = SNew(STextBlock).Text(HistViewText(Group)).ColorAndOpacity(FSlateColor::UseSubduedForeground());
				if (Group == Older && bCanClose)
				{
					Head = SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").ContentPadding(0.0f)
						.OnClicked_Lambda([this] { bOlderOpen = !bOlderOpen; Refresh(); return FReply::Handled(); })
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[HistViewArrow(bOlderOpen)]
							+ SHorizontalBox::Slot().AutoWidth()[SNew(STextBlock).Text(HistViewText(FString::Printf(TEXT("%s (%d)"), *Older, NumOlder))).ColorAndOpacity(FSlateColor::UseSubduedForeground())]
						];
				}
				List->AddSlot().HAlign(HAlign_Left).Padding(4, 10, 4, 4)[Head];
			}
			if (Group != Older || bOlderOpen || !bCanClose)
			{
				List->AddSlot().Padding(0, 0, 4, 6)[MakeCard(Index)];
			}
		}
	}

	TSharedRef<SWidget> SHistoryView::MakeCard(int32 Index)
	{
		const TSharedRef<SVerticalBox> Body = SNew(SVerticalBox);
		if (OpenCards.Contains(Index))
		{
			FillBody(Index, Body, HistViewPage);
		}
		return SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(HistViewColor(0x26, 0x27, 0x2D)).Padding(6.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[MakeCardHead(Index, Body)]
				+ SVerticalBox::Slot().AutoHeight()[Body]
			];
	}

	TSharedRef<SWidget> SHistoryView::MakeCardHead(int32 Index, TSharedRef<SVerticalBox> Body)
	{
		const FConversation& Conversation = (*Conversations)[Index];
		const FDateTime Now = HistoryLocalTime(FDateTime::UtcNow());
		const FDateTime When = HistoryLocalTime(Conversation.StartedAt);
		const FSlateColor Quiet = FSlateColor::UseSubduedForeground();

		const TSharedRef<SHorizontalBox> Head = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").ContentPadding(2.0f).ToolTipText(HistViewText(Conversation.Title))
				.OnClicked_Lambda([this, Index, Body]
				{
					Body->ClearChildren();
					if (OpenCards.Remove(Index) == 0)
					{
						OpenCards.Add(Index);
						FillBody(Index, Body, HistViewPage);
					}
					return FReply::Handled();
				})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
					[
						HistViewArrow(TAttribute<bool>::CreateLambda([this, Index] { return OpenCards.Contains(Index); }))
					]
					+ SHorizontalBox::Slot().FillWidth(1.0f)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock).Text(HistViewText(Conversation.Title)).TextStyle(&UiTextStyle("NormalText")).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 2, 0, 0)
						[
							SNew(SHorizontalBox)
							+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)[HistViewSmall(HistViewAgentName(Conversation.Agent), HistViewAgentColor(Conversation.Agent))]
							+ SHorizontalBox::Slot().FillWidth(1.0f)[HistViewSmall(HistoryMetaText(Conversation), Quiet)]
							+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0, 0, 0)
							[
								SNew(SBox).ToolTipText(HistViewText(HistoryTimeStamp(When, Now)))[HistViewSmall(HistoryRelativeTime(When, Now), Quiet)]
							]
						]
					]
				]
			];
		if (HistoryResumeArgs(*Conversations, Index).Num() > 0)
		{
			Head->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)
			[
				SNew(SButton).Text(HistViewText(TEXT("Resume")))
				.ToolTipText(HistViewText(FString::Printf(TEXT("Go on with this conversation in the Terminal tab, with %s."), *HistViewAgentName(Conversation.Agent))))
				.OnClicked_Lambda([this, Index] { Resume(Index); return FReply::Handled(); })
			];
		}
		return Head;
	}

	void SHistoryView::FillBody(int32 Index, TSharedRef<SVerticalBox> Body, int32 NumTurns)
	{
		Body->ClearChildren();
		const FConversation& Conversation = (*Conversations)[Index];
		const FCliProviderInfo* Provider = FindCliProvider(Conversation.Agent);
		const FDateTime Now = HistoryLocalTime(FDateTime::UtcNow());
		Body->AddSlot().AutoHeight().Padding(8, 4, 8, 4)[HistViewSmall(HistoryTimeStamp(HistoryLocalTime(Conversation.StartedAt), Now), FSlateColor::UseSubduedForeground())];

		const int32 First = FMath::Max(0, Conversation.Turns.Num() - NumTurns);
		if (First > 0)
		{
			Body->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(8, 4)
			[
				SNew(SButton).Text(HistViewText(FString::Printf(TEXT("Show earlier messages (%d more)"), First)))
				// Not now: it would destroy the button whose click this is.
				.OnClicked_Lambda([this, Index, Body, NumTurns]
				{
					RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda([this, Index, Body, NumTurns, Of = Conversations](double, float)
					{
						if (Of == Conversations && OpenCards.Contains(Index))
						{
							FillBody(Index, Body, NumTurns + HistViewPage);
						}
						return EActiveTimerReturnType::Stop;
					}));
					return FReply::Handled();
				})
			];
		}
		for (int32 Turn = First; Turn < Conversation.Turns.Num(); ++Turn)
		{
			const bool bAction = Conversation.Turns[Turn].Kind == EHistoryTurnKind::Action;
			Body->AddSlot().AutoHeight().Padding(8, bAction ? 1 : 4, 8, bAction ? 1 : 4)[HistViewColumn(bAction ? MakeAction(Conversation.Turns[Turn]) : MakeMessage(Index, Turn))];
		}
		if (Provider != nullptr && (Conversation.bMetaOnly || Conversation.Agent != HistoryAgent::Claude))
		{
			const FString Where = Conversation.bMetaOnly ? FString::Printf(TEXT("This session's content is stored by %s itself. "), *Provider->DisplayName)
				: FString::Printf(TEXT("%s keeps its replies in its own store. "), *Provider->DisplayName);
			Body->AddSlot().AutoHeight()[HistViewHint(Where + Provider->ResumeHint)];
		}
	}

	TSharedRef<SWidget> SHistoryView::MakeMessage(int32 Index, int32 TurnIndex)
	{
		const FConversation& Conversation = (*Conversations)[Index];
		const FHistoryTurn& Turn = Conversation.Turns[TurnIndex];
		const bool bYou = Turn.Kind == EHistoryTurnKind::You;
		FString Short;
		const bool bFolds = !bYou && ClampHistoryReply(Turn.Text, Short);

		const TSharedRef<SMultiLineEditableText> Text = SNew(SMultiLineEditableText).IsReadOnly(true).AutoWrapText(true)
			.TextStyle(&UiTextStyle("NormalText"))
			.Marshaller(FRichTextLayoutMarshaller::Create(TArray<TSharedRef<ITextDecorator>>(), RichStyle.Get()))
			.Text(HistViewText(HistoryRichText(bFolds ? Short : Turn.Text)))
			.ContextMenuExtender_Lambda([Of = Conversations, Index, TurnIndex](FMenuBuilder& Menu)
			{
				Menu.AddMenuEntry(HistViewText(TEXT("Copy message")), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([Of, Index, TurnIndex]
				{
					FPlatformApplicationMisc::ClipboardCopy(*(*Of)[Index].Turns[TurnIndex].Text);
				})));
				Menu.AddMenuEntry(HistViewText(TEXT("Copy conversation")), FText::GetEmpty(), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([Of, Index]
				{
					FPlatformApplicationMisc::ClipboardCopy(*HistoryConversationText((*Of)[Index]));
				})));
			});
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 2)
			[
				HistViewSmall(bYou ? FString(TEXT("You")) : HistViewAgentName(Conversation.Agent), bYou ? HistViewColor(0x4F, 0xC1, 0xB4) : HistViewAgentColor(Conversation.Agent))
			]
			+ SVerticalBox::Slot().AutoHeight()[Text];
		if (bFolds)
		{
			const TSharedRef<bool> bWhole = MakeShared<bool>(false);
			Box->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 4, 0, 0)
			[
				SNew(SButton).Text_Lambda([bWhole] { return HistViewText(*bWhole ? TEXT("Show less") : TEXT("Show more")); })
				.OnClicked_Lambda([bWhole, Text, Short, Of = Conversations, Index, TurnIndex]
				{
					*bWhole = !*bWhole;
					Text->SetText(HistViewText(HistoryRichText(*bWhole ? (*Of)[Index].Turns[TurnIndex].Text : Short)));
					return FReply::Handled();
				})
			];
		}
		return SNew(SBorder).BorderImage(FAppStyle::GetBrush(bYou ? "WhiteBrush" : "NoBorder")).BorderBackgroundColor(HistViewColor(0x1F, 0x2A, 0x28)).Padding(8.0f)[Box];
	}

	TSharedRef<SWidget> SHistoryView::MakeAction(const FHistoryTurn& Turn)
	{
		const FSlateFontInfo Mono = UiFont("Mono", 9);
		const TSharedRef<STextBlock> Line = SNew(STextBlock).Text(HistViewText(Turn.Text)).Font(Mono).OverflowPolicy(ETextOverflowPolicy::Ellipsis).ColorAndOpacity(FSlateColor::UseSubduedForeground());
		if (Turn.Detail.IsEmpty())
		{
			return SNew(SBox).Padding(FMargin(24, 0, 0, 0))[Line];
		}
		const TSharedRef<SBox> Detail = SNew(SBox);
		const TSharedRef<bool> bOpen = MakeShared<bool>(false);
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").ContentPadding(0.0f)
				.OnClicked_Lambda([bOpen, Detail, Mono, Text = Turn.Detail]
				{
					*bOpen = !*bOpen;
					Detail->SetContent(!*bOpen ? SNullWidget::NullWidget : StaticCastSharedRef<SWidget>(
						SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(HistViewColor(0x14, 0x15, 0x19)).Padding(8.0f)
						[
							SNew(SMultiLineEditableText).IsReadOnly(true).AutoWrapText(true).Font(Mono).Text(HistViewText(Text))
						]));
					return FReply::Handled();
				})
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)[HistViewArrow(TAttribute<bool>::CreateLambda([bOpen] { return *bOpen; }))]
					+ SHorizontalBox::Slot().FillWidth(1.0f)[Line]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(24, 2, 0, 4)[Detail];
	}

	void SHistoryView::Resume(int32 Index)
	{
		const FString Agent = (*Conversations)[Index].Agent;
		const TArray<FString> Args = HistoryResumeArgs(*Conversations, Index);
		FTerminalSession& Session = FTerminalSession::Get();
		if ((Session.State() == ETerminalState::Connected || Session.State() == ETerminalState::Starting)
			&& FMessageDialog::Open(EAppMsgType::YesNo, EAppReturnType::No,
				HistViewText(TEXT("A session is running in the Terminal tab. Stop it and resume this conversation?")), HistViewText(TEXT("AgenUnLink"))) != EAppReturnType::Yes)
		{
			return;
		}
		Session.Resume(Agent, Args);
		OnResumed.ExecuteIfBound();
	}
}
