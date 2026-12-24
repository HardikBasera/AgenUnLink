#include "UI/SSetupView.h"
#include "AgenUnLinkSettings.h"
#include "HAL/PlatformProcess.h"
#include "Misc/MessageDialog.h"
#include "Setup/SetupState.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Terminal/TerminalSession.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SMultiLineEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace AgenUnLink
{
	namespace
	{
		TSharedRef<STextBlock> SetupViewText(TAttribute<FText> Text, FSlateColor Color = FSlateColor::UseForeground())
		{
			return SNew(STextBlock).Text(MoveTemp(Text)).AutoWrapText(true).ColorAndOpacity(Color);
		}

		TSharedRef<SWidget> SetupViewHeading(const FString& Text)
		{
			return SNew(STextBlock).Text(FText::FromString(Text)).Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"));
		}

		TSharedRef<SWidget> SetupViewButton(const FString& Label, const FString& Tip, TFunction<void()> Click, bool bPrimary = false)
		{
			return SNew(SButton).ButtonStyle(&FAppStyle::Get().GetWidgetStyle<FButtonStyle>(bPrimary ? "PrimaryButton" : "Button"))
				.Text(FText::FromString(Label)).ToolTipText(FText::FromString(Tip))
				.OnClicked_Lambda([Click] { Click(); return FReply::Handled(); });
		}
	}

	TMap<EProgram, FString> SSetupView::PathOverrides()
	{
		TMap<EProgram, FString> Paths;
		for (const EProgram Ai : AiPrograms())
		{
			Paths.Add(Ai, UAgenUnLinkSettings::Get()->PathOverrideOf(ProviderIdOf(Ai)));
		}
		return Paths;
	}

	void SSetupView::Construct(const FArguments& InArgs)
	{
		OnStart = InArgs._OnStart;
		const FSimpleDelegate OnClose = InArgs._OnClose;
		ChildSlot
		[
			SNew(SScrollBox)
			+ SScrollBox::Slot().Padding(12, 10, 12, 2)
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("Set up AgenUnLink"))).Font(FAppStyle::GetFontStyle("HeadingMedium"))
			]
			+ SScrollBox::Slot().Padding(12, 2, 12, 8)
			[
				SetupViewText(FText::FromString(TEXT("AgenUnLink needs a few free programs. Each one installs with one click and works in all your Unreal projects.")), FSlateColor::UseSubduedForeground())
			]
			+ SScrollBox::Slot().Padding(12, 0)[SAssignNew(List, SVerticalBox)]
			+ SScrollBox::Slot().Padding(12, 12)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 6, 0)
				[
					SNew(SBox).IsEnabled_Lambda([this] { return Seen.IsReady(); })
					[
						SetupViewButton(TEXT("Start session"), TEXT("Opens the terminal with an AI you installed."), [this]
						{
							UAgenUnLinkSettings* Settings = UAgenUnLinkSettings::Get();
							Settings->CliProviderId = PickAi(Settings->CliProviderId, [this](EProgram Ai) { return Seen.Has(Ai); });
							Settings->SaveConfig();
							OnStart.ExecuteIfBound();
						}, true)
					]
				]
				+ SHorizontalBox::Slot().AutoWidth()[SetupViewButton(TEXT("Back to the terminal"), TEXT("You can open this list again from Window > AgenUnLink Setup."), [OnClose] { OnClose.ExecuteIfBound(); })]
			]
		];
		// Runs only while this widget is painted.
		RegisterActiveTimer(0.25f, FWidgetActiveTimerDelegate::CreateSP(this, &SSetupView::Refresh));
		Refresh(0.0, 0.0f);
	}

	FSetupRow SSetupView::RowOf(EProgram Program) const
	{
		const FSetupRowInputs* Inputs = Seen.Programs.Find(Program);
		return DescribeSetupRow(Inputs != nullptr ? *Inputs : FSetupRowInputs());
	}

	EActiveTimerReturnType SSetupView::Refresh(double, float)
	{
		FSetupState& State = FSetupState::Get();
		State.Watch(PathOverrides());
		Seen = State.Snapshot();

		// Drawn again only when a button or a line comes or goes: that would undo a hover. The texts that change by the
		// second read Seen by themselves.
		FString Now = FString::Printf(TEXT("%d%d"), Seen.Round > 0, Seen.bHelpers);
		for (const EProgram Program : AllPrograms())
		{
			const FSetupRow Row = RowOf(Program);
			Now += FString::Printf(TEXT("|%s%d%d%d%d%d%d%s%s"), *Row.Hint, Row.bUpdate, Row.bStop, Row.bDetails, Row.bDownloadPage, int32(Row.Tone), Details.Contains(Program), *Row.InstallLabel, *Row.Reason);
		}
		if (Now == Drawn)
		{
			return EActiveTimerReturnType::Continue;
		}
		Drawn = Now;

		List->ClearChildren();
		const auto Add = [this](TSharedRef<SWidget> Widget, float Above = 3.0f) { List->AddSlot().AutoHeight().Padding(0, Above, 0, 3)[Widget]; };
		Add(SetupViewHeading(TEXT("Needed")));
		const bool bBroken = Seen.Round > 0 && !Seen.bHelpers;
		Add(SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(8.0f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[SetupViewText(FText::FromString(TEXT("AgenUnLink helpers")))]
				+ SVerticalBox::Slot().AutoHeight()[SetupViewText(FText::FromString(bBroken ? TEXT("Files are missing from the plugin folder. Install the AgenUnLink plugin again.") : TEXT("Included with the plugin")),
					bBroken ? FSlateColor(FStyleColors::Error) : FSlateColor::UseSubduedForeground())]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SetupViewText(FText::FromString(Seen.Round == 0 ? TEXT("Looking...") : bBroken ? TEXT("Problem") : TEXT("Ready")), bBroken ? FStyleColors::Error : Seen.Round == 0 ? FStyleColors::Foreground : FStyleColors::Success)
			]
		]);
		Add(MakeRow(EProgram::Node, TEXT("Node.js"), TEXT("Runs the terminal and the tools. ")));
		Add(SetupViewHeading(TEXT("An AI: pick at least one, you can add the others later")), 12.0f);
		for (const EProgram Ai : AiPrograms())
		{
			Add(MakeRow(Ai, InstallRecipe(Ai, FRecipeEnv()).Name, FString()));
		}
		Add(SetupViewHeading(TEXT("Optional")), 12.0f);
		Add(MakeRow(EProgram::GitHub, TEXT("GitHub CLI"), TEXT("For the GitHub page. ")));
		return EActiveTimerReturnType::Continue;
	}

	TSharedRef<SWidget> SSetupView::MakeRow(EProgram Program, const FString& Title, const FString& Purpose)
	{
		const FSetupRow Row = RowOf(Program);
		const FRecipe Recipe = InstallRecipe(Program, FRecipeEnv());
		const FSlateColor StatusColor = Row.Tone == ESetupTone::Good ? FStyleColors::Success : Row.Tone == ESetupTone::Bad ? FStyleColors::Error : FStyleColors::Foreground;

		const TSharedRef<SHorizontalBox> Side = SNew(SHorizontalBox);
		const auto AddSide = [&Side](TSharedRef<SWidget> Widget) { Side->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0, 0, 0)[Widget]; };
		AddSide(SNew(STextBlock).ColorAndOpacity(StatusColor).Text_Lambda([this, Program] { return FText::FromString(RowOf(Program).Status); }));
		if (!Row.InstallLabel.IsEmpty())
		{
			AddSide(SetupViewButton(Row.InstallLabel, Row.bUpdate ? FString(TEXT("Gets the newest version from its maker.")) : InstallTooltip(Program, Recipe), [Program, bUpdate = Row.bUpdate, Name = Recipe.Name]
			{
				if (!bUpdate)
				{
					FSetupState::Get().Install(Program);
					return;
				}
				// The session in the terminal is the user's: it is never closed for them.
				const FTerminalSession& Session = FTerminalSession::Get();
				if ((Session.State() == ETerminalState::Connected || Session.State() == ETerminalState::Starting) && Session.ProviderId() == ProviderIdOf(Program))
				{
					FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Name + TEXT(" is running in the Terminal tab. Close that session first, then update.")));
					return;
				}
				FSetupState::Get().Update(Program);
			}, !Row.bUpdate));
		}
		if (Row.bStop)
		{
			AddSide(SetupViewButton(TEXT("Stop"), TEXT("Stops the install and everything it started."), [Program] { FSetupState::Get().Stop(Program); }));
		}
		if (Row.bDetails)
		{
			AddSide(SetupViewButton(Details.Contains(Program) ? TEXT("Hide details") : TEXT("Details"), TEXT("What the install printed."), [this, Program]
			{
				if (Details.Remove(Program) == 0)
				{
					Details.Add(Program);
				}
			}));
		}
		if (Row.bDownloadPage)
		{
			AddSide(SetupViewButton(TEXT("Download page"), FString::Printf(TEXT("Opens %s in your browser."), *Recipe.Page), [Page = Recipe.Page] { FPlatformProcess::LaunchURL(*Page, nullptr, nullptr); }));
		}

		const TSharedRef<SVerticalBox> Item = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[SetupViewText(FText::FromString(Title))]
					+ SVerticalBox::Slot().AutoHeight()[SetupViewText(FText::FromString(FString::Printf(TEXT("%sFrom %s, %s"), *Purpose, *Recipe.Publisher, *Recipe.Size)), FSlateColor::UseSubduedForeground())]
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Side]
			];
		if (!Row.Hint.IsEmpty())
		{
			Item->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[SetupViewText(FText::FromString(Row.Hint))];
		}
		if (!Row.Reason.IsEmpty())
		{
			Item->AddSlot().AutoHeight().Padding(0, 4, 0, 0)[SetupViewText(FText::FromString(Row.Reason), FStyleColors::Error)];
		}
		if (Details.Contains(Program) && Row.bDetails)
		{
			Item->AddSlot().AutoHeight().Padding(0, 6, 0, 0)
			[
				SNew(SMultiLineEditableTextBox).IsReadOnly(true).AutoWrapText(true).Text_Lambda([this, Program]
				{
					const FSetupRowInputs* Inputs = Seen.Programs.Find(Program);
					const FString Tail = Inputs != nullptr ? LogTail(Inputs->Log, 30) : FString();
					return FText::FromString(Tail.IsEmpty() ? FString(TEXT("Nothing written yet.")) : Tail);
				})
			];
		}
		return SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(8.0f)[Item];
	}
}
