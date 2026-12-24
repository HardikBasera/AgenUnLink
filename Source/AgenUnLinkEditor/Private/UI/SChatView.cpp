#include "UI/SChatView.h"

#include "AgenUnLinkPaths.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Chat/ChatAttachments.h"
#include "Chat/ChatMarkdown.h"
#include "Chat/ChatUndo.h"
#include "Cli/CliProviders.h"
#include "ContentBrowserModule.h"
#include "DesktopPlatformModule.h"
#include "DragAndDrop/ActorDragDropOp.h"
#include "DragAndDrop/AssetDragDropOp.h"
#include "DragAndDrop/CompositeDragDropOp.h"
#include "Editor.h"
#include "Engine/Selection.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Text/RichTextLayoutMarshaller.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "IContentBrowserSingleton.h"
#include "IDesktopPlatform.h"
#include "Input/DragAndDrop.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Ops/ObjectResolver.h"
#include "Ops/OpsCommon.h"
#include "Selection.h"
#include "SourceCodeNavigation.h"
#include "Setup/SetupState.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyle.h"
#include "UI/SSetupView.h"
#include "UI/UiFont.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Input/SSlider.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/SMultiLineEditableText.h"
#include "Widgets/Text/STextBlock.h"

namespace AgenUnLink
{
	/** The colours of one AI. Every text has a contrast of at least 4.5 on what it sits on. */
	struct FChatLook
	{
		FLinearColor Text, Mute, Warn, Bad, Accent, Solid, OnSolid, ChipText;
		FSlateRoundedBoxBrush Back, Card, Ask, Bubble, CodeBack, Chip, Menu, Box;
		FButtonStyle Buttons[4];   // normal, primary, quiet, chip
		FEditableTextBoxStyle Input;
		TSharedRef<FSlateStyleSet> Rich;

		static FLinearColor Hex(uint32 Rgb) { return FLinearColor(FColor((Rgb >> 16) & 0xFF, (Rgb >> 8) & 0xFF, Rgb & 0xFF)); }

		struct FColors
		{
			uint32 Back, Raise, Hover, Line, Text, Mute, Warn, Bad, Accent, Bubble, Code, Pop, Card, Ask, Solid, OnSolid, Chip, ChipText;
		};

		explicit FChatLook(const FColors& C)
			: Text(Hex(C.Text)), Mute(Hex(C.Mute)), Warn(Hex(C.Warn)), Bad(Hex(C.Bad)), Accent(Hex(C.Accent)), Solid(Hex(C.Solid)), OnSolid(Hex(C.OnSolid)), ChipText(Hex(C.ChipText))
			, Back(Hex(C.Back), 0.0f), Card(Hex(C.Card), 8.0f, Hex(C.Line), 1.0f), Ask(Hex(C.Ask), 8.0f, Hex(C.Accent), 1.0f), Bubble(Hex(C.Bubble), 10.0f)
			, CodeBack(Hex(C.Code), 6.0f), Chip(Hex(C.Chip), 5.0f), Menu(Hex(C.Pop), 0.0f), Box(Hex(C.Raise), 10.0f, Hex(C.Line), 1.0f)
			, Rich(MakeShared<FSlateStyleSet>("AgenUnLinkChatStyle"))
		{
			const auto Make = [this](int32 Index, const FLinearColor& Normal, const FLinearColor& Hovered, const FLinearColor& Line, const FLinearColor& Front)
			{
				const FSlateRoundedBoxBrush Off(FLinearColor(Normal.R, Normal.G, Normal.B, Normal.A * 0.4f), 6.0f, Line, 1.0f);
				Buttons[Index] = FButtonStyle(FAppStyle::GetWidgetStyle<FButtonStyle>("Button"))
					.SetNormal(FSlateRoundedBoxBrush(Normal, 6.0f, Line, 1.0f)).SetHovered(FSlateRoundedBoxBrush(Hovered, 6.0f, Line, 1.0f)).SetPressed(FSlateRoundedBoxBrush(Hovered, 6.0f, Line, 1.0f)).SetDisabled(Off)
					.SetNormalForeground(Front).SetHoveredForeground(Front).SetPressedForeground(Front).SetDisabledForeground(FLinearColor(Front.R, Front.G, Front.B, 0.4f))
					.SetNormalPadding(FMargin(10, 4)).SetPressedPadding(FMargin(10, 4));
			};
			Make(0, Hex(C.Raise), Hex(C.Hover), Hex(C.Line), Text);
			Make(1, Solid, Solid * 1.15f, Solid, OnSolid);
			Make(2, FLinearColor::Transparent, Hex(C.Raise), FLinearColor::Transparent, Mute);
			Make(3, Hex(C.Chip), Hex(C.Hover), Hex(C.Chip), ChipText);
			const FSlateNoResource None;
			Input = FEditableTextBoxStyle(FAppStyle::GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox"))
				.SetBackgroundImageNormal(None).SetBackgroundImageHovered(None).SetBackgroundImageFocused(None).SetBackgroundImageReadOnly(None).SetForegroundColor(Text).SetFocusedForegroundColor(Text).SetTextStyle(Font("Regular", 10));
			const auto Face = [this](FName Name, const ANSICHAR* Typeface, const FLinearColor& Color) { Rich->Set(Name, Font(Typeface, 10).SetColorAndOpacity(Color)); };
			Face("b", "Bold", Text);
			Face("i", "Italic", Text);
			Face("bi", "BoldItalic", Text);
			Face("code", "Mono", Accent);
		}

		static FTextBlockStyle Font(const ANSICHAR* Typeface, int32 Size)
		{
			return FTextBlockStyle(FAppStyle::GetWidgetStyle<FTextBlockStyle>("NormalText")).SetFont(UiFont(Typeface, Size));
		}

		static const FChatLook& Of(const FString& AiId)
		{
			// Warm clay, green, and blue with violet.
			static const FChatLook Claude({ 0x2b2826, 0x3b3734, 0x4a4541, 0x574f49, 0xebe6e1, 0xb5aca4, 0xf2b75c, 0xf2897c, 0xe8916d, 0x4d3b32, 0x201d1b, 0x33302d, 0x35312e, 0x3a2c25, 0xdd7e5d, 0x23130c, 0x503b30, 0xf8dccd });
			static const FChatLook Codex({ 0x232826, 0x333b38, 0x404a46, 0x4a5651, 0xe3eae7, 0xa4b1ac, 0xf0a35e, 0xf08a7a, 0x46c9a2, 0x2b483e, 0x191d1b, 0x2a312e, 0x2c3330, 0x23382f, 0x3fbf99, 0x0a1f18, 0x26493d, 0xc6f2e2 });
			static const FChatLook Gemini({ 0x25272f, 0x353945, 0x424757, 0x4f5569, 0xe5e8f0, 0xa9afc0, 0xf0a35e, 0xf28b82, 0x8ab4f8, 0x35436d, 0x1a1c23, 0x2b2e39, 0x2e313c, 0x2a3148, 0x8ab4f8, 0x0e1a31, 0x403b70, 0xe0dbff });
			return AiId == TEXT("codex") ? Codex : AiId == TEXT("antigravity") ? Gemini : Claude;
		}
	};

	namespace
	{
		struct FChatMode
		{
			const TCHAR* Id;
			const TCHAR* Name;
			const TCHAR* Hint;
		};
		const FChatMode ChatViewModes[] = {
			{ TEXT("ask"), TEXT("Ask for approval"), TEXT("Asks before editing files, deleting Actors or running commands") },
			{ TEXT("auto"), TEXT("Approve for me"), TEXT("Only asks when an action looks risky") },
			{ TEXT("full"), TEXT("Full access"), TEXT("Never asks. Can change any file on your computer") },
		};

		const FChatMode& ChatViewMode(const FString& Id)
		{
			return Id == TEXT("full") ? ChatViewModes[2] : Id == TEXT("auto") ? ChatViewModes[1] : ChatViewModes[0];
		}

		FText ChatViewText(const FString& Text)
		{
			return FText::FromString(Text);
		}

		TSharedRef<STextBlock> ChatViewLabel(const FString& Text, const FLinearColor& Color, int32 Size = 10, const ANSICHAR* Typeface = "Regular", bool bWrap = true)
		{
			return SNew(STextBlock).Text(ChatViewText(Text)).Font(UiFont(Typeface, Size)).ColorAndOpacity(Color).AutoWrapText(bWrap);
		}

		void ChatViewAdd(SVerticalBox& To, TSharedRef<SWidget> Widget, float Top = 4.0f)
		{
			To.AddSlot().AutoHeight().Padding(0, Top, 0, 0)[Widget];
		}

		TSharedRef<SWidget> ChatViewRow(const TArray<TSharedRef<SWidget>>& Widgets, float Top = 0.0f)
		{
			const TSharedRef<SWrapBox> Row = SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6, 6));
			for (const TSharedRef<SWidget>& Widget : Widgets)
			{
				Row->AddSlot().VAlign(VAlign_Center)[Widget];
			}
			return SNew(SBox).Padding(0, Top, 0, 0)[Row];
		}

