#include "UI/SGitHubView.h"
#include "AgenUnLinkPaths.h"
#include "AgenUnLinkSettings.h"
#include "GitHub/GitCommands.h"
#include "GitHub/GitHubModel.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/MessageDialog.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "UI/UiFont.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/STextComboBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace AgenUnLink
{
	namespace
	{
		constexpr int32 GitViewMaxLargeFiles = 10;

		FText GitViewText(const FString& Text)
		{
			return FText::FromString(Text);
		}

		void GitViewAdd(SVerticalBox& To, TSharedRef<SWidget> Widget, float Top = 4.0f)
		{
			To.AddSlot().AutoHeight().Padding(0, Top, 0, 0)[Widget];
		}

		TSharedRef<SWidget> GitViewHeading(const FString& Text)
		{
			return SNew(STextBlock).Text(GitViewText(Text)).Font(FAppStyle::GetFontStyle("DetailsView.CategoryFontStyle"));
		}

		TSharedRef<SWidget> GitViewHint(const FString& Text)
		{
			return SNew(STextBlock).Text(GitViewText(Text)).AutoWrapText(true).ColorAndOpacity(FSlateColor::UseSubduedForeground());
		}

		TSharedRef<SWidget> GitViewRow(const FString& Label, TSharedRef<SWidget> Content)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SBox).WidthOverride(110.0f)[SNew(STextBlock).Text(GitViewText(Label))]]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)[Content];
		}

		TSharedRef<SWidget> GitViewButtons(const TArray<TSharedRef<SWidget>>& Buttons)
		{
			const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
			for (const TSharedRef<SWidget>& Button : Buttons)
			{
				Row->AddSlot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[Button];
			}
			return Row;
		}

		TSharedRef<SWidget> GitViewCheck(const FString& Label, bool& Value)
		{
			return SNew(SCheckBox).IsChecked(Value ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
				.OnCheckStateChanged_Lambda([&Value](ECheckBoxState State) { Value = State == ECheckBoxState::Checked; })
				[SNew(STextBlock).Text(GitViewText(Label))];
		}

		bool GitViewAsk(const FString& Title, const FString& Question)
		{
			return FMessageDialog::Open(EAppMsgType::OkCancel, EAppReturnType::Cancel, GitViewText(Question), GitViewText(Title)) == EAppReturnType::Ok;
		}

		FString GitViewBranch()
		{
			const FString Branch = UAgenUnLinkSettings::Get()->GitHubBranch.TrimStartAndEnd();
			return Branch.IsEmpty() ? FString(GitDefaultBranch) : Branch;
		}

		TSharedRef<SWidget> GitViewSetting(FString UAgenUnLinkSettings::* Field)
		{
			return SNew(SEditableTextBox).Text(GitViewText(UAgenUnLinkSettings::Get()->*Field))
				.OnTextCommitted_Lambda([Field](const FText& Text, ETextCommit::Type)
				{
					UAgenUnLinkSettings::Get()->*Field = Text.ToString().TrimStartAndEnd();
					UAgenUnLinkSettings::Get()->SaveConfig();
				});
		}
	}

	void SGitHubView::Construct(const FArguments& InArgs)
	{
		Model = InArgs._Model != nullptr ? InArgs._Model : &FGitHubModel::Get();
		OnOpenSetup = InArgs._OnOpenSetup;
		NewName = SanitizeRepoName(FPaths::GetCleanFilename(ProjectRoot()));
		ChildSlot[SNew(SScrollBox) + SScrollBox::Slot().Padding(0, 0, 8, 8)[SAssignNew(Page, SBox)]];
		Rebuild();
		// Runs only while the page is on the screen.
		RegisterActiveTimer(0.1f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float)
		{
			if (Model->Tick())
			{
				if (!Model->Code.IsEmpty() && Model->Code != ToldCode)
				{
					ToldCode = Model->Code;
					FPlatformApplicationMisc::ClipboardCopy(*Model->Code);
					FPlatformProcess::LaunchURL(*Model->CodeUrl, nullptr, nullptr);
				}
				Rebuild();
			}
			else if (!Model->bLoaded && !Model->IsBusy())
			{
				Model->Refresh();
			}
			return EActiveTimerReturnType::Continue;
		}));
	}

	TSharedRef<SWidget> SGitHubView::MakeButton(const FString& Text, TFunction<void()> Click, TFunction<bool()> Enabled)
	{
		return SNew(SButton).Text(GitViewText(Text))
			.IsEnabled_Lambda([this, Enabled] { return !Model->IsBusy() && (!Enabled || Enabled()); })
			.OnClicked_Lambda([Click] { Click(); return FReply::Handled(); });
	}

	void SGitHubView::Rebuild()
	{
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		GitViewAdd(*Box, GitViewHeading(TEXT("Account")), 0);
		AddAccount(*Box);
		GitViewAdd(*Box, GitViewHeading(TEXT("Repository")), 14);
		AddRepository(*Box);

		GitViewAdd(*Box, SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).AutoWrapText(true).Text_Lambda([this] { return GitViewText(Model->Status); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
			[
				SNew(SButton).Text(GitViewText(TEXT("Cancel"))).Visibility_Lambda([this] { return Model->IsBusy() && !Model->Status.IsEmpty() && Model->bLoaded ? EVisibility::Visible : EVisibility::Collapsed; })
				.OnClicked_Lambda([this] { Model->Cancel(); return FReply::Handled(); })
			], 8);
		AddTooLarge(*Box);

		if (Model->bLoaded)
		{
			AddLfs(*Box);
		}
		if (!Model->Repo.RecentCommits.IsEmpty())
		{
			GitViewAdd(*Box, GitViewHeading(TEXT("Recent commits")), 14);
			for (const FString& Commit : Model->Repo.RecentCommits)
			{
				GitViewAdd(*Box, SNew(STextBlock).Text(GitViewText(Commit)).TextStyle(&UiTextStyle("SmallText")), 2);
			}
		}
		Page->SetContent(Box);
	}

	void SGitHubView::AddAccount(SVerticalBox& To)
	{
		const FGhAccountState& Account = Model->Account;
		if (!Model->bLoaded)
		{
			GitViewAdd(To, GitViewHint(TEXT("Looking for git and the GitHub CLI\u2026")));
			return;
		}
		if (!Account.bGhInstalled)
		{
			GitViewAdd(To, GitViewHint(TEXT("The GitHub CLI isn't installed yet. Open Setup to install it, then click Check again.")));
			GitViewAdd(To, GitViewButtons({
				MakeButton(TEXT("Open Setup"), [this] { OnOpenSetup.ExecuteIfBound(); }),
				MakeButton(TEXT("Check again"), [this] { Model->Refresh(); }) }));
			return;
		}
		if (!Account.IsSignedIn())
		{
			if (!Model->Code.IsEmpty())
			{
				GitViewAdd(To, GitViewRow(TEXT("One-time code"), SNew(SEditableTextBox).IsReadOnly(true).Text(GitViewText(Model->Code)).Font(FAppStyle::GetFontStyle("HeadingMedium"))));
				GitViewAdd(To, GitViewHint(TEXT("It is already copied. Paste it into the page that has opened in your browser: ") + Model->CodeUrl));
				return;
			}
			GitViewAdd(To, GitViewHint(TEXT("Not signed in. You sign in through your browser; no password is typed into Unreal.")));
			GitViewAdd(To, GitViewButtons({
				MakeButton(TEXT("Sign in to GitHub"), [this] { ToldCode.Reset(); Model->SignIn(); }),
				MakeButton(TEXT("Check again"), [this] { Model->Refresh(); }) }));
			return;
		}
		GitViewAdd(To, GitViewRow(TEXT("Signed in as"), SNew(STextBlock).Text(GitViewText(Account.ActiveLogin))));
		TArray<TSharedRef<SWidget>> Buttons;
		if (Account.Accounts.Num() > 1)
		{
			AccountOptions.Reset();
			for (const FString& Name : Account.Accounts)
			{
				AccountOptions.Add(MakeShared<FString>(Name));
			}
			AccountPick = Account.ActiveIndex;
			Buttons.Add(SNew(STextComboBox).OptionsSource(&AccountOptions).InitiallySelectedItem(AccountOptions[AccountPick])
				.OnSelectionChanged_Lambda([this](TSharedPtr<FString> Item, ESelectInfo::Type) { AccountPick = AccountOptions.IndexOfByKey(Item); }));
			Buttons.Add(MakeButton(TEXT("Switch"), [this] { Model->SwitchAccount(*AccountOptions[AccountPick]); },
				[this] { return AccountOptions.IsValidIndex(AccountPick) && *AccountOptions[AccountPick] != Model->Account.ActiveLogin; }));
		}
		Buttons.Add(MakeButton(TEXT("Sign out"), [this]
		{
			if (GitViewAsk(TEXT("Sign out"), TEXT("Sign out of GitHub on this computer? Other programs that use the GitHub CLI are signed out too.")))
			{
				Model->SignOut();
			}
		}));
		GitViewAdd(To, GitViewButtons(Buttons));
	}

	void SGitHubView::AddRepository(SVerticalBox& To)
	{
		if (!Model->bLoaded)
		{
			return;
		}
		const FGitRepoState& Repo = Model->Repo;
		GitViewAdd(To, GitViewRow(TEXT("Local git"), SNew(STextBlock).Text(GitViewText(!Repo.bIsRepo ? FString(TEXT("not set up yet")) : FString::Printf(TEXT("yes (branch %s)"), *Repo.Branch)))));
		if (!Repo.RemoteUrl.IsEmpty())
		{
			GitViewAdd(To, GitViewRow(TEXT("Remote"), SNew(STextBlock).Text(GitViewText(Repo.RemoteUrl))));
		}
		if (!Repo.bIsRepo)
		{
			GitViewAdd(To, GitViewHint(TEXT("Linking or creating a repository also sets up git here, with a .gitignore for Unreal and a first commit of the project.")));
			if (Model->bLfsInstalled)
			{
				GitViewAdd(To, GitViewCheck(TEXT("Keep assets in Git LFS (recommended for Unreal projects)"), Model->bWantLfs));
			}
		}
		if (Model->Account.IsSignedIn())
		{
			GitViewAdd(To, SNew(SHorizontalBox) + SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SSegmentedControl<bool>).Value(bCreateNew).OnValueChanged_Lambda([this](bool bValue) { bCreateNew = bValue; Rebuild(); })
				+ SSegmentedControl<bool>::Slot(false).Text(GitViewText(TEXT("Link existing")))
				+ SSegmentedControl<bool>::Slot(true).Text(GitViewText(TEXT("Create new")))
			], 8);
			if (bCreateNew)
			{
				AddCreate(To);
			}
			else
			{
				AddLink(To);
			}
		}
		if (Repo.bIsRepo)
		{
			GitViewAdd(To, GitViewButtons({
				MakeButton(TEXT("Commit now"), [this] { Model->Commit(); }),
				MakeButton(TEXT("Push"), [this] { Push(); }, [this] { return !Model->Repo.RemoteUrl.IsEmpty(); }),
				MakeButton(TEXT("Refresh"), [this] { Model->Refresh(); }) }), 8);
		}
		AddAdvanced(To);
	}

	void SGitHubView::AddLink(SVerticalBox& To)
	{
		GitViewAdd(To, GitViewButtons({ MakeButton(TEXT("Load my repositories"), [this] { Model->LoadRepos(); }) }));
		if (!Model->Repos.IsSet())
		{
			return;
		}
		if (Model->Repos->IsEmpty())
		{
			GitViewAdd(To, GitViewHint(TEXT("No repositories found for this account.")));
			return;
		}
		RepoOptions.Reset();
		for (const FGitHubRepo& Repo : *Model->Repos)
		{
			RepoOptions.Add(MakeShared<FString>(Repo.DisplayLabel()));
		}
		RepoPick = RepoOptions.IsValidIndex(RepoPick) ? RepoPick : 0;
		GitViewAdd(To, GitViewRow(TEXT("Repository"), SNew(STextComboBox).OptionsSource(&RepoOptions).InitiallySelectedItem(RepoOptions[RepoPick])
			.OnSelectionChanged_Lambda([this](TSharedPtr<FString> Item, ESelectInfo::Type) { RepoPick = RepoOptions.IndexOfByKey(Item); })));
		GitViewAdd(To, GitViewButtons({ MakeButton(TEXT("Link this repository"), [this] { Model->Link((*Model->Repos)[RepoPick].NameWithOwner, GitViewBranch()); },
			[this] { return Model->Repos.IsSet() && Model->Repos->IsValidIndex(RepoPick); }) }));
	}

	void SGitHubView::AddCreate(SVerticalBox& To)
	{
		GitViewAdd(To, GitViewRow(TEXT("Name"), SNew(SEditableTextBox).Text(GitViewText(NewName)).OnTextChanged_Lambda([this](const FText& Text) { NewName = Text.ToString(); })));
		GitViewAdd(To, GitViewRow(TEXT("Description"), SNew(SEditableTextBox).Text(GitViewText(NewDescription)).OnTextChanged_Lambda([this](const FText& Text) { NewDescription = Text.ToString(); })));
		GitViewAdd(To, GitViewCheck(TEXT("Private"), bNewPrivate));
		GitViewAdd(To, GitViewCheck(TEXT("Push the project after creating it"), bNewPush));
		GitViewAdd(To, GitViewButtons({ MakeButton(TEXT("Create repository"), [this] { Create(); }, [this] { return !NewName.TrimStartAndEnd().IsEmpty(); }) }));
	}

	void SGitHubView::Create()
	{
		const FString Owner = Model->Account.ActiveLogin;
		const FString Repo = SanitizeRepoName(NewName);
		if (GitViewAsk(TEXT("Create GitHub repository"), FString::Printf(TEXT("Create the %s repository github.com/%s/%s%s"),
			bNewPrivate ? TEXT("PRIVATE") : TEXT("PUBLIC"), *Owner, *Repo, bNewPush ? TEXT(" and push this project to it?") : TEXT("?"))))
		{
			Model->Create(Owner, Repo, bNewPrivate, NewDescription, bNewPush, GitViewBranch());
		}
	}

	void SGitHubView::Push()
	{
		const UAgenUnLinkSettings* Settings = UAgenUnLinkSettings::Get();
		const FString Owner = Settings->GitHubOwner.TrimStartAndEnd();
		const FString Repo = Settings->GitHubRepo.TrimStartAndEnd();
		const FString Branch = GitViewBranch();
		if (Owner.IsEmpty() || Repo.IsEmpty())
		{
			Model->Status = TEXT("Link or create a repository first.");
			return;
		}
		const FString As = Model->Account.IsSignedIn() ? FString::Printf(TEXT(" as '%s'"), *Model->Account.ActiveLogin) : FString();
		if (GitViewAsk(TEXT("Push"), FString::Printf(TEXT("Push to github.com/%s/%s (branch %s)%s?"), *Owner, *Repo, *Branch, *As)))
		{
			Model->Push(Owner, Repo, Branch);
		}
	}

	void SGitHubView::AddAdvanced(SVerticalBox& To)
	{
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		GitViewAdd(*Box, GitViewRow(TEXT("Owner"), GitViewSetting(&UAgenUnLinkSettings::GitHubOwner)));
		GitViewAdd(*Box, GitViewRow(TEXT("Repository"), GitViewSetting(&UAgenUnLinkSettings::GitHubRepo)));
		GitViewAdd(*Box, GitViewRow(TEXT("Branch"), GitViewSetting(&UAgenUnLinkSettings::GitHubBranch)));
		GitViewAdd(*Box, GitViewButtons({ MakeButton(TEXT("Set up git here only"), [this] { Model->Init(GitViewBranch()); }, [this] { return !Model->Repo.bIsRepo; }) }));
		GitViewAdd(To, SNew(SExpandableArea).InitiallyCollapsed(!bAdvanced).OnAreaExpansionChanged_Lambda([this](bool bOpen) { bAdvanced = bOpen; })
			.HeaderContent()[SNew(STextBlock).Text(GitViewText(TEXT("Advanced (owner, repository and branch by hand)")))]
			.BodyContent()[SNew(SBox).Padding(8, 0, 0, 4)[Box]], 8);
	}

	void SGitHubView::AddTooLarge(SVerticalBox& To)
	{
		if (Model->TooLarge.IsEmpty())
		{
			return;
		}
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		GitViewAdd(*Box, GitViewHint(TEXT("GitHub refuses files over 100 MB that are not in Git LFS:")), 0);
		for (int32 Index = 0; Index < FMath::Min(Model->TooLarge.Num(), GitViewMaxLargeFiles); ++Index)
		{
			const FLfsFileEntry& File = Model->TooLarge[Index];
			GitViewAdd(*Box, SNew(STextBlock).AutoWrapText(true).Text(GitViewText(FString::Printf(TEXT("%s (%lld MB)"), *File.Path, File.SizeBytes / (1024 * 1024)))), 2);
		}
		if (Model->TooLarge.Num() > GitViewMaxLargeFiles)
		{
			GitViewAdd(*Box, GitViewHint(FString::Printf(TEXT("and %d more"), Model->TooLarge.Num() - GitViewMaxLargeFiles)), 2);
		}
		GitViewAdd(*Box, GitViewHint(TEXT("Git LFS takes files only from the commit in which it was set up. To move these, run in the terminal: git lfs migrate import --above=100MB. It rewrites the commits, so do it before others use the repository.")));
		GitViewAdd(*Box, GitViewButtons({
			MakeButton(TEXT("Go on all the same"), [Anyway = Model->Anyway] { Anyway(); }, [this] { return bool(Model->Anyway); }),
			MakeButton(TEXT("Leave it"), [this] { Model->TooLarge.Reset(); Model->Anyway = nullptr; Rebuild(); }) }));
		GitViewAdd(To, SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(8)[Box], 8);
	}

	void SGitHubView::AddLfs(SVerticalBox& To)
	{
		GitViewAdd(To, GitViewHeading(TEXT("Large files")), 14);
		if (!Model->bLfsInstalled)
		{
			GitViewAdd(To, GitViewHint(TEXT("Git LFS is not installed. Unreal assets are large binary files: GitHub refuses any over 100 MB that is not in Git LFS. Get it from git-lfs.com, then click Check again.")));
			GitViewAdd(To, GitViewButtons({
				MakeButton(TEXT("Open git-lfs.com"), [] { FPlatformProcess::LaunchURL(TEXT("https://git-lfs.com"), nullptr, nullptr); }),
				MakeButton(TEXT("Check again"), [this] { Model->Refresh(); }) }));
		}
		else if (Model->bUsesLfs)
		{
			GitViewAdd(To, GitViewHint(TEXT("This project keeps its assets in Git LFS. GitHub gives each account a limited amount of LFS space.")));
		}
		else if (Model->Repo.bIsRepo)
		{
			GitViewAdd(To, GitViewHint(TEXT("Git LFS is installed, but this project does not use it. GitHub refuses any file over 100 MB that is not in it.")));
			GitViewAdd(To, GitViewButtons({ MakeButton(TEXT("Set up Git LFS"), [this] { Model->SetUpLfs(); }) }));
		}
		else
		{
			GitViewAdd(To, GitViewHint(TEXT("Git LFS is installed.")));
		}
	}
}
