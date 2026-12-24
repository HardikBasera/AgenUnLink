#include "UI/SAgenUnLinkWindow.h"
#include "AgenUnLinkLog.h"
#include "AgenUnLinkPaths.h"
#include "AgenUnLinkSettings.h"
#include "Bridge/BridgePort.h"
#include "Bridge/BridgeServer.h"
#include "Bridge/McpClientConfig.h"
#include "Chat/ChatSession.h"
#include "Cli/CliLauncher.h"
#include "Cli/CliProviders.h"
#include "DesktopPlatformModule.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Docking/TabManager.h"
#include "IDesktopPlatform.h"
#include "ImageUtils.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Setup/SetupState.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateStyle.h"
#include "Styling/SlateStyleRegistry.h"
#include "Terminal/STerminalView.h"
#include "Terminal/TerminalSession.h"
#include "ToolMenus.h"
#include "Setup/PluginUpdate.h"
#include "Setup/VersionCheck.h"
#include "UI/SAnalysisView.h"
#include "UI/SChatView.h"
#include "UI/SGitHubView.h"
#include "UI/SHistoryView.h"
#include "UI/SNeuronView.h"
#include "UI/SSetupView.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace AgenUnLink
{
	namespace
	{
		const FName AgenWindowTabId(TEXT("AgenUnLink"));
		TWeakPtr<SAgenUnLinkWindow> AgenWindowCurrent;
		const FName AgenWindowStyleName(TEXT("AgenUnLinkStyle"));
		TSharedPtr<FSlateStyleSet> AgenWindowStyle;

		FSlateIcon AgenWindowIcon()
		{
			return FSlateIcon(AgenWindowStyleName, "AgenUnLink.Icon", "AgenUnLink.Icon.Small");
		}

		FText AgenWindowText(const FString& Text)
		{
			return FText::FromString(Text);
		}

		TSharedRef<SWidget> AgenWindowHeading(const FString& Text)
		{
			return SNew(STextBlock).Text(AgenWindowText(Text)).Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"));
		}

		TSharedRef<SWidget> AgenWindowHint(TAttribute<FText> Text)
		{
			return SNew(STextBlock).Text(MoveTemp(Text)).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground());
		}

		TSharedRef<SWidget> AgenWindowRow(const FString& Label, TSharedRef<SWidget> Content)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(130.0f)[SNew(STextBlock).Text(AgenWindowText(Label))]]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)[Content];
		}

		/** The newer version of AgenUnLink that is out; empty when there is none. */
		FString AgenWindowNewer()
		{
			static const FString Installed = []
			{
				const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("AgenUnLink"));
				return Plugin.IsValid() ? Plugin->GetDescriptor().VersionName : FString();
			}();
			return FVersionCheck::Get().NewerPlugin(Installed);
		}

		/** What the update button says, and its tooltip. */
		TPair<FString, FString> AgenWindowUpdateTexts()
		{
			FPluginUpdate& Update = FPluginUpdate::Get();
			const FString Name = TEXT("AgenUnLink ") + AgenWindowNewer();
			if (!Update.CanUpdate())
			{
				return { Name + TEXT(" is out"), TEXT("Opens the download page in your browser. This copy did not come from the installer, so it is yours to update.") };
			}
			switch (Update.State())
			{
			case FPluginUpdate::EState::Loading: return { TEXT("Downloading ") + Name + TEXT("..."), TEXT("You can go on working.") };
			case FPluginUpdate::EState::Ready: return { TEXT("Restart Unreal to update"), Name + TEXT(" is downloaded. This closes Unreal, asks about unsaved work, and opens your project again. Or go on working: it is installed when you close Unreal.") };
			case FPluginUpdate::EState::Failed: return { TEXT("Update failed. Try again"), Update.Problem() };
			default: return { TEXT("Update to ") + Name, TEXT("Downloads it from GitHub. It is installed when Unreal closes.") };
			}
		}

		/** Whether a newer version of the terminal's CLI is out. */
		bool AgenWindowCliIsOld()
		{
			for (const EProgram Program : AiPrograms())
			{
				if (ProviderIdOf(Program) == CliProviderOrDefault(UAgenUnLinkSettings::Get()->CliProviderId).Id)
				{
					const EAge Age = FVersionCheck::Get().For(Program).Age;
					return Age == EAge::Slightly || Age == EAge::Clearly;
				}
			}
			return false;
		}

		FText AgenWindowResolved(const FString& ProviderId)
		{
			FString Error;
			const FString Exe = ResolveCliExe(ProviderId, UAgenUnLinkSettings::Get()->PathOverrideOf(ProviderId), Error);
			return AgenWindowText(Exe.IsEmpty() ? TEXT("(not found) ") + Error : Exe);
		}
	}

	const TArray<FString>& SAgenUnLinkWindow::TabNames()
	{
		static const TArray<FString> Names = { TEXT("Terminal"), TEXT("History"), TEXT("Analysis"), TEXT("GitHub"), TEXT("Neuron"), TEXT("Settings") };
		return Names;
	}

	void SAgenUnLinkWindow::Construct(const FArguments& InArgs)
	{
		for (const FCliProviderInfo& Provider : CliProviders())
		{
			ProviderIds.Add(MakeShared<FString>(Provider.Id));
		}

		const TSharedRef<SSegmentedControl<int32>> Tabs = SNew(SSegmentedControl<int32>)
			.Value_Lambda([this] { return Switcher.IsValid() ? Switcher->GetActiveWidgetIndex() : 0; })
			.OnValueChanged_Lambda([this](int32 Index) { ShowTab(Index); });
		SAssignNew(Switcher, SWidgetSwitcher);
		for (int32 Index = 0; Index < TabNames().Num(); ++Index)
		{
			Tabs->AddSlot(Index).Text(TAttribute<FText>::CreateLambda([this, Index] { return AgenWindowText(Index == 0 && FirstPage.IsValid() && FirstPage->GetActiveWidgetIndex() == 2 ? FString(TEXT("Chat")) : TabNames()[Index]); }));
			TSharedRef<SWidget> Page = Index == 0 ? MakeTerminal() : Index == TabNames().Num() - 1 ? MakeSettings()
				: Index == 1 ? StaticCastSharedRef<SWidget>(SNew(SHistoryView).OnResumed_Lambda([this]
				{
					ShowTab(0);
					ShowTerminal();
					FSlateApplication::Get().SetKeyboardFocus(TerminalView, EFocusCause::SetDirectly);
				}))
				: Index == 2 ? StaticCastSharedRef<SWidget>(SNew(SAnalysisView))
				: Index == 3 ? StaticCastSharedRef<SWidget>(SNew(SGitHubView).OnOpenSetup_Lambda([this] { ShowTab(0); ShowSetup(true); }))
				: StaticCastSharedRef<SWidget>(SNew(SNeuronView));
			Switcher->AddSlot()[Page];
		}

		ChildSlot
		[
			SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(4.0f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.0f)[Tabs]
					+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)
					[
						SNew(SButton)
						.Visibility_Lambda([] { return AgenWindowNewer().IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible; })
						.IsEnabled_Lambda([] { return FPluginUpdate::Get().State() != FPluginUpdate::EState::Loading; })
						.Text_Lambda([] { return AgenWindowText(AgenWindowUpdateTexts().Key); })
						.ToolTipText_Lambda([] { return AgenWindowText(AgenWindowUpdateTexts().Value); })
						.OnClicked_Lambda([]
						{
							FPluginUpdate& Update = FPluginUpdate::Get();
							if (!Update.CanUpdate())
							{
								FPlatformProcess::LaunchURL(TEXT("https://github.com/HardikBasera/AgenUnLink/releases/latest"), nullptr, nullptr);
							}
							else if (Update.State() == FPluginUpdate::EState::Ready)
							{
								Update.RestartEditor();
							}
							else
							{
								Update.Begin();
							}
							return FReply::Handled();
						})
					]
				]
				+ SVerticalBox::Slot().FillHeight(1.0f)[Switcher.ToSharedRef()]
			]
		];

		ChangedHandle = FTerminalSession::Get().OnChanged.AddLambda([this] { RefreshBanners(); });
		RefreshBanners();
		ShowTab(UAgenUnLinkSettings::Get()->SelectedTab, false);
	}

	SAgenUnLinkWindow::~SAgenUnLinkWindow()
	{
		FTerminalSession::Get().OnChanged.Remove(ChangedHandle);
	}

	void SAgenUnLinkWindow::ShowTab(int32 Index, bool bRemember)
	{
		Index = FMath::Clamp(Index, 0, TabNames().Num() - 1);
		Switcher->SetActiveWidgetIndex(Index);
		if (bRemember)
		{
			UAgenUnLinkSettings::Get()->SelectedTab = Index;
			UAgenUnLinkSettings::Get()->SaveConfig();
		}
	}

	void SAgenUnLinkWindow::ShowSetup(bool bShow)
	{
		FirstPage->SetActiveWidgetIndex(bShow ? 1 : FChatSession::Get().IsChatView() ? 2 : 0);
	}

	void SAgenUnLinkWindow::ShowTerminal()
	{
		FirstPage->SetActiveWidgetIndex(0);
	}

	TSharedRef<SWidget> SAgenUnLinkWindow::MakeProviderPicker()
	{
		const auto Name = [](const FString& Id) { return AgenWindowText(CliProviderOrDefault(Id).DisplayName); };
		return SNew(SComboBox<TSharedPtr<FString>>)
			.OptionsSource(&ProviderIds)
			.OnGenerateWidget_Lambda([Name](TSharedPtr<FString> Id) { return SNew(STextBlock).Text(Name(*Id)); })
			.OnSelectionChanged_Lambda([](TSharedPtr<FString> Id, ESelectInfo::Type)
			{
				if (Id.IsValid())
				{
					UAgenUnLinkSettings::Get()->CliProviderId = *Id;
					UAgenUnLinkSettings::Get()->SaveConfig();
				}
			})
			[
				SNew(STextBlock).Text_Lambda([Name] { return Name(UAgenUnLinkSettings::Get()->CliProviderId); })
			];
	}

	TSharedRef<SWidget> SAgenUnLinkWindow::MakeTerminal()
	{
		FTerminalSession& Session = FTerminalSession::Get();
		const auto IsActive = [] { const ETerminalState State = FTerminalSession::Get().State(); return State == ETerminalState::Connected || State == ETerminalState::Starting; };
		const auto Focus = [this] { FSlateApplication::Get().SetKeyboardFocus(TerminalView, EFocusCause::SetDirectly); };
		const auto Button = [](TAttribute<FText> Text, TAttribute<bool> Enabled, TFunction<void()> Click)
		{
			return SNew(SButton).Text(MoveTemp(Text)).IsEnabled(MoveTemp(Enabled)).OnClicked_Lambda([Click] { Click(); return FReply::Handled(); });
		};

		const TSharedRef<SWidget> Toolbar = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				Button(TAttribute<FText>::CreateLambda([] { return AgenWindowText(FTerminalSession::Get().State() == ETerminalState::Connected ? TEXT("Running") : TEXT("Start session")); }),
					TAttribute<bool>::CreateLambda([IsActive] { return !IsActive(); }), [Focus] { FTerminalSession::Get().Start(); Focus(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)[Button(AgenWindowText(TEXT("Restart")), true, [Focus] { FTerminalSession::Get().Restart(); Focus(); })]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)[Button(AgenWindowText(TEXT("Stop")), TAttribute<bool>::CreateLambda(IsActive), [] { FTerminalSession::Get().Stop(); })]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 4, 0)[MakeProviderPicker()]
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
			[
				SNew(SButton).Text(AgenWindowText(TEXT("Back to chat"))).OnClicked_Lambda([this] { ShowSetup(false); return FReply::Handled(); })
				.Visibility_Lambda([] { return FChatSession::Get().IsChatView() ? EVisibility::Visible : EVisibility::Collapsed; })
			]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				AgenWindowHint(TAttribute<FText>::CreateLambda([IsActive]
				{
					const bool bOther = IsActive() && FTerminalSession::Get().ProviderId() != CliProviderOrDefault(UAgenUnLinkSettings::Get()->CliProviderId).Id;
					return bOther ? AgenWindowText(TEXT("Restart to apply")) : AgenWindowCliIsOld() ? AgenWindowText(TEXT("Update available: see Settings")) : FText::GetEmpty();
				}))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)
			[
				SNew(STextBlock).Text_Lambda([] { return AgenWindowText(TEXT("status: ") + FTerminalSession::Get().StatusText()); })
			];

		SAssignNew(TerminalView, STerminalView, Session);
		TerminalView->SetFontSize(UAgenUnLinkSettings::Get()->TerminalFontSize);
		const TSharedRef<SWidget> Terminal = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)[Toolbar]
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(Banners, SVerticalBox)]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SOverlay)
				+ SOverlay::Slot()[TerminalView.ToSharedRef()]
				+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					SNew(STextBlock).ColorAndOpacity(FLinearColor(0.6f, 0.6f, 0.6f)).Justification(ETextJustify::Center)
					.Visibility_Lambda([] { return FTerminalSession::Get().State() == ETerminalState::Idle ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					.Text_Lambda([] { return AgenWindowText(TEXT("Click Start session to run ") + CliProviderOrDefault(UAgenUnLinkSettings::Get()->CliProviderId).DisplayName + TEXT(" here, in the folder of this project.")); })
				]
			];

		// The setup list comes by itself when something needed is missing, once. Later it is the user's choice.
		RegisterActiveTimer(0.25f, FWidgetActiveTimerDelegate::CreateLambda([this, IsActive](double, float)
		{
			FSetupState& Setup = FSetupState::Get();
			const FSetupSnapshot Seen = Setup.Snapshot();
			if (Seen.Round == 0)
			{
				Setup.Watch(SSetupView::PathOverrides());
				return EActiveTimerReturnType::Continue;
			}
			if (!Seen.IsReady() && !IsActive())
			{
				ShowSetup(true);
			}
			return EActiveTimerReturnType::Stop;
		}));
		// Starting the AI uses the user's account, so only for somebody who looks at the page.
		const bool bMayStart = !FApp::IsUnattended() && !FParse::Param(FCommandLine::Get(), TEXT("AgenUnLinkNoAutoStart"));
		SAssignNew(FirstPage, SWidgetSwitcher)
			+ SWidgetSwitcher::Slot()[Terminal]
			+ SWidgetSwitcher::Slot()
			[
				SNew(SSetupView)
				.OnStart_Lambda([this, Focus]
				{
					ShowSetup(false);
					if (FChatSession::Get().IsChatView())
					{
						if (FChatSession::Get().Model().Phase == TEXT("offline"))
						{
							FChatSession::Get().Retry();
						}
						ChatView->FocusInput();
						return;
					}
					FTerminalSession::Get().Start();
					Focus();
				})
				.OnClose_Lambda([this] { ShowSetup(false); })
			]
			+ SWidgetSwitcher::Slot()[SAssignNew(ChatView, SChatView).bAutoStart(bMayStart).OnOpenSetup_Lambda([this] { ShowSetup(true); })];
		ShowSetup(false);
		return FirstPage.ToSharedRef();
	}

	void SAgenUnLinkWindow::RefreshBanners()
	{
		FTerminalSession& Session = FTerminalSession::Get();
		TArray<FString> Texts;
		for (const FPrereqIssue& Issue : Session.Issues())
		{
			Texts.Add(Issue.Message + TEXT("\n") + Issue.FixHint);
		}
		if (Texts.IsEmpty() && !Session.ErrorText().IsEmpty())
		{
			Texts.Add(TEXT("Could not start the session: ") + Session.ErrorText());
		}
		if (!Session.McpProblem().IsEmpty())
		{
			Texts.Add(TEXT("Unreal tools NOT loaded: the CLI runs without the agen_* tools, so it cannot see or edit the editor (") + Session.McpProblem() + TEXT("). Fix it, then restart the session."));
		}
		// Output changes the session many times a second; the banners seldom change.
		const FString State = FString::Join(Texts, TEXT("\x1"));
		if (State == BannerState)
		{
			return;
		}
		BannerState = State;
		Banners->ClearChildren();
		const bool bSetupHelps = !Session.Issues().IsEmpty();
		for (const FString& Text : Texts)
		{
			Banners->AddSlot().AutoHeight().Padding(0, 0, 0, 4)
			[
				SNew(SBorder).BorderImage(FAppStyle::GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(0.16f, 0.03f, 0.02f)).Padding(8.0f)
				[
					SNew(STextBlock).Text(AgenWindowText(Text)).AutoWrapText(true).ColorAndOpacity(FLinearColor(1.0f, 0.85f, 0.8f))
				]
			];
		}
		if (bSetupHelps)
		{
			Banners->AddSlot().AutoHeight().HAlign(HAlign_Left).Padding(0, 0, 0, 4)
			[
				SNew(SButton).Text(AgenWindowText(TEXT("Open Setup"))).OnClicked_Lambda([this] { ShowSetup(true); return FReply::Handled(); })
			];
		}
	}

	TSharedRef<SWidget> SAgenUnLinkWindow::MakeSettings()
	{
		UAgenUnLinkSettings* Settings = UAgenUnLinkSettings::Get();
		const TSharedRef<SScrollBox> Page = SNew(SScrollBox);
		const auto Add = [&Page](TSharedRef<SWidget> Widget, float Above = 2.0f) { Page->AddSlot().Padding(4, Above, 4, 2)[Widget]; };

		Add(AgenWindowHeading(TEXT("View")));
		for (const bool bChat : { true, false })
		{
			Add(SNew(SCheckBox).Style(FAppStyle::Get(), "RadioButton")
				.IsChecked_Lambda([bChat] { return FChatSession::Get().IsChatView() == bChat ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this, bChat](ECheckBoxState) { FChatSession::Get().SetChatView(bChat); ShowSetup(false); })
				[
					SNew(STextBlock).Text(AgenWindowText(bChat ? TEXT("Chat: simple, best if you're new to AI tools") : TEXT("Terminal: the full command line, with every feature")))
				]);
		}
		Add(AgenWindowHint(AgenWindowText(TEXT("You can switch back at any time. Pick Claude, ChatGPT or Gemini in the chat's model menu."))));

		Add(AgenWindowHeading(TEXT("Setup")), 12.0f);
		Add(SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth()
		[
			SNew(SButton).Text(AgenWindowText(TEXT("Open Setup"))).OnClicked_Lambda([this] { ShowTab(0); ShowSetup(true); return FReply::Handled(); })
		]);
		Add(AgenWindowHint(AgenWindowText(TEXT("Install or check Node.js, Claude, ChatGPT, Gemini and the GitHub CLI."))));

		Add(AgenWindowHeading(TEXT("Terminal")), 12.0f);
		Add(AgenWindowRow(TEXT("CLI"), SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth()[MakeProviderPicker()]));
		Add(AgenWindowHint(AgenWindowText(TEXT("Restart the terminal session to apply a new CLI."))));
		const TSharedRef<SWidget> Newer = AgenWindowHint(AgenWindowText(TEXT("Update available. Open Setup to get it.")));
		Newer->SetVisibility(TAttribute<EVisibility>::CreateLambda([] { return AgenWindowCliIsOld() ? EVisibility::Visible : EVisibility::Collapsed; }));
		Add(Newer);
		Add(AgenWindowRow(TEXT("Font size"), SNew(SBox).HAlign(HAlign_Left).WidthOverride(120.0f)
		[
			SNew(SSpinBox<int32>).MinValue(8).MaxValue(28).Value_Lambda([Settings] { return Settings->TerminalFontSize; })
			.OnValueChanged_Lambda([this, Settings](int32 Size) { Settings->TerminalFontSize = Size; TerminalView->SetFontSize(Size); })
			.OnValueCommitted_Lambda([Settings](int32, ETextCommit::Type) { Settings->SaveConfig(); })
		]));

		Add(AgenWindowHeading(TEXT("Bridge server")), 12.0f);
		Add(AgenWindowRow(TEXT("Status"), SNew(STextBlock).Text_Lambda([] { return AgenWindowText(FAgenBridgeServer::Get().StatusText()); })));
		Add(AgenWindowRow(TEXT("Port"), SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox).WidthOverride(120.0f)
				[
					SNew(SSpinBox<int32>).MinValue(1).MaxValue(65535).Value_Lambda([Settings] { return Settings->BridgePort; })
					.OnValueChanged_Lambda([Settings](int32 Port) { Settings->BridgePort = Port; })
					.OnValueCommitted_Lambda([Settings](int32, ETextCommit::Type) { Settings->SaveConfig(); })
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
			[
				SNew(SButton).Text(AgenWindowText(TEXT("Restart bridge"))).OnClicked_Lambda([] { RestartBridge(); return FReply::Handled(); })
			]));
		Add(AgenWindowHint(AgenWindowText(TEXT("Click Restart bridge to use a new port, then restart the terminal session. If the port is taken, the next free one is used."))));

		Add(AgenWindowHeading(TEXT("MCP server")), 12.0f);
		const FString McpServer = DefaultMcpServerJs();
		Add(AgenWindowHint(AgenWindowText(FPaths::FileExists(McpServer) ? McpServer : TEXT("(missing) ") + McpServer)));

		for (const FCliProviderInfo& Provider : CliProviders())
		{
			const FString Id = Provider.Id;
			const TSharedRef<STextBlock> Resolved = SNew(STextBlock).AutoWrapText(true).Text(AgenWindowResolved(Id));
			const auto SetPath = [Settings, Id, Resolved](const FString& Path)
			{
				Settings->PathOverrideOf(Id) = Path.TrimStartAndEnd();
				Settings->SaveConfig();
				Resolved->SetText(AgenWindowResolved(Id));
			};
			Add(AgenWindowHeading(Provider.SettingsHeading), 12.0f);
			Add(AgenWindowRow(TEXT("Resolved"), Resolved));
			Add(AgenWindowRow(TEXT("Override"), SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SEditableTextBox).Text_Lambda([Settings, Id] { return AgenWindowText(Settings->PathOverrideOf(Id)); })
					.OnTextCommitted_Lambda([SetPath](const FText& Text, ETextCommit::Type) { SetPath(Text.ToString()); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)
				[
					SNew(SButton).Text(AgenWindowText(TEXT("Browse"))).OnClicked_Lambda([SetPath, Exe = Provider.ExeFileName]
					{
						TArray<FString> Files;
						IDesktopPlatform* Desktop = FDesktopPlatformModule::Get();
						if (Desktop != nullptr && Desktop->OpenFileDialog(FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr),
							TEXT("Select ") + Exe, FString(), Exe, TEXT("Programs (*.exe)|*.exe"), EFileDialogFlags::None, Files) && Files.Num() > 0)
						{
							SetPath(FPaths::ConvertRelativePathToFull(Files[0]));
						}
						return FReply::Handled();
					})
				]));
			Add(AgenWindowHint(AgenWindowText(Provider.AutoDetectHint)));
		}

		Add(AgenWindowHeading(TEXT("Code execution")), 12.0f);
		Add(SNew(SCheckBox)
			.IsChecked_Lambda([Settings] { return Settings->bAllowCodeExecution ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
			.OnCheckStateChanged_Lambda([Settings](ECheckBoxState State) { Settings->bAllowCodeExecution = State == ECheckBoxState::Checked; Settings->SaveConfig(); })
			[SNew(STextBlock).Text(AgenWindowText(TEXT("Allow code execution (agen_execute_code)")))]);
		Add(AgenWindowHint(TAttribute<FText>::CreateLambda([Settings]
		{
			return AgenWindowText(Settings->bAllowCodeExecution
				? TEXT("On: the CLI can run any Python code inside this editor. Use it only for sessions you trust, and turn it off when you are done.")
				: TEXT("Off: agen_execute_code returns a 'disabled' error. Enable it only when you need it."));
		})));
		return Page;
	}

	void RegisterAgenUnLinkTab()
	{
		AgenWindowStyle = MakeShared<FSlateStyleSet>(AgenWindowStyleName);
		const FString Icon = PluginDir() / TEXT("Resources/Icon128.png");
		AgenWindowStyle->Set("AgenUnLink.Icon", new FSlateImageBrush(Icon, FVector2D(20, 20)));
		AgenWindowStyle->Set("AgenUnLink.Icon.Small", new FSlateImageBrush(Icon, FVector2D(16, 16)));
		FSlateStyleRegistry::RegisterSlateStyle(*AgenWindowStyle);

		FGlobalTabmanager::Get()->RegisterNomadTabSpawner(AgenWindowTabId, FOnSpawnTab::CreateLambda([](const FSpawnTabArgs&)
		{
			const TSharedRef<SAgenUnLinkWindow> Window = SNew(SAgenUnLinkWindow);
			AgenWindowCurrent = Window;
			return SNew(SDockTab).TabRole(ETabRole::NomadTab)[SNew(SBox).MinDesiredWidth(420.0f).MinDesiredHeight(360.0f)[Window]];
		}))
		.SetDisplayName(AgenWindowText(TEXT("AgenUnLink")))
		.SetIcon(AgenWindowIcon())
		.SetMenuType(ETabSpawnerMenuType::Hidden);
		FGlobalTabmanager::Get()->RegisterDefaultTabWindowSize(AgenWindowTabId, FVector2D(900, 640));

		UToolMenus::RegisterStartupCallback(FSimpleMulticastDelegate::FDelegate::CreateLambda([]
		{
			FToolMenuOwnerScoped Owner("AgenUnLink");
			UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Window")->FindOrAddSection("AgenUnLink").AddMenuEntry("AgenUnLink",
				AgenWindowText(TEXT("AgenUnLink")), AgenWindowText(TEXT("Your AI command line, connected to this editor.")),
				AgenWindowIcon(), FUIAction(FExecuteAction::CreateLambda([] { OpenAgenUnLinkTab(); })));
			UToolMenus::Get()->ExtendMenu("LevelEditor.MainMenu.Window")->FindOrAddSection("AgenUnLink").AddMenuEntry("AgenUnLinkSetup",
				AgenWindowText(TEXT("AgenUnLink Setup")), AgenWindowText(TEXT("Install or check the programs that AgenUnLink needs.")),
				AgenWindowIcon(), FUIAction(FExecuteAction::CreateLambda([] { OpenAgenUnLinkSetup(); })));
			FToolMenuEntry Button = FToolMenuEntry::InitToolBarButton("AgenUnLink", FUIAction(FExecuteAction::CreateLambda([] { OpenAgenUnLinkTab(); })),
				AgenWindowText(TEXT("AgenUnLink")), AgenWindowText(TEXT("Your AI command line, connected to this editor.")), AgenWindowIcon());
			Button.StyleNameOverride = "CalloutToolbar";   // with its name beside the icon
			UToolMenus::Get()->ExtendMenu("LevelEditor.LevelEditorToolBar.User")->FindOrAddSection("AgenUnLink").AddEntry(Button);
		}));
	}

	void UnregisterAgenUnLinkTab()
	{
		if (UToolMenus* Menus = UToolMenus::TryGet())
		{
			Menus->UnregisterOwnerByName("AgenUnLink");
		}
		if (FSlateApplication::IsInitialized())
		{
			FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(AgenWindowTabId);
		}
		if (AgenWindowStyle.IsValid())
		{
			FSlateStyleRegistry::UnRegisterSlateStyle(*AgenWindowStyle);
			AgenWindowStyle.Reset();
		}
	}

	void OpenAgenUnLinkTab(int32 TabIndex)
	{
		FGlobalTabmanager::Get()->TryInvokeTab(AgenWindowTabId);
		const TSharedPtr<SAgenUnLinkWindow> Window = AgenWindowCurrent.Pin();
		if (Window.IsValid() && TabIndex >= 0)
		{
			Window->ShowTab(TabIndex);
		}
	}

	void OpenAgenUnLinkSetup()
	{
		OpenAgenUnLinkTab(0);
		if (const TSharedPtr<SAgenUnLinkWindow> Window = AgenWindowCurrent.Pin())
		{
			Window->ShowSetup(true);
		}
	}

	void OpenAgenUnLinkTabOnce()
	{
		UAgenUnLinkSettings* Settings = UAgenUnLinkSettings::Get();
		if (Settings->bOpenedOnce || FApp::IsUnattended())
		{
			return;
		}
		Settings->bOpenedOnce = true;
		Settings->SaveConfig();
		OpenAgenUnLinkTab();
	}

	bool SaveAgenUnLinkTabPicture(const FString& Path)
	{
		const TSharedPtr<SAgenUnLinkWindow> Window = AgenWindowCurrent.Pin();
		TArray<FColor> Pixels;
		FIntVector Size = FIntVector::ZeroValue;
		if (!Window.IsValid() || !FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(), Pixels, Size))
		{
			return false;
		}
		for (FColor& Pixel : Pixels)
		{
			Pixel.A = 255;
		}
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Png);
		return FFileHelper::SaveArrayToFile(Png, *Path);
	}
}