		AActor* ChatViewActor(const FString& Id)
		{
			UWorld* World = EditorWorld();
			if (World != nullptr && !Id.IsEmpty())
			{
				for (TActorIterator<AActor> It(World); It; ++It)
				{
					if (ActorId(**It) == Id)
					{
						return *It;
					}
				}
			}
			return nullptr;
		}

		/** Problems that leave the conversation readable: they are shown above the message box. */
		bool ChatViewIsInline(const FString& Phase)
		{
			return Phase == TEXT("error") || Phase == TEXT("offline") || Phase == TEXT("starting") || Phase == TEXT("paused");
		}

		void ChatViewOpenFile(const FString& Path)
		{
			const FString Extension = FPaths::GetExtension(Path).ToLower();
			if (Extension == TEXT("cpp") || Extension == TEXT("h") || Extension == TEXT("inl"))
			{
				FSourceCodeNavigation::OpenSourceFile(Path);
			}
			else
			{
				FPlatformProcess::ExploreFolder(*Path);
			}
		}
	}

	FString SChatView::EffortName(const FString& Id)
	{
		return Id == TEXT("xhigh") ? FString(TEXT("Extra high")) : Id.IsEmpty() ? Id : Id.Left(1).ToUpper() + Id.RightChop(1);
	}

	FString SChatView::ShortName(const FString& Label)
	{
		const int32 At = Label.Find(TEXT(" ("));
		return At > 0 ? Label.Left(At) : Label;
	}

	void SChatView::Construct(const FArguments& InArgs)
	{
		Session = InArgs._Session != nullptr ? InArgs._Session : &FChatSession::Get();
		Update = InArgs._Update != nullptr ? InArgs._Update : InArgs._Session == nullptr ? &FChatUpdate::Get() : nullptr;
		OnOpenSetup = InArgs._OnOpenSetup;
		bAutoStart = InArgs._bAutoStart;
		ChildSlot
		[
			SNew(SOverlay)
			+ SOverlay::Slot()[SAssignNew(Root, SBorder).Padding(0)]
			+ SOverlay::Slot()
			[
				SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.7f)).HAlign(HAlign_Center).VAlign(VAlign_Center)
				.Visibility_Lambda([this] { return bDropping ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				[
					SNew(STextBlock).Text(INVTEXT("Drop to add to your message")).Font(UiFont("Bold", 13)).ColorAndOpacity(FLinearColor::White)
				]
			]
		];
		Build();
		ResetHandle = Session->OnReset.AddLambda([this] { RebuildThread(); Refresh(); });
		ItemHandle = Session->OnItem.AddLambda([this](const FChatItem& Item, bool bNew) { ItemChanged(Item, bNew); });
		ChangedHandle = Session->OnChanged.AddLambda([this] { Refresh(); });
		FChatAttachments(ProjectRoot(), ProjectDataDir()).DeleteOlderThan(FTimespan::FromDays(30));

		// Both run only while the page is on the screen.
		RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float)
		{
			if (bAutoStart)
			{
				Session->EnsureStarted();
			}
			return bAutoStart ? EActiveTimerReturnType::Stop : EActiveTimerReturnType::Continue;
		}));
		RegisterActiveTimer(0.5f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float)
		{
			DrawUpdate();
			StartWhenInstalled();
			// Whether the latest reply can still be undone depends on what the user does in the editor.
			const FString Now = FChatUndo::Get().WhyNot();
			if (Now != UndoState)
			{
				UndoState = Now;
				for (const FChatItem& Item : Session->Model().Items)
				{
					if (Item.Kind() == TEXT("changes") && FChatUndo::Get().Offers(Item.Str(TEXT("turn"))))
					{
						Place(Item);
					}
				}
			}
			return EActiveTimerReturnType::Continue;
		}));
	}

	SChatView::~SChatView()
	{
		Session->OnReset.Remove(ResetHandle);
		Session->OnItem.Remove(ItemHandle);
		Session->OnChanged.Remove(ChangedHandle);
	}

	void SChatView::StartWhenInstalled()
	{
		if (!bAutoStart || Session->Issues().IsEmpty() || Session->Model().Phase != TEXT("offline"))
		{
			bWasMissing = false;
			return;
		}
		FSetupState::Get().Watch(SSetupView::PathOverrides());
		const FSetupSnapshot Seen = FSetupState::Get().Snapshot();
		if (Seen.Round > 0 && !Seen.IsReady())
		{
			bWasMissing = true;
		}
		else if (bWasMissing && Seen.IsReady())
		{
			bWasMissing = false;
			Session->Retry();
		}
	}

	void SChatView::FocusInput()
	{
		if (Input.IsValid())
		{
			FSlateApplication::Get().SetKeyboardFocus(Input, EFocusCause::SetDirectly);
		}
	}

	// ---- small parts ----

	TSharedRef<SWidget> SChatView::Button(const FString& Text, TFunction<void()> Click, int32 Kind, TAttribute<bool> Enabled, const FString& Tip) const
	{
		return SNew(SButton).ButtonStyle(&Look->Buttons[Kind]).IsEnabled(Enabled).ToolTipText(ChatViewText(Tip))
			.OnClicked_Lambda([Click] { Click(); return FReply::Handled(); })
			[
				SNew(STextBlock).Text(ChatViewText(Text)).Font(UiFont(Kind == 1 ? "Bold" : "Regular", 10)).ColorAndOpacity(FSlateColor::UseForeground())
			];
	}

	TSharedRef<SWidget> SChatView::Option(const FString& Name, const FString& Hint, bool bOn, TFunction<void()> Pick, bool bEnabled) const
	{
		const TSharedRef<SVerticalBox> Lines = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[ChatViewLabel(Name, Look->Text, 10, bOn ? "Bold" : "Regular")];
		if (!Hint.IsEmpty())
		{
			ChatViewAdd(*Lines, ChatViewLabel(Hint, Look->Mute, 9), 1);
		}
		return SNew(SButton).ButtonStyle(&Look->Buttons[2]).IsEnabled(bEnabled).HAlign(HAlign_Fill)
			.OnClicked_Lambda([Pick] { Pick(); return FReply::Handled(); })
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f)[Lines]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)
				[
					SNew(SImage).Image(FAppStyle::GetBrush("Icons.Check")).ColorAndOpacity(Look->Accent).Visibility(bOn ? EVisibility::Visible : EVisibility::Hidden)
				]
			];
	}

	TSharedRef<SWidget> SChatView::Selectable(const FString& Text, bool bRich, int32 Size) const
	{
		const FTextBlockStyle Style = FChatLook::Font(bRich ? Size > 0 ? "Bold" : "Regular" : "Mono", Size > 0 ? Size : bRich ? 10 : 9).SetColorAndOpacity(Look->Text);
		return SNew(SMultiLineEditableText).IsReadOnly(true).AutoWrapText(true).AllowContextMenu(true).TextStyle(&Style).Text(ChatViewText(Text))
			.Marshaller(bRich ? TSharedPtr<ITextLayoutMarshaller>(FRichTextLayoutMarshaller::Create(TArray<TSharedRef<ITextDecorator>>(), &*Look->Rich)) : TSharedPtr<ITextLayoutMarshaller>());
	}

	void SChatView::Command(const TCHAR* Type, TFunctionRef<void(FJsonObject&)> Fill) const
	{
		const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetStringField(TEXT("t"), Type);
		Fill(*Out);
		Session->Send(Out);
	}

	// ---- the page ----

	void SChatView::Build()
	{
		LookOf = Session->AiId();
		Look = &FChatLook::Of(LookOf);
		ProblemShown.Reset();
		NewerShown.Reset();
		Root->SetBorderImage(&Look->Back);
		Root->SetContent(SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(12, 6)[MakeHead()]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SAssignNew(Scroll, SScrollBox)
				+ SScrollBox::Slot().HAlign(HAlign_Center).Padding(14, 8)
				[
					// Not wider than text is easy to read.
					SNew(SBox).WidthOverride_Lambda([this] { return FOptionalSize(FMath::Clamp(float(Scroll->GetTickSpaceGeometry().GetLocalSize().X) - 40.0f, 160.0f, 700.0f)); })[SAssignNew(Column, SVerticalBox)]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(14, 4)[SAssignNew(Problem, SBox).MaxDesiredWidth(700.0f)]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(14, 0)[SAssignNew(Newer, SBox).MaxDesiredWidth(700.0f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(12, 4, 12, 10)[MakeComposer()]);
		RebuildThread();
		Refresh();
	}

	TSharedRef<SWidget> SChatView::MakeHead()
	{
		const auto Account = [this] { return Session->Model().Email; };
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Font(UiFont("Bold", 10)).ColorAndOpacity(Look->Text).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
				.Text_Lambda([this] { return ChatViewText(Session->Model().Title.IsEmpty() ? FString(TEXT("New chat")) : Session->Model().Title); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)
			[
				SNew(SButton).ButtonStyle(&Look->Buttons[2]).ToolTipText(INVTEXT("A newer version of this AI is out. Click to see it."))
				.Visibility_Lambda([this] { return Update != nullptr && Update->HasLabel() ? EVisibility::Visible : EVisibility::Collapsed; })
				.OnClicked_Lambda([this] { Update->Ask(); DrawUpdate(); return FReply::Handled(); })
				[SNew(STextBlock).Text(INVTEXT("Update available")).ColorAndOpacity(Look->Warn)]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)
			[
				SNew(STextBlock).Font(UiFont("Regular", 9))
				.ColorAndOpacity_Lambda([this] { return FSlateColor(Session->Model().Editor == TEXT("missing") ? Look->Bad : Look->Mute); })
				.Text_Lambda([this] { const FString& How = Session->Model().Editor; return ChatViewText(How == TEXT("missing") ? TEXT("Not connected to Unreal") : How == TEXT("ok") ? TEXT("Connected to Unreal") : TEXT("")); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)
			[
				SNew(SComboButton).ButtonStyle(&Look->Buttons[0]).ForegroundColor(Look->Text).MenuPlacement(MenuPlacement_BelowRightAnchor)
				.ToolTipText_Lambda([Account] { return ChatViewText(Account().IsEmpty() ? FString(TEXT("Account")) : TEXT("Signed in as ") + Account()); })
				.IsEnabled_Lambda([this] { return Session->Model().Phase == TEXT("ready") || Session->Model().IsBusy(); })
				.OnGetMenuContent(this, &SChatView::MenuAccount)
				.ButtonContent()[SNew(STextBlock).Text(INVTEXT("Account"))]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0, 0, 0)
			[
				Button(TEXT("New chat"), [this] { Session->Send(TEXT("newChat")); FocusInput(); }, 0,
					TAttribute<bool>::CreateLambda([this] { return Session->Model().Phase == TEXT("ready") || Session->Model().IsBusy(); }))
			];
	}

	void SChatView::Refresh()
	{
		if (LookOf != Session->AiId())
		{
			Build();
			return;
		}
		const FChatModel& Chat = Session->Model();
		const bool bTalking = Chat.Phase == TEXT("ready") || Chat.IsBusy();
		const bool bCoversAll = !bTalking && (Chat.Items.IsEmpty() || !ChatViewIsInline(Chat.Phase));
		Scroll->SetVisibility(bCoversAll ? EVisibility::Collapsed : EVisibility::Visible);
		Problem->SetVisibility(bTalking ? EVisibility::Collapsed : EVisibility::Visible);
		if (bTalking)
		{
			ProblemShown.Reset();
			Problem->SetContent(SNullWidget::NullWidget);
		}
		else
		{
			DrawProblem();
		}
		if (Input.IsValid() && !Input->GetText().ToString().Equals(Session->Draft, ESearchCase::CaseSensitive))
		{
			Input->SetText(ChatViewText(Session->Draft));
		}
		RefreshAttachments();
		DrawUpdate();
	}

	void SChatView::DrawUpdate()
	{
		using EShow = FChatUpdate::EShow;
		const FChatUpdate::FShown Now = Update != nullptr ? Update->Shown() : FChatUpdate::FShown();
		const FString State = FString::FromInt(int32(Now.What)) + Now.Text;
		if (State == NewerShown)
		{
			return;
		}
		NewerShown = State;
		if (Now.What == EShow::Nothing)
		{
			Newer->SetContent(SNullWidget::NullWidget);
			return;
		}
		TArray<TSharedRef<SWidget>> Buttons;
		if (Now.What == EShow::Offer)
		{
			Buttons.Add(Button(TEXT("Update"), [this] { Update->Begin(); DrawUpdate(); }, 1));
		}
		if (Now.What == EShow::Command)
		{
			Buttons.Add(Button(TEXT("Copy"), [Command = Now.Command] { FPlatformApplicationMisc::ClipboardCopy(*Command); }, 1));
		}
		if (Now.What == EShow::Offer || Now.What == EShow::Command)
		{
			Buttons.Add(Button(TEXT("Not now"), [this] { Update->NotNow(); DrawUpdate(); }));
		}
		if (Now.What == EShow::Result)
		{
			Buttons.Add(Button(TEXT("OK"), [this] { Update->Close(); DrawUpdate(); }));
		}
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		ChatViewAdd(*Box, ChatViewLabel(Now.Text, Look->Text), 0);
		if (!Buttons.IsEmpty())
		{
			ChatViewAdd(*Box, ChatViewRow(Buttons), 8);
		}
		Newer->SetContent(SNew(SBorder).BorderImage(&Look->Card).Padding(12)[Box]);
	}

	void SChatView::DrawProblem()
	{
		const FChatModel& Chat = Session->Model();
		const FString State = FString::Join(TArray<FString>{ Chat.Phase, Chat.Error, Chat.LoginUrl, FString::FromInt(Session->Issues().Num()), Update != nullptr && Update->IsBusy() ? TEXT("updating") : TEXT("") }, TEXT("|"));
		if (State == ProblemShown)
		{
			return;   // drawing it again would wipe a half-typed code
		}
		ProblemShown = State;
		const FString Ai = Session->AiName();
		const bool bClaude = Session->AiId() == TEXT("claude");
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		const auto OtherAi = [this]
		{
			return SNew(SComboButton).ButtonStyle(&Look->Buttons[2]).ForegroundColor(Look->Mute).ButtonContent()[SNew(STextBlock).Text(INVTEXT("Use a different AI"))]
				.OnGetMenuContent_Lambda([this]
				{
					const TSharedRef<SVerticalBox> Menu = SNew(SVerticalBox);
					for (const FCliProviderInfo& Provider : CliProviders())
					{
						ChatViewAdd(*Menu, Option(ChatAiName(Provider.Id), FString(), Provider.Id == Session->AiId(), [this, Id = Provider.Id] { FSlateApplication::Get().DismissAllMenus(); Session->SwitchAi(Id); }), 0);
					}
					return SNew(SBorder).BorderImage(&Look->Menu).Padding(6)[Menu];
				});
		};

		if (Chat.Phase == TEXT("starting"))
		{
			ChatViewAdd(*Box, ChatViewLabel(TEXT("Connecting to ") + Ai, Look->Mute));
		}
		else if (Chat.Phase == TEXT("paused"))
		{
			ChatViewAdd(*Box, ChatViewLabel(Ai + TEXT(" is paused for an update."), Look->Text));
			if (Update == nullptr || !Update->IsBusy())   // else it comes back by itself
			{
				ChatViewAdd(*Box, ChatViewRow({ Button(TEXT("Start the chat again"), [this] { Session->Retry(); }, 1) }), 8);
			}
		}
		else if (Chat.Phase == TEXT("signingIn"))
		{
			ChatViewAdd(*Box, ChatViewLabel(TEXT("Finish signing in"), Look->Text, 15, "Bold"));
			ChatViewAdd(*Box, ChatViewLabel(FString(TEXT("Your browser should be open. Sign in there, then come back.")) + (bClaude ? TEXT(" If it picks the wrong account, sign out at claude.ai first.") : TEXT("")), Look->Mute), 6);
			if (!Chat.LoginUrl.IsEmpty())
			{
				const FString Url = Chat.LoginUrl;
				ChatViewAdd(*Box, ChatViewLabel(bClaude ? TEXT("Browser didn't open, or it gave you a code?") : TEXT("Browser didn't open?"), Look->Text), 12);
				ChatViewAdd(*Box, ChatViewRow({
					Button(TEXT("Open the page"), [Url] { if (Url.StartsWith(TEXT("https://"))) { FPlatformProcess::LaunchURL(*Url, nullptr, nullptr); } }),
					Button(TEXT("Copy link"), [Url] { FPlatformApplicationMisc::ClipboardCopy(*Url); }) }), 6);
				if (bClaude)
				{
					Code = MakeShared<FString>();
					ChatViewAdd(*Box, ChatViewRow({
						SNew(SBox).WidthOverride(240.0f)[SNew(SEditableTextBox).IsPassword(true).HintText(INVTEXT("Code from the browser")).OnTextChanged_Lambda([Code = Code](const FText& Text) { *Code = Text.ToString().TrimStartAndEnd(); })],
						Button(TEXT("Use code"), [this, Code = Code] { if (!Code->IsEmpty()) { Command(TEXT("signInCode"), [&Code](FJsonObject& Out) { Out.SetStringField(TEXT("code"), *Code); }); } }) }), 6);
				}
			}
			ChatViewAdd(*Box, ChatViewRow({ Button(TEXT("Cancel"), [this] { Session->Send(TEXT("cancelSignIn")); }, 2) }), 10);
		}
		else if (Chat.Phase == TEXT("signedOut"))
		{
			const auto SignIn = [this](const FString& Email, bool bConsole)
			{
				Command(TEXT("signIn"), [&](FJsonObject& Out) { Out.SetStringField(TEXT("email"), Email); Out.SetBoolField(TEXT("console"), bConsole); });
			};
			ChatViewAdd(*Box, ChatViewLabel(TEXT("Sign in to ") + Ai, Look->Text, 15, "Bold"));
			ChatViewAdd(*Box, ChatViewLabel(TEXT("Your browser will open. AgenUnLink never sees your password."), Look->Mute), 6);
			if (!Chat.Error.IsEmpty())
			{
				ChatViewAdd(*Box, ChatViewLabel(Chat.Error, Look->Bad), 8);
			}
			// Only Claude's sign-in can be told which account.
			const FString Last = bClaude ? Session->Prefs().LastEmail : FString();
			if (Last.IsEmpty())
			{
				ChatViewAdd(*Box, ChatViewRow({ Button(TEXT("Sign in"), [SignIn] { SignIn(FString(), false); }, 1) }), 12);
			}
			else
			{
				ChatViewAdd(*Box, ChatViewRow({ Button(TEXT("Sign in as ") + Last, [SignIn, Last] { SignIn(Last, false); }, 1), Button(TEXT("Use a different account"), [SignIn] { SignIn(FString(), false); }) }), 12);
			}
			if (bClaude)
			{
				ChatViewAdd(*Box, ChatViewRow({ Button(TEXT("Use an API account instead"), [SignIn] { SignIn(FString(), true); }, 2) }), 6);
			}
			ChatViewAdd(*Box, ChatViewRow({ OtherAi() }), 6);
		}
		else
		{
			ChatViewAdd(*Box, ChatViewLabel(Chat.Error.IsEmpty() ? FString(TEXT("The chat isn't running.")) : Chat.Error, Look->Text));
			TArray<TSharedRef<SWidget>> Buttons;
			if (!Session->Issues().IsEmpty())
			{
				Buttons.Add(Button(TEXT("See what is needed"), [this] { OnOpenSetup.ExecuteIfBound(); }, 1));
			}
			Buttons.Add(Button(Chat.Error.IsEmpty() ? TEXT("Start") : TEXT("Restart"), [this] { Session->Retry(); }, Buttons.IsEmpty() ? 1 : 0));
			Buttons.Add(OtherAi());
			ChatViewAdd(*Box, ChatViewRow(Buttons), 8);
		}
		Problem->SetContent(SNew(SBorder).BorderImage(&Look->Card).Padding(14)[Box]);
	}

	// ---- the conversation ----

	void SChatView::RebuildThread()
	{
		Column->ClearChildren();
		Rows.Reset();
		Steps.Reset();
		OpenSteps.Reset();
		LateItem.Reset();
		if (Session->Model().Items.IsEmpty())
		{
			Column->AddSlot().AutoHeight()[DrawEmpty()];
			return;
		}
		for (const FChatItem& Item : Session->Model().Items)
		{
			Place(Item);
			if (Item.Kind() == TEXT("turn"))
			{
				FinishSteps();
			}
		}
		ScrollToEnd();
	}

	void SChatView::ItemChanged(const FChatItem& Item, bool bNew)
	{
		if (bNew && Session->Model().Items.Num() == 1)
		{
			RebuildThread();   // in place of the suggestions
			return;
		}
		// A long reply is laid out again for every few words that arrive, so the longer it is, the less often.
		if (!bNew && Item.Kind() == TEXT("text") && Item.Str(TEXT("text")).Len() > 3000 && Session->Model().IsBusy())
		{
			if (LateItem.IsEmpty())
			{
				RegisterActiveTimer(0.25f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float)
				{
					const FString Id = MoveTemp(LateItem);
					LateItem.Reset();
					if (const FChatItem* Late = Session->Model().Items.FindByPredicate([&Id](const FChatItem& One) { return One.Id() == Id; }))
					{
						const bool bAtEnd = Scroll->GetViewOffsetFraction() + Scroll->GetViewFraction() > 0.98f;
						Place(*Late);
						if (bAtEnd)
						{
							ScrollToEnd();
						}
					}
					return EActiveTimerReturnType::Stop;
				}));
			}
			LateItem = Item.Id();
			return;
		}
		// Whoever scrolled up to read is left there.
		const bool bAtEnd = Item.Kind() == TEXT("user") || Scroll->GetScrollOffset() >= Scroll->GetScrollOffsetOfEnd() - 40.0f;
		Place(Item);
		if (Item.Kind() == TEXT("turn"))
		{
			FinishSteps();
		}
		if (bAtEnd)
		{
			ScrollToEnd();
		}
	}

	void SChatView::ScrollToEnd()
	{
		// The height of new text is known only after it has been drawn and wrapped.
		RegisterActiveTimer(0.0f, FWidgetActiveTimerDelegate::CreateLambda([this, Frames = 0](double, float) mutable
		{
			Scroll->ScrollToEnd();
			return ++Frames < 4 ? EActiveTimerReturnType::Continue : EActiveTimerReturnType::Stop;
		}));
	}

	void SChatView::FinishSteps()
	{
		for (const TSharedRef<FSteps>& Group : Steps)
		{
			Group->bDone = true;
			Group->bOpen = bDetails || OpenedSteps.Contains(Group->Id);
		}
	}

	void SChatView::Place(const FChatItem& Item)
	{
		TSharedPtr<SBox>& Row = Rows.FindOrAdd(Item.Id());
		if (!Row.IsValid())
		{
			Row = SNew(SBox);
			if (Item.Kind() == TEXT("step"))
			{
				if (!OpenSteps.IsValid())
				{
					const TSharedRef<FSteps> Group = MakeShared<FSteps>();
					Group->Id = Item.Id();
					Steps.Add(Group);
					OpenSteps = Group;
					Column->AddSlot().AutoHeight().Padding(0, 8, 0, 0)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
						[
							SNew(SButton).ButtonStyle(&Look->Buttons[2])
							.OnClicked_Lambda([this, Group]
							{
								Group->bOpen = !Group->bOpen;
								if (Group->bOpen) { OpenedSteps.Add(Group->Id); } else { OpenedSteps.Remove(Group->Id); }
								return FReply::Handled();
							})
							[
								SNew(SHorizontalBox)
								+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)
								[
									SNew(SImage).ColorAndOpacity(Look->Mute).Image_Lambda([Group] { return FAppStyle::GetBrush(Group->bOpen ? "TreeArrow_Expanded" : "TreeArrow_Collapsed"); })
								]
								+ SHorizontalBox::Slot().AutoWidth()
								[
									SNew(STextBlock).ColorAndOpacity(Look->Mute)
									.Text_Lambda([Group] { return ChatViewText(!Group->bDone ? FString(TEXT("Working")) : Group->Count == 1 ? FString(TEXT("1 step")) : FString::Printf(TEXT("%d steps"), Group->Count)); })
								]
							]
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(22, 2, 0, 0)
						[
							SAssignNew(Group->List, SVerticalBox).Visibility_Lambda([Group] { return Group->bOpen ? EVisibility::Visible : EVisibility::Collapsed; })
						]
					];
				}
				++OpenSteps->Count;
				OpenSteps->List->AddSlot().AutoHeight().Padding(0, 2)[Row.ToSharedRef()];
			}
			else
			{
				if (OpenSteps.IsValid() && Item.Kind() == TEXT("text"))
				{
					OpenSteps->bDone = true;   // the AI has gone on talking
				}
				OpenSteps.Reset();
				Column->AddSlot().AutoHeight().Padding(0, 10, 0, 0)[Row.ToSharedRef()];
			}
		}
		Row->SetContent(Draw(Item));
	}

	TSharedRef<SWidget> SChatView::Draw(const FChatItem& Item)
	{
		const FString Kind = Item.Kind();
		if (Kind == TEXT("user")) { return DrawUser(Item); }
		if (Kind == TEXT("text")) { return DrawText(Item); }
		if (Kind == TEXT("step")) { return DrawStep(Item); }
		if (Kind == TEXT("ask")) { return DrawAsk(Item); }
		if (Kind == TEXT("question")) { return DrawQuestion(Item); }
		if (Kind == TEXT("changes")) { return DrawChanges(Item); }
		if (Kind == TEXT("turn") && Item.Str(TEXT("status")) != TEXT("ok"))
		{
			return ChatViewLabel(Item.Str(TEXT("message")), Item.Str(TEXT("status")) == TEXT("error") ? Look->Bad : Look->Mute);
		}
		return SNullWidget::NullWidget;
	}

	TSharedRef<SWidget> SChatView::DrawEmpty()
	{
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		ChatViewAdd(*Box, ChatViewLabel(TEXT("What do you want to make?"), Look->Text, 16, "Bold"), 24);
		ChatViewAdd(*Box, ChatViewLabel(TEXT("Describe it in your own words. ") + Session->AiName() + TEXT(" can see your open level."), Look->Mute), 6);
		for (const TCHAR* Idea : { TEXT("Build a cannon that knocks over a tower of blocks"), TEXT("Explain what's in this level"), TEXT("Fix the errors in my Output Log"), TEXT("Find what's slowing my game down") })
		{
			ChatViewAdd(*Box, SNew(SBox).HAlign(HAlign_Left)[Button(Idea, [this, Idea] { Session->Draft = Idea; Refresh(); FocusInput(); })], 8);
		}
		return Box;
	}

	TSharedRef<SWidget> SChatView::DrawUser(const FChatItem& Item)
	{
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		if (!Item.Str(TEXT("text")).IsEmpty())
		{
			// As written: rich text marks of the user mean nothing.
			const FTextBlockStyle Style = FChatLook::Font("Regular", 10).SetColorAndOpacity(Look->Text);
			Box->AddSlot().AutoHeight()[SNew(SMultiLineEditableText).IsReadOnly(true).AutoWrapText(true).TextStyle(&Style).Text(ChatViewText(Item.Str(TEXT("text"))))];
		}
		TArray<TSharedRef<SWidget>> Names;
		for (const FObject& One : Item.List(TEXT("attachments")))
		{
			Names.Add(SNew(SBorder).BorderImage(&Look->Chip).Padding(FMargin(8, 3))[ChatViewLabel(FChatItem{ One }.Str(TEXT("name")), Look->ChipText, 9)]);
		}
		if (!Names.IsEmpty())
		{
			ChatViewAdd(*Box, ChatViewRow(Names), 6);
		}
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(0.15f)[SNullWidget::NullWidget]
			+ SHorizontalBox::Slot().FillWidth(0.85f)[SNew(SBorder).BorderImage(&Look->Bubble).Padding(FMargin(12, 8))[Box]];
	}

	TSharedRef<SWidget> SChatView::DrawText(const FChatItem& Item)
	{
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		const FString Source = Item.Str(TEXT("text"));
		const auto Copy = [this](const FString& What) -> TSharedRef<SWidget>
		{
			const TSharedRef<bool> bCopied = MakeShared<bool>(false);
			return SNew(SButton).ButtonStyle(&Look->Buttons[2])
				.OnClicked_Lambda([this, What, bCopied]
				{
					FPlatformApplicationMisc::ClipboardCopy(*What);
					*bCopied = true;
					RegisterActiveTimer(1.5f, FWidgetActiveTimerDelegate::CreateLambda([bCopied](double, float) { *bCopied = false; return EActiveTimerReturnType::Stop; }));
					return FReply::Handled();
				})
				[
					SNew(STextBlock).Font(UiFont("Regular", 10)).ColorAndOpacity(FSlateColor::UseForeground()).Text_Lambda([bCopied] { return *bCopied ? INVTEXT("Copied") : INVTEXT("Copy"); })
				];
		};
		for (const FChatBlock& Block : ParseChatMarkdown(Source))
		{
			switch (Block.Kind)
			{
			case EChatBlock::Code:
				ChatViewAdd(*Box, SNew(SBorder).BorderImage(&Look->CodeBack).Padding(10)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)[ChatViewLabel(Block.Tag, Look->Mute, 9)]
						+ SHorizontalBox::Slot().AutoWidth()[Copy(Block.Text)]
					]
					+ SVerticalBox::Slot().AutoHeight()[Selectable(Block.Text, false)]
				], 8);
				break;
			case EChatBlock::Table:
			{
				const TSharedRef<SVerticalBox> Table = SNew(SVerticalBox);
				for (int32 Index = 0; Index < Block.Rows.Num(); ++Index)
				{
					const TSharedRef<SHorizontalBox> Line = SNew(SHorizontalBox);
					for (const FString& Cell : Block.Rows[Index])
					{
						Line->AddSlot().FillWidth(1.0f).Padding(6, 3)[Selectable(Cell, true, Index == 0 ? 10 : 0)];
					}
					Table->AddSlot().AutoHeight()[Line];
				}
				ChatViewAdd(*Box, SNew(SBorder).BorderImage(&Look->Card).Padding(4)[Table], 8);
				break;
			}
			case EChatBlock::Rule:
				ChatViewAdd(*Box, SNew(SBox).HeightOverride(1.0f)[SNew(SBorder).BorderImage(&Look->Box)], 10);
				break;
			case EChatBlock::Bullet:
			case EChatBlock::Number:
				ChatViewAdd(*Box, SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f + Block.Indent * 16.0f, 0, 8, 0)[ChatViewLabel(Block.Kind == EChatBlock::Number ? Block.Tag : FString(TEXT("\u2022")), Look->Mute, 10, "Regular", false)]
					+ SHorizontalBox::Slot().FillWidth(1.0f)[Selectable(Block.Text, true)], 4);
				break;
			case EChatBlock::Heading:
				ChatViewAdd(*Box, Selectable(Block.Text, true, Block.Indent == 1 ? 14 : Block.Indent == 2 ? 12 : 11), 10);
				break;
			default:
				ChatViewAdd(*Box, Selectable(Block.Text, true), 6);
				break;
			}
		}
		if (!Source.IsEmpty())
		{
			ChatViewAdd(*Box, SNew(SBox).HAlign(HAlign_Left)[Copy(Source)], 2);
		}
		return Box;
	}

	TSharedRef<SWidget> SChatView::DrawStep(const FChatItem& Item)
	{
		const bool bFailed = Item.Str(TEXT("status")) == TEXT("fail");
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[ChatViewLabel(Item.Str(TEXT("label")) + (bFailed ? TEXT(" (didn't work)") : TEXT("")), bFailed ? Look->Bad : Item.Str(TEXT("status")) == TEXT("run") ? Look->Accent : Look->Mute)];
		if (bDetails)
		{
			ChatViewAdd(*Box, ChatViewLabel(Item.Str(TEXT("tool")).Replace(TEXT("mcp__agenunlink__"), TEXT("")), Look->Mute, 8, "Mono"), 0);
		}
		return Box;
	}

	TSharedRef<SWidget> SChatView::DrawAsk(const FChatItem& Item)
	{
		const FString Status = Item.Str(TEXT("status")), Title = Item.Str(TEXT("title")), Id = Item.Id();
		if (Status != TEXT("open"))
		{
			FString Asked = Title;
			Asked.RemoveFromEnd(TEXT("?"));
			return ChatViewLabel((Status == TEXT("allowed") ? TEXT("You allowed: ") : TEXT("Not allowed: ")) + Asked, Look->Mute, 9);
		}
		const FString Detail = Item.Str(TEXT("detail")), Shown = Item.Str(TEXT("code"));
		int32 Ignored = 0;
		const bool bLines = Shown.FindChar(TEXT('\n'), Ignored);
		// A command is the whole point of the question, so it is never hidden behind a click.
		const bool bShow = !Shown.IsEmpty() && (!bLines || ShowCode.Contains(Id));
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		ChatViewAdd(*Box, ChatViewLabel(Title, Look->Text, 11, "Bold"), 0);
		ChatViewAdd(*Box, ChatViewLabel(!Detail.IsEmpty() && FChar::IsLower(Detail[0]) ? Session->AiName() + TEXT(" ") + Detail : Detail, Look->Text), 4);
		if (bShow)
		{
			ChatViewAdd(*Box, SNew(SBorder).BorderImage(&Look->CodeBack).Padding(10)[SNew(SBox).MaxDesiredHeight(260.0f)[SNew(SScrollBox) + SScrollBox::Slot()[Selectable(Shown.TrimEnd(), false)]]], 8);
		}
		const auto Answer = [this, Id](bool bAllow, bool bForChat)
		{
			Command(TEXT("answer"), [&](FJsonObject& Out) { Out.SetStringField(TEXT("id"), Id); Out.SetBoolField(TEXT("allow"), bAllow); Out.SetBoolField(TEXT("forChat"), bForChat); });
		};
		TArray<TSharedRef<SWidget>> Buttons = {
			Button(TEXT("Allow"), [Answer] { Answer(true, false); }, 1),
			Button(TEXT("Allow for this chat"), [Answer] { Answer(true, true); }),
			Button(TEXT("Don't allow"), [Answer] { Answer(false, false); }) };
		if (bLines)
		{
			Buttons.Add(Button(bShow ? TEXT("Hide details") : TEXT("Show details"), [this, Item, bShow]
			{
				if (bShow) { ShowCode.Remove(Item.Id()); } else { ShowCode.Add(Item.Id()); }
				Place(Item);
			}, 2));
		}
		ChatViewAdd(*Box, ChatViewRow(Buttons), 10);
		return SNew(SBorder).BorderImage(&Look->Ask).Padding(14)[Box];
	}

	TSharedRef<SWidget> SChatView::DrawQuestion(const FChatItem& Item)
	{
		const TArray<FObject> Questions = Item.List(TEXT("questions"));
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		if (Item.Str(TEXT("status")) != TEXT("open"))
		{
			const TSharedPtr<FJsonObject>* Answers = nullptr;
			Item.Data->TryGetObjectField(TEXT("answers"), Answers);
			for (const FObject& One : Questions)
			{
				const FString Name = FChatItem{ One }.Str(TEXT("question"));
				FString Answer;
				if (Answers == nullptr || !(*Answers)->TryGetStringField(Name, Answer))
				{
					Answer = TEXT("(not answered)");
				}
				ChatViewAdd(*Box, ChatViewLabel(Name + TEXT(" ") + Answer, Look->Mute, 9), 2);
			}
			return Box;
		}

		using FPicked = TMap<FString, TArray<FString>>;
		const TSharedRef<FPicked> Picked = MakeShared<FPicked>();
		const auto Finish = [this, Picked, Id = Item.Id()]
		{
			const TSharedRef<FJsonObject> Answers = MakeShared<FJsonObject>();
			for (const TPair<FString, TArray<FString>>& One : *Picked)
			{
				Answers->SetStringField(One.Key, FString::Join(One.Value, TEXT(", ")));
			}
			Command(TEXT("reply"), [&](FJsonObject& Out) { Out.SetStringField(TEXT("id"), Id); Out.SetObjectField(TEXT("answers"), Answers); });
		};
		const auto IsMany = [](const FObject& Question) { bool bMany = false; Question->TryGetBoolField(TEXT("multiSelect"), bMany); return bMany; };
		const bool bOneClick = Questions.Num() == 1 && !IsMany(Questions[0]);
		for (const FObject& One : Questions)
		{
			const FString Name = FChatItem{ One }.Str(TEXT("question"));
			const bool bMany = IsMany(One);
			ChatViewAdd(*Box, ChatViewLabel(Name, Look->Text, 11, "Bold"), 8);
			for (const FObject& Choice : FChatItem{ One }.List(TEXT("options")))
			{
				const FString Label = FChatItem{ Choice }.Str(TEXT("label")), Hint = FChatItem{ Choice }.Str(TEXT("description"));
				const auto IsOn = [Picked, Name, Label] { const TArray<FString>* Set = Picked->Find(Name); return Set != nullptr && Set->Contains(Label); };
				const TSharedRef<SVerticalBox> Lines = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[ChatViewLabel(Label, Look->Text)];
				if (!Hint.IsEmpty())
				{
					ChatViewAdd(*Lines, ChatViewLabel(Hint, Look->Mute, 9), 1);
				}
				ChatViewAdd(*Box, SNew(SButton).ButtonStyle(&Look->Buttons[0]).HAlign(HAlign_Fill)
					.OnClicked_Lambda([=]
					{
						TArray<FString>& Set = Picked->FindOrAdd(Name);
						const bool bWasOn = Set.Remove(Label) > 0;
						if (!bMany)
						{
							Set.Reset();
						}
						if (!bWasOn)
						{
							Set.Add(Label);
						}
						if (Set.IsEmpty())
						{
							Picked->Remove(Name);
						}
						if (bOneClick && !bWasOn)
						{
							Finish();
						}
						return FReply::Handled();
					})
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f)[Lines]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(SImage).Image(FAppStyle::GetBrush("Icons.Check")).ColorAndOpacity(Look->Accent).Visibility_Lambda([IsOn] { return IsOn() ? EVisibility::Visible : EVisibility::Hidden; })
						]
					], 6);
			}
		}
		if (!bOneClick)
		{
			ChatViewAdd(*Box, ChatViewRow({ Button(TEXT("Send answers"), Finish, 1, TAttribute<bool>::CreateLambda([Picked, Wanted = Questions.Num()] { return Picked->Num() == Wanted; })) }), 10);
		}
		return SNew(SBorder).BorderImage(&Look->Ask).Padding(14)[Box];
	}

	TSharedRef<SWidget> SChatView::DrawChanges(const FChatItem& Item)
	{
		const FString Turn = Item.Str(TEXT("turn"));
		const TArray<FObject> Objects = Item.List(TEXT("objects")), Files = Item.List(TEXT("files"));
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		FChatUndo& Undo = FChatUndo::Get();
		if (Undo.WasUndone(Turn))
		{
			ChatViewAdd(*Box, ChatViewLabel(TEXT("Level changes undone"), Look->Text, 10, "Bold"), 0);
			ChatViewAdd(*Box, ChatViewLabel(FString(Files.IsEmpty() ? TEXT("") : TEXT("Files were kept. ")) + TEXT("Ctrl+Y brings the level changes back, one at a time."), Look->Mute, 9), 4);
			return SNew(SBorder).BorderImage(&Look->Card).Padding(14)[Box];
		}
		ChatViewAdd(*Box, ChatViewLabel(TEXT("What changed"), Look->Text, 10, "Bold"), 0);

		TArray<FString> Verbs;
		TMap<FString, TArray<TSharedRef<SWidget>>> Chips;
		const auto AddChip = [&](const FString& Verb, TFunctionRef<TSharedRef<SWidget>()> Make)
		{
			Verbs.AddUnique(Verb);
			TArray<TSharedRef<SWidget>>& Line = Chips.FindOrAdd(Verb);
			constexpr int32 Most = 12;
			if (Line.Num() < Most)
			{
				Line.Add(Make());
			}
			else if (Line.Num() == Most)
			{
				int32 All = 0;
				for (const TArray<FObject>* List : { &Objects, &Files })
				{
					All += List->FilterByPredicate([&Verb](const FObject& One) { return FChatItem{ One }.Str(TEXT("verb")) == Verb; }).Num();
				}
				Line.Add(ChatViewLabel(FString::Printf(TEXT("and %d more"), All - Most), Look->Mute, 9));
			}
		};
		const auto Gone = [this](const FString& Name)
		{
			return SNew(SBorder).BorderImage(&Look->Box).Padding(FMargin(8, 3))[ChatViewLabel(Name, Look->Mute, 9, "Regular", false)];
		};
		for (const FObject& One : Objects)
		{
			const FChatItem Read{ One };
			const FString Id = Read.Str(TEXT("id")), Verb = Read.Str(TEXT("verb"));
			FString Name = Read.Str(TEXT("name"));
			AddChip(Verb, [&]() -> TSharedRef<SWidget>
			{
				if (Verb == TEXT("Removed"))
				{
					return Gone(Name);
				}
				if (Name.StartsWith(TEXT("#")))   // only its id was known
				{
					const AActor* Actor = ChatViewActor(Id);
					Name = Actor != nullptr ? Actor->GetActorLabel() : FString(TEXT("an Actor"));
				}
				return Button(Name, [Id]
				{
					if (AActor* Actor = ChatViewActor(Id))
					{
						GEditor->SelectNone(false, true);
						GEditor->SelectActor(Actor, true, true);
						GEditor->MoveViewportCamerasToActor(*Actor, false);
					}
				}, 3, true, TEXT("Show in the level"));
			});
		}
		for (const FObject& One : Files)
		{
			const FChatItem Read{ One };
			const FString Path = Read.Str(TEXT("path")), Verb = Read.Str(TEXT("verb")), Name = FPaths::GetCleanFilename(Path);
			AddChip(Verb, [&]() -> TSharedRef<SWidget>
			{
				if (Verb == TEXT("Removed"))
				{
					return Gone(Name);
				}
				return Button(Name, [Path]
				{
					if (Path.StartsWith(TEXT("/")) && !FPaths::FileExists(Path))
					{
						TArray<FAssetData> Assets;
						FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get().GetAssetsByPackageName(*FPackageName::ObjectPathToPackageName(Path), Assets);
						FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().SyncBrowserToAssets(Assets);
						return;
					}
					ChatViewOpenFile(FPaths::ConvertRelativePathToFull(ProjectRoot(), Path));
				}, 3, true, Path);
			});
		}
		for (const FString& Verb : Verbs)
		{
			TArray<TSharedRef<SWidget>> Line = { SNew(SBox).WidthOverride(64.0f)[ChatViewLabel(Verb, Look->Mute, 9)] };
			Line.Append(Chips[Verb]);
			ChatViewAdd(*Box, ChatViewRow(Line), 8);
		}

		TArray<TSharedRef<SWidget>> Buttons;
		if (Undo.Offers(Turn))
		{
			const FString WhyNot = Undo.WhyNot();
			if (!WhyNot.IsEmpty())
			{
				ChatViewAdd(*Box, ChatViewLabel(WhyNot, Look->Mute, 9), 8);
			}
			Buttons.Add(Button(TEXT("Undo level changes"), [this, Item] { FChatUndo::Get().Run(); Place(Item); }, 0, WhyNot.IsEmpty()));
		}
		Buttons.Add(Button(bDetails ? TEXT("Hide technical details") : TEXT("Show technical details"), [this] { bDetails = !bDetails; RebuildThread(); }, 2));
		ChatViewAdd(*Box, ChatViewRow(Buttons), 10);
		return SNew(SBorder).BorderImage(&Look->Card).Padding(14)[Box];
	}

	// ---- the message box ----

	TSharedRef<SWidget> SChatView::MakeComposer()
	{
		const auto Talking = [this] { return Session->Model().Phase == TEXT("ready") || Session->Model().IsBusy(); };
		const auto Combo = [this](TAttribute<FText> Text, TSharedRef<SWidget> (SChatView::*Menu)(), const TCHAR* Tip, TAttribute<FSlateColor> Color)
		{
			return SNew(SComboButton).ButtonStyle(&Look->Buttons[2]).HasDownArrow(false).MenuPlacement(MenuPlacement_AboveAnchor).ToolTipText(FText::FromString(Tip)).OnGetMenuContent(this, Menu)
				.ButtonContent()[SNew(STextBlock).Text(Text).ColorAndOpacity(Color)];
		};
		return SNew(SVerticalBox).Visibility_Lambda([Talking] { return Talking() ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SVerticalBox::Slot().AutoHeight().Padding(4, 0, 4, 4)
			[
				SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(Look->Bad).Text_Lambda([this] { return ChatViewText(Session->DraftProblem); })
				.Visibility_Lambda([this] { return Session->DraftProblem.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBorder).BorderImage(&Look->Box).Padding(8)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Tiles, SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6, 6))]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SBox).MinDesiredHeight(40.0f).MaxDesiredHeight(180.0f)
						[
							SAssignNew(Input, SMultiLineEditableTextBox).Style(&Look->Input).AutoWrapText(true).Text(ChatViewText(Session->Draft))
							.HintText_Lambda([this] { return ChatViewText(Session->Model().IsBusy() ? Session->AiName() + TEXT(" is working") : FString(TEXT("Describe what you want to make or fix"))); })
							.OnTextChanged_Lambda([this](const FText& Text) { Session->Draft = Text.ToString(); })
							.OnKeyDownHandler(this, &SChatView::OnKey)
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth()[Combo(INVTEXT("+ Add"), &SChatView::MenuAdd, TEXT("Add files, pictures or Unreal objects"), FSlateColor(Look->Mute))]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							Combo(TAttribute<FText>::CreateLambda([this] { return FText::FromString(ChatViewMode(Session->Model().Mode).Name); }), &SChatView::MenuMode, TEXT("When the AI checks with you"),
								TAttribute<FSlateColor>::CreateLambda([this] { return FSlateColor(Session->Model().Mode == TEXT("full") ? Look->Warn : Look->Mute); }))
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f)[SNullWidget::NullWidget]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							Combo(TAttribute<FText>::CreateLambda([this]
							{
								const FChatModel& Chat = Session->Model();
								const FChatModelInfo* Now = Chat.Models.FindByPredicate([&Chat](const FChatModelInfo& One) { return One.Id == Chat.Model; });
								return ChatViewText(Now == nullptr ? Session->AiName() : ShortName(Now->Label) + (Now->Efforts.Contains(Chat.Effort) ? TEXT("  ") + EffortName(Chat.Effort) : FString()));
							}), &SChatView::MenuModel, TEXT("AI, model and effort"), FSlateColor(Look->Mute))
						]
						+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)
						[
							SNew(SButton).ButtonStyle(&Look->Buttons[1])
							.IsEnabled_Lambda([this]
							{
								return Session->Model().IsBusy() || (Session->Model().Phase == TEXT("ready") && (!Session->Draft.TrimStartAndEnd().IsEmpty() || !Session->Attachments.IsEmpty()));
							})
							.OnClicked_Lambda([this] { SendOrStop(); return FReply::Handled(); })
							[
								SNew(STextBlock).Font(UiFont("Bold", 10)).ColorAndOpacity(FSlateColor::UseForeground())
								.Text_Lambda([this] { return Session->Model().IsBusy() ? INVTEXT("Stop") : INVTEXT("Send"); })
							]
						]
					]
				]
			];
	}

	void SChatView::RefreshAttachments()
	{
		Tiles->ClearChildren();
		for (int32 Index = 0; Index < Session->Attachments.Num(); ++Index)
		{
			const FObject Mine = Session->Attachments[Index];
			Tiles->AddSlot()
			[
				SNew(SBorder).BorderImage(&Look->Chip).Padding(FMargin(8, 1, 2, 1))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ChatViewLabel(FChatItem{ Mine }.Str(TEXT("name")), Look->ChipText, 9, "Regular", false)]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0, 0, 0)
					[
						SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").ToolTipText(INVTEXT("Remove")).ContentPadding(2)
						.OnClicked_Lambda([this, Mine] { Session->Attachments.RemoveAll([&Mine](const FObject& One) { return One == Mine; }); RefreshAttachments(); return FReply::Handled(); })
						[SNew(SImage).Image(FAppStyle::GetBrush("Icons.X")).ColorAndOpacity(Look->ChipText)]
					]
				]
			];
		}
	}

	void SChatView::SendOrStop()
	{
		if (Session->Model().IsBusy())
		{
			Session->Send(TEXT("stop"));
			return;
		}
		const FString Text = Session->Draft.TrimStartAndEnd();
		if (Session->Model().Phase != TEXT("ready") || (Text.IsEmpty() && Session->Attachments.IsEmpty()))
		{
			return;
		}
		TArray<TSharedPtr<FJsonValue>> List;
		for (const FObject& One : Session->Attachments)
		{
			List.Add(MakeShared<FJsonValueObject>(One));
		}
		Session->Attachments.Reset();
		Session->Draft.Reset();
		Session->DraftProblem.Reset();
		Command(TEXT("send"), [&](FJsonObject& Out) { Out.SetStringField(TEXT("text"), Text); Out.SetArrayField(TEXT("attachments"), List); });
		Refresh();
	}

	FReply SChatView::OnKey(const FGeometry&, const FKeyEvent& Event)
	{
		if (Event.GetKey() == EKeys::Enter && !Event.IsShiftDown() && !Event.IsControlDown() && !Event.IsAltDown())
		{
			if (!Session->Model().IsBusy())   // Enter must not stop a reply by accident
			{
				SendOrStop();
			}
			return FReply::Handled();
		}
		if (Event.GetKey() == EKeys::V && Event.IsControlDown() && !Event.IsAltDown() && ClipboardHasAttachment())
		{
			Paste();
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	void SChatView::Attach(TConstArrayView<TFunction<TSharedPtr<FJsonObject>(FString&)>> Makers)
	{
		Session->DraftProblem.Reset();
		for (const TFunction<TSharedPtr<FJsonObject>(FString&)>& Make : Makers)
		{
			FString Why;
			if (Session->Attachments.Num() >= FChatAttachments::MaxCount)
			{
				Why = FString::Printf(TEXT("You can add up to %d attachments to a message."), FChatAttachments::MaxCount);
			}
			else if (const TSharedPtr<FJsonObject> Item = Make(Why))
			{
				Session->Attachments.Add(Item.ToSharedRef());
				continue;
			}
			if (Session->DraftProblem.IsEmpty())
			{
				Session->DraftProblem = Why;
			}
		}
		RefreshAttachments();
		FocusInput();
	}

	void SChatView::AttachFiles(const TArray<FString>& Files)
	{
		TArray<TFunction<TSharedPtr<FJsonObject>(FString&)>> Makers;
		for (const FString& File : Files)
		{
			Makers.Add([File](FString& Why) { return FChatAttachments(ProjectRoot(), ProjectDataDir()).FromFile(File, Why); });
		}
		Attach(Makers);
	}

	void SChatView::AttachSelection()
	{
		TArray<TFunction<TSharedPtr<FJsonObject>(FString&)>> Makers;
		for (FSelectionIterator It(*GEditor->GetSelectedActors()); It; ++It)
		{
			if (const AActor* Actor = Cast<AActor>(*It))
			{
				Makers.Add([Actor](FString&) -> TSharedPtr<FJsonObject> { return FChatAttachments::FromActor(*Actor); });
			}
		}
		TArray<FAssetData> Assets;
		FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().GetSelectedAssets(Assets);
		for (const FAssetData& Asset : Assets)
		{
			Makers.Add([Asset](FString&) -> TSharedPtr<FJsonObject> { return FChatAttachments::FromAsset(Asset); });
		}
		Attach(Makers);
	}

	void SChatView::Paste()
	{
		TArray<FString> Files;
		TArray64<uint8> Png;
		ReadClipboardAttachment(Files, Png);
		if (!Files.IsEmpty())
		{
			AttachFiles(Files);
		}
		else if (!Png.IsEmpty())
		{
			Attach({ [&Png](FString& Why) { return FChatAttachments(ProjectRoot(), ProjectDataDir()).FromPicture(Png, TEXT("Pasted picture.png"), Why); } });
		}
		else
		{
			Session->DraftProblem = TEXT("That couldn't be pasted. Save it as a file, then drop it here.");
		}
	}

	FReply SChatView::OnDragOver(const FGeometry&, const FDragDropEvent& Event)
	{
		const bool bKnown = Event.GetOperationAs<FExternalDragOperation>().IsValid() || Event.GetOperationAs<FAssetDragDropOp>().IsValid() || Event.GetOperationAs<FActorDragDropOp>().IsValid() || Event.GetOperationAs<FCompositeDragDropOp>().IsValid();
		bDropping = bKnown && (Session->Model().Phase == TEXT("ready") || Session->Model().IsBusy());
		return bDropping ? FReply::Handled() : FReply::Unhandled();
	}

	void SChatView::OnDragLeave(const FDragDropEvent&)
	{
		bDropping = false;
	}

	FReply SChatView::OnDrop(const FGeometry& Geometry, const FDragDropEvent& Event)
	{
		if (!OnDragOver(Geometry, Event).IsEventHandled())
		{
			return FReply::Unhandled();
		}
		bDropping = false;
		if (const TSharedPtr<FExternalDragOperation> External = Event.GetOperationAs<FExternalDragOperation>())
		{
			if (External->HasFiles())
			{
				AttachFiles(External->GetFiles());
			}
			return FReply::Handled();
		}
		TSharedPtr<FActorDragDropOp> Actors = Event.GetOperationAs<FActorDragDropOp>();
		TSharedPtr<FAssetDragDropOp> Assets = Event.GetOperationAs<FAssetDragDropOp>();
		if (const TSharedPtr<FCompositeDragDropOp> Both = Event.GetOperationAs<FCompositeDragDropOp>())   // from the Outliner
		{
			Actors = Both->GetSubOp<FActorDragDropOp>();
			Assets = Both->GetSubOp<FAssetDragDropOp>();
		}
		TArray<TFunction<TSharedPtr<FJsonObject>(FString&)>> Makers;
		if (Actors.IsValid())
		{
			for (const TWeakObjectPtr<AActor>& Actor : Actors->Actors)
			{
				if (Actor.IsValid())
				{
					Makers.Add([Actor](FString&) -> TSharedPtr<FJsonObject> { return FChatAttachments::FromActor(*Actor); });
				}
			}
		}
		if (Assets.IsValid())
		{
			for (const FAssetData& Asset : Assets->GetAssets())
			{
				Makers.Add([Asset](FString&) -> TSharedPtr<FJsonObject> { return FChatAttachments::FromAsset(Asset); });
			}
		}
		Attach(Makers);
		return FReply::Handled();
	}

	// ---- the menus ----

	TSharedRef<SWidget> SChatView::MenuAdd()
	{
		const auto Close = [] { FSlateApplication::Get().DismissAllMenus(); };
		const TSharedRef<SVerticalBox> Menu = SNew(SVerticalBox);
		ChatViewAdd(*Menu, Option(TEXT("Files or pictures"), TEXT("You can also paste them or drop them on the chat"), false, [this, Close]
		{
			Close();
			TArray<FString> Files;
			if (IDesktopPlatform* Desktop = FDesktopPlatformModule::Get())
			{
				Desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(AsShared()), TEXT("Add to your message"), FString(), FString(), TEXT("All files (*.*)|*.*"), EFileDialogFlags::Multiple, Files);
			}
			if (!Files.IsEmpty())
			{
				AttachFiles(Files);
			}
		}), 0);
		ChatViewAdd(*Menu, Option(TEXT("Picture of the level viewport"), FString::Printf(TEXT("So %s sees what you see"), *Session->AiName()), false, [this, Close]
		{
			Close();
			Attach({ [](FString& Why) { return FChatAttachments(ProjectRoot(), ProjectDataDir()).FromLevelView(Why); } });
		}), 0);
		TArray<FAssetData> Assets;
		FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().GetSelectedAssets(Assets);
		const int32 Count = GEditor->GetSelectedActors()->Num() + Assets.Num();
		const AActor* const Actor = GEditor->GetSelectedActors()->GetTop<AActor>();
		const FString Only = Actor != nullptr ? Actor->GetActorLabel() : Assets.IsEmpty() ? FString() : Assets[0].AssetName.ToString();
		ChatViewAdd(*Menu, Option(TEXT("What's selected in Unreal"), Count == 0 ? FString(TEXT("Nothing is selected")) : Count == 1 ? Only : FString::Printf(TEXT("%d things"), Count), false, [this, Close] { Close(); AttachSelection(); }, Count > 0), 0);
		return SNew(SBorder).BorderImage(&Look->Menu).Padding(6)[SNew(SBox).WidthOverride(300.0f)[Menu]];
	}

	TSharedRef<SWidget> SChatView::MenuMode()
	{
		const TSharedRef<SVerticalBox> Menu = SNew(SVerticalBox);
		ChatViewAdd(*Menu, ChatViewLabel(FString::Printf(TEXT("When should %s check with you?"), *Session->AiName()), Look->Mute, 9), 2);
		for (const FChatMode& Mode : ChatViewModes)
		{
			ChatViewAdd(*Menu, Option(Mode.Name, Mode.Hint, Session->Model().Mode == Mode.Id, [this, Id = FString(Mode.Id)]
			{
				FSlateApplication::Get().DismissAllMenus();
				if (Id == TEXT("full") && FMessageDialog::Open(EAppMsgType::OkCancel, EAppReturnType::Cancel,
					ChatViewText(Session->AiName() + TEXT(" will be able to change or delete any file on your computer and run commands without asking. It turns off again when you restart the editor.")), INVTEXT("Turn on full access?")) != EAppReturnType::Ok)
				{
					return;
				}
				Command(TEXT("setMode"), [&Id](FJsonObject& Out) { Out.SetStringField(TEXT("mode"), Id); });
			}), 2);
		}
		return SNew(SBorder).BorderImage(&Look->Menu).Padding(6)[SNew(SBox).WidthOverride(310.0f)[Menu]];
	}

	TSharedRef<SWidget> SChatView::MenuModel()
	{
		const FChatModel& Chat = Session->Model();
		const TSharedRef<SVerticalBox> Menu = SNew(SVerticalBox);
		TArray<TSharedRef<SWidget>> Ais;
		for (const TCHAR* Id : { TEXT("claude"), TEXT("codex"), TEXT("antigravity") })
		{
			const bool bNow = Session->AiId() == Id;
			Ais.Add(Button(ChatAiName(Id), [this, Id] { FSlateApplication::Get().DismissAllMenus(); Session->SwitchAi(Id); }, bNow ? 1 : 0, bNow || !Chat.IsBusy()));
		}
		ChatViewAdd(*Menu, ChatViewRow(Ais), 0);
		ChatViewAdd(*Menu, ChatViewLabel(Chat.IsBusy() ? TEXT("Stop the reply to switch AI") : TEXT("Switching AI starts a new chat"), Look->Mute, 9), 4);
		if (Chat.Models.IsEmpty())
		{
			ChatViewAdd(*Menu, ChatViewLabel(FString::Printf(TEXT("Models appear once %s is connected."), *Session->AiName()), Look->Mute), 10);
		}
		const FChatModelInfo* Now = Chat.Models.FindByPredicate([&Chat](const FChatModelInfo& One) { return One.Id == Chat.Model; });
		if (Now != nullptr && Now->Efforts.Num() > 1)
		{
			const TArray<FString> Efforts = Now->Efforts;
			const TSharedRef<int32> At = MakeShared<int32>(FMath::Max(0, Efforts.IndexOfByKey(Chat.Effort.IsEmpty() ? FString(TEXT("high")) : Chat.Effort)));
			ChatViewAdd(*Menu, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f)[ChatViewLabel(TEXT("Effort"), Look->Text)]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(STextBlock).ColorAndOpacity(Look->Accent).Text_Lambda([Efforts, At] { return ChatViewText(EffortName(Efforts[*At])); })], 10);
			ChatViewAdd(*Menu, SNew(SSlider).MinValue(0.0f).MaxValue(float(Efforts.Num() - 1)).StepSize(1.0f).MouseUsesStep(true).Value_Lambda([At] { return float(*At); })
				.OnValueChanged_Lambda([this, Efforts, At](float Value)
				{
					const int32 Index = FMath::Clamp(FMath::RoundToInt32(Value), 0, Efforts.Num() - 1);
					if (Index != *At)
					{
						*At = Index;
						Command(TEXT("setEffort"), [&](FJsonObject& Out) { Out.SetStringField(TEXT("effort"), Efforts[Index]); });
					}
				}), 4);
			ChatViewAdd(*Menu, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f)[ChatViewLabel(TEXT("Faster"), Look->Mute, 9)]
				+ SHorizontalBox::Slot().AutoWidth()[ChatViewLabel(TEXT("Smarter"), Look->Mute, 9, "Regular", false)], 2);
		}
		for (const FChatModelInfo& One : Chat.Models)
		{
			ChatViewAdd(*Menu, Option(One.Label, One.Description, One.Id == Chat.Model, [this, Id = One.Id]
			{
				FSlateApplication::Get().DismissAllMenus();
				Command(TEXT("setModel"), [&Id](FJsonObject& Out) { Out.SetStringField(TEXT("model"), Id); });
			}), 4);
		}
		return SNew(SBorder).BorderImage(&Look->Menu).Padding(8)[SNew(SBox).WidthOverride(310.0f).MaxDesiredHeight(520.0f)[SNew(SScrollBox) + SScrollBox::Slot()[Menu]]];
	}

	TSharedRef<SWidget> SChatView::MenuAccount()
	{
		const FChatModel& Chat = Session->Model();
		const bool bGemini = Session->AiId() == TEXT("antigravity");
		const TSharedRef<SVerticalBox> Menu = SNew(SVerticalBox);
		ChatViewAdd(*Menu, ChatViewLabel(!Chat.Email.IsEmpty() ? Chat.Email : bGemini ? FString(TEXT("Signed in with Google")) : FString(TEXT("Signed in")), Look->Text, 10, "Bold"), 2);
		if (!Chat.Plan.IsEmpty())
		{
			ChatViewAdd(*Menu, ChatViewLabel(bGemini ? Chat.Plan : Session->AiName() + TEXT(" ") + EffortName(Chat.Plan) + TEXT(" plan"), Look->Mute, 9), 2);
		}
		ChatViewAdd(*Menu, Option(TEXT("Switch account"), Chat.IsBusy() ? TEXT("Stop the reply first") : TEXT("Sign in with a different account. Starts a new chat"), false, [this]
		{
			FSlateApplication::Get().DismissAllMenus();
			Session->Send(TEXT("signIn"));
		}, !Chat.IsBusy()), 8);
		ChatViewAdd(*Menu, Option(TEXT("Sign out"), FString::Printf(TEXT("Also signs out %s in the terminal%s"), *CliProviderOrDefault(Session->AiId()).DisplayName, Session->AiId() == TEXT("codex") ? TEXT(" and the Codex app") : TEXT("")), false, [this]
		{
			FSlateApplication::Get().DismissAllMenus();
			if (FMessageDialog::Open(EAppMsgType::OkCancel, EAppReturnType::Cancel, INVTEXT("This chat will close. Your level and files stay as they are."), ChatViewText(TEXT("Sign out of ") + Session->AiName() + TEXT("?"))) == EAppReturnType::Ok)
			{
				Session->Send(TEXT("signOut"));
			}
		}), 4);
		return SNew(SBorder).BorderImage(&Look->Menu).Padding(8)[SNew(SBox).WidthOverride(300.0f)[Menu]];
	}
}
