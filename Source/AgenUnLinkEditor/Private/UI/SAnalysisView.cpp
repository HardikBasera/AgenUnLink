#include "UI/SAnalysisView.h"
#include "AgenUnLinkPaths.h"
#include "Analysis/AnalysisModel.h"
#include "Analysis/AuditRules.h"
#include "Analysis/FixTypes.h"
#include "Analysis/PerfRecorder.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "FileHelpers.h"
#include "HAL/IConsoleManager.h"
#include "ISettingsModule.h"
#include "Misc/MessageDialog.h"
#include "Misc/ScopedSlowTask.h"
#include "Modules/ModuleManager.h"
#include "Ops/OpsCommon.h"
#include "Styling/AppStyle.h"
#include "UI/UiFont.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SHyperlink.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace AgenUnLink
{
	namespace
	{
		/** An open group shows this many rows; its tick still counts for all. */
		constexpr int32 AnaViewMaxRows = 200;

		FText AnaViewText(const FString& Text)
		{
			return FText::FromString(Text);
		}

		FSlateColor AnaViewColor(const FString& Severity)
		{
			return Severity == TEXT("critical") ? FSlateColor(FLinearColor(FColor(0xE0, 0x6C, 0x6C))) : Severity == TEXT("warn") ? FSlateColor(FLinearColor(FColor(0xE2, 0xB1, 0x4E)))
				: Severity == TEXT("ok") ? FSlateColor(FLinearColor(FColor(0x7C, 0xC6, 0x8B))) : FSlateColor::UseSubduedForeground();
		}

		TSharedRef<STextBlock> AnaViewLabel(const FString& Text, const FSlateColor& Color = FSlateColor::UseForeground())
		{
			return SNew(STextBlock).Text(AnaViewText(Text)).AutoWrapText(true).ColorAndOpacity(Color);
		}

		TSharedRef<STextBlock> AnaViewSmall(const FString& Text, const FSlateColor& Color = FSlateColor::UseSubduedForeground())
		{
			return SNew(STextBlock).Text(AnaViewText(Text)).TextStyle(&UiTextStyle("SmallText")).ColorAndOpacity(Color);
		}

		TSharedRef<SWidget> AnaViewDot(const FString& Severity)
		{
			return SNew(SBox).WidthOverride(14.0f)[SNew(STextBlock).Text(AnaViewText(TEXT("\u25CF"))).ColorAndOpacity(AnaViewColor(Severity)).ToolTipText(AnaViewText(Severity))];
		}

		TSharedRef<SWidget> AnaViewHeading(const FString& Text)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(STextBlock).Text(AnaViewText(Text)).TextStyle(&UiTextStyle("SmallText.Subdued"))]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(8, 0, 0, 0)[SNew(SSeparator).Thickness(1.0f)];
		}

		TSharedRef<SWidget> AnaViewPerfRow(const FString& Name, const TArray<FString>& Cells, bool bHead)
		{
			const TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
			const FSlateColor Color = bHead ? FSlateColor::UseSubduedForeground() : FSlateColor::UseForeground();
			Row->AddSlot().AutoWidth()[SNew(SBox).WidthOverride(170.0f)[AnaViewSmall(Name, Color)]];
			for (const FString& Cell : Cells)
			{
				Row->AddSlot().AutoWidth()[SNew(SBox).WidthOverride(90.0f).HAlign(HAlign_Right)[AnaViewSmall(Cell, Color)]];
			}
			return Row;
		}

		const TCHAR* AnaViewCounterName(EPerfCounter Counter)
		{
			static const TCHAR* Names[PerfCounterCount] = { TEXT("Frame (ms)"), TEXT("Game thread (ms)"), TEXT("Render thread (ms)"), TEXT("GPU (ms)"), TEXT("Draw calls"), TEXT("Triangles"), TEXT("Memory in use (MB)") };
			return Names[int32(Counter)];
		}

		/** Empty, or why the level could not be checked. */
		FString AnaViewAnalyze()
		{
			FString Error;
			UWorld* World = RequireEditWorld(TEXT("The analysis"), Error);
			if (World != nullptr)
			{
				FScopedSlowTask Task(1.0f, AnaViewText(TEXT("Checking the level and its assets\u2026")));
				Task.MakeDialogDelayed(0.5f);
				Task.EnterProgressFrame(1.0f);
				FAnalysisModel::Get().Analyze(*World);
			}
			return Error;
		}

		FAutoConsoleCommand AnaViewAnalyzeCommand(TEXT("AgenUnLink.Analyze"), TEXT("Checks the open level and its assets and shows the findings on the Analysis page."),
			FConsoleCommandDelegate::CreateLambda([]
			{
				const FString Error = AnaViewAnalyze();
				if (!Error.IsEmpty())
				{
					UE_LOG(LogTemp, Warning, TEXT("%s"), *Error);
				}
			}));
		FAutoConsoleCommand AnaViewRecordCommand(TEXT("AgenUnLink.RecordPerformance"), TEXT("AgenUnLink.RecordPerformance [frames]: plays the level, records its performance and shows the result on the Analysis page."),
			FConsoleCommandWithArgsDelegate::CreateLambda([](const TArray<FString>& Args)
			{
				FJsonObject Params;
				Params.SetNumberField(TEXT("frames"), Args.Num() > 0 ? FCString::Atoi(*Args[0]) : 300);
				const FAgenResult Result = Ops::PerfStart(Params);
				if (Result.HasError())
				{
					UE_LOG(LogTemp, Warning, TEXT("%s"), *Result.GetError());
				}
			}));
	}

	void SAnalysisView::Construct(const FArguments& InArgs)
	{
		ChildSlot
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)[MakeToolbar()]
			+ SVerticalBox::Slot().FillHeight(1.0f)
			[
				SNew(SScrollBox)
				+ SScrollBox::Slot().Padding(4.0f)[SAssignNew(FindingsBox, SBox)]
				+ SScrollBox::Slot().Padding(4, 12, 4, 8)[SAssignNew(PerfBox, SBox)]
			]
			+ SVerticalBox::Slot().AutoHeight()[MakeFixBar()]
		];
		ChangedHandle = FAnalysisModel::Get().OnChanged.AddLambda([this] { Message.Reset(); Refresh(); });
		Refresh();
		RefreshPerf();
		// Runs only while the page is on the screen.
		RegisterActiveTimer(0.25f, FWidgetActiveTimerDelegate::CreateLambda([this](double, float)
		{
			RefreshPerf();
			return EActiveTimerReturnType::Continue;
		}));
	}

	SAnalysisView::~SAnalysisView()
	{
		FAnalysisModel::Get().OnChanged.Remove(ChangedHandle);
	}

	TSharedRef<SWidget> SAnalysisView::MakeToolbar()
	{
		const TSharedRef<SSegmentedControl<int32>> Severity = SNew(SSegmentedControl<int32>)
			.Value_Lambda([this] { return int32(Filter); })
			.OnValueChanged_Lambda([this](int32 Value) { Filter = ESeverityFilter(Value); Refresh(); });
		for (int32 Index = 0; Index < 4; ++Index)
		{
			Severity->AddSlot(Index).Text(AnaViewText(SeverityFilterLabel(ESeverityFilter(Index))));
		}
		const auto TickAll = [](const TCHAR* Label, bool bTicked)
		{
			return SNew(SButton).Text(AnaViewText(Label)).IsEnabled_Lambda([] { return FAnalysisModel::Get().HasRun(); })
				.OnClicked_Lambda([bTicked] { FAnalysisModel::Get().SetAllTicked(bTicked); return FReply::Handled(); });
		};
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton").Text(AnaViewText(TEXT("Analyze Level"))).OnClicked_Lambda([this] { Analyze(); return FReply::Handled(); })]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)[Severity]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[TickAll(TEXT("Select all"), true)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4, 0)[TickAll(TEXT("Select none"), false)]
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).HAlign(HAlign_Right)
			[
				SNew(STextBlock).TextStyle(&UiTextStyle("SmallText")).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text_Lambda([] { const FAnalysisModel& Model = FAnalysisModel::Get(); return Model.HasRun() ? AnaViewText(TEXT("analyzed at ") + Model.RanAt.ToString(TEXT("%H:%M"))) : FText(); })
			];
	}

	TSharedRef<SWidget> SAnalysisView::MakeFixBar()
	{
		return SNew(SVerticalBox)
			.Visibility_Lambda([] { return FAnalysisModel::Get().HasRun() ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SVerticalBox::Slot().AutoHeight().Padding(4, 4, 4, 0)
			[
				SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(AnaViewColor(TEXT("warn")))
				.Text(AnaViewText(TEXT("Level fixes are NOT saved \u2014 Ctrl+Z takes back any of them; save the level to keep them.")))
				.Visibility_Lambda([] { return FAnalysisModel::Get().bLevelDirty ? EVisibility::Visible : EVisibility::Collapsed; })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton").IsEnabled_Lambda([] { return FAnalysisModel::Get().NumTicked() > 0; })
					.Text_Lambda([] { const int32 Num = FAnalysisModel::Get().NumTicked(); return AnaViewText(FString::Printf(TEXT("Apply %d %s"), Num, Num == 1 ? TEXT("fix") : TEXT("fixes"))); })
					.OnClicked_Lambda([this] { Apply(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
				[
					SNew(SButton).Text(AnaViewText(TEXT("Save Level"))).Visibility_Lambda([] { return FAnalysisModel::Get().bLevelDirty ? EVisibility::Visible : EVisibility::Collapsed; })
					.OnClicked_Lambda([this] { SaveLevel(); return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(8, 0)
				[
					SNew(STextBlock).TextStyle(&UiTextStyle("SmallText")).ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Text_Lambda([]
					{
						const FAnalysisModel& Model = FAnalysisModel::Get();
						return Model.NumFixed + Model.NumFailed == 0 ? FText() : AnaViewText(FString::Printf(TEXT("last time: \u2713 %d"), Model.NumFixed) + (Model.NumFailed > 0 ? FString::Printf(TEXT("  \u00B7  \u2717 %d"), Model.NumFailed) : FString()));
					})
				]
			];
	}

	void SAnalysisView::Analyze()
	{
		Message = AnaViewAnalyze();
		Refresh();
	}

	void SAnalysisView::Apply()
	{
		FAnalysisModel& Model = FAnalysisModel::Get();
		FString Error;
		UWorld* World = RequireEditWorld(TEXT("Applying fixes"), Error);
		const int32 NumPermanent = Model.NumTicked(true);
		if (World != nullptr && NumPermanent > 0 && FMessageDialog::Open(EAppMsgType::OkCancel, AnaViewText(FString::Printf(
			TEXT("%d of these fixes %s assets. They are saved at once and cannot be undone.\n\nApply them?"), NumPermanent, NumPermanent == 1 ? TEXT("changes") : TEXT("change")))) != EAppReturnType::Ok)
		{
			return;
		}
		if (World != nullptr && !Model.Apply(*World, ProjectDataDir()))
		{
			Error = TEXT("Another level is open now. Analyze it first.");
		}
		Message = Error;
		Refresh();
	}

	void SAnalysisView::SaveLevel()
	{
		if (FEditorFileUtils::SaveCurrentLevel())
		{
			Analyze();
		}
	}

	void SAnalysisView::Show(const FAuditFinding& Finding)
	{
		if (Finding.Category == TEXT("settings"))
		{
			FModuleManager::LoadModuleChecked<ISettingsModule>("Settings").ShowViewer("Project", "Engine", "Rendering");
			return;
		}
		// Does nothing for a finding about the whole level: there is no such actor.
		FJsonObject Params;
		Params.SetArrayField(TEXT("targets"), JsonStrings({ Finding.Target }));
		Ops::SetSelection(Params);
	}

	void SAnalysisView::Refresh()
	{
		const FAnalysisModel& Model = FAnalysisModel::Get();
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		if (!Message.IsEmpty())
		{
			Box->AddSlot().AutoHeight().Padding(0, 0, 0, 8)[AnaViewLabel(Message, AnaViewColor(TEXT("warn")))];
		}
		if (!Model.HasRun())
		{
			Box->AddSlot().AutoHeight()[AnaViewLabel(TEXT("Analyze the open level to see what costs performance. What can be fixed automatically gets a tick (all are ticked at first), and Apply does the ticked ones. ")
				TEXT("Level fixes can be undone and are never saved for you. Asset fixes are saved at once and are PERMANENT."), FSlateColor::UseSubduedForeground())];
		}
		else
		{
			Box->AddSlot().AutoHeight()[AnaViewSmall(Model.StatsText())];
			AddSection(*Box, TEXT("LEVEL"), Model.Level);
			AddSection(*Box, TEXT("ASSETS"), Model.Assets);
		}
		FindingsBox->SetContent(Box);
	}

	void SAnalysisView::AddSection(SVerticalBox& To, const FString& Title, const TArray<FAuditFinding>& Findings)
	{
		To.AddSlot().AutoHeight().Padding(0, 10, 0, 4)[AnaViewHeading(FString::Printf(TEXT("%s  \u00B7  %d %s"), *Title, Findings.Num(), Findings.Num() == 1 ? TEXT("finding") : TEXT("findings")))];
		bool bAny = false;
		for (const FFindingGroup& Group : GroupFindings(Findings, Filter))
		{
			if (Group.VisibleCount() > 0)
			{
				bAny = true;
				To.AddSlot().AutoHeight().Padding(0, 2)
				[
					SNew(SBorder).BorderImage(FAppStyle::GetBrush("ToolPanel.GroupBorder")).Padding(6.0f)
					[Group.Items.Num() == 1 ? MakeFinding(Findings[Group.Items[0]], false) : MakeGroup(Title, Group, Findings)]
				];
			}
		}
		if (!bAny)
		{
			To.AddSlot().AutoHeight().HAlign(HAlign_Center)[AnaViewSmall(Findings.IsEmpty() ? TEXT("nothing found") : TEXT("nothing at this severity"))];
		}
	}

	TSharedRef<SWidget> SAnalysisView::MakeTick(const TArray<FAuditFinding>& Findings)
	{
		return SNew(SBox).WidthOverride(22.0f)
		[
			SNew(SCheckBox).Visibility(Findings[0].IsAutoFixable() ? EVisibility::Visible : EVisibility::Hidden)
			.IsChecked_Lambda([Findings]
			{
				TArray<bool> Flags;
				for (const FAuditFinding& Finding : Findings)
				{
					if (Finding.IsAutoFixable())
					{
						Flags.Add(FAnalysisModel::Get().IsTicked(Finding));
					}
				}
				const EGroupCheckState State = GroupCheckState(Flags);
				return State == EGroupCheckState::Checked ? ECheckBoxState::Checked : State == EGroupCheckState::Mixed ? ECheckBoxState::Undetermined : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([Findings](ECheckBoxState State)
			{
				for (const FAuditFinding& Finding : Findings)
				{
					FAnalysisModel::Get().SetTicked(Finding, State == ECheckBoxState::Checked);
				}
			})
		];
	}

	TSharedRef<SWidget> SAnalysisView::MakeGroup(const FString& Section, const FFindingGroup& Group, const TArray<FAuditFinding>& Findings)
	{
		TArray<FAuditFinding> Shown;
		for (const int32 Index : Group.Visible)
		{
			Shown.Add(Findings[Index]);
		}
		// The ones that can be fixed first: they decide whether there is a tick.
		Shown.StableSort([](const FAuditFinding& A, const FAuditFinding& B) { return A.IsAutoFixable() && !B.IsAutoFixable(); });
		const FString Key = Section + TEXT("|") + Group.RuleId;
		const bool bOpen = OpenGroups.Contains(Key);
		const bool bPermanent = Shown[0].IsAutoFixable() && IsPermanentFix(Shown[0].FixType);
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[AnaViewDot(Group.WorstSeverity)]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[MakeTick(Shown)]
				+ SHorizontalBox::Slot().FillWidth(1.0f)
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "SimpleButton").ContentPadding(FMargin(0, 2)).HAlign(HAlign_Fill)
					.OnClicked_Lambda([this, Key]
					{
						if (OpenGroups.Remove(Key) == 0)
						{
							OpenGroups.Add(Key);
						}
						Refresh();
						return FReply::Handled();
					})
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 4, 0)[SNew(SImage).Image(FAppStyle::GetBrush(bOpen ? "TreeArrow_Expanded" : "TreeArrow_Collapsed")).ColorAndOpacity(FSlateColor::UseForeground())]
						+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)[SNew(STextBlock).Text(AnaViewText(FString::Printf(TEXT("%s  (%d)"), *Group.Title, Shown.Num())))]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8, 0)[AnaViewSmall(bPermanent ? TEXT("PERMANENT") : TEXT(""), AnaViewColor(TEXT("warn")))]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[AnaViewSmall(Group.RuleId)]
					]
				]
			];
		if (bOpen)
		{
			Box->AddSlot().AutoHeight().Padding(36, 2, 0, 4)[AnaViewLabel(Shown[0].Recommendation, FSlateColor::UseSubduedForeground())];
			for (int32 Index = 0; Index < FMath::Min(Shown.Num(), AnaViewMaxRows); ++Index)
			{
				Box->AddSlot().AutoHeight().Padding(22, 1, 0, 1)[MakeFinding(Shown[Index], true)];
			}
			if (Shown.Num() > AnaViewMaxRows)
			{
				Box->AddSlot().AutoHeight().Padding(36, 2, 0, 0)[AnaViewSmall(FString::Printf(TEXT("\u2026and %d more"), Shown.Num() - AnaViewMaxRows))];
			}
		}
		return Box;
	}

	TSharedRef<SWidget> SAnalysisView::MakeFinding(const FAuditFinding& Finding, bool bInGroup)
	{
		const TSharedRef<SHorizontalBox> Head = SNew(SHorizontalBox);
		if (!bInGroup)
		{
			Head->AddSlot().AutoWidth().VAlign(VAlign_Center)[AnaViewDot(Finding.Severity)];
		}
		Head->AddSlot().AutoWidth().VAlign(VAlign_Center)[MakeTick({ Finding })];
		Head->AddSlot().AutoWidth().VAlign(VAlign_Center)[SNew(SHyperlink).Text(AnaViewText(Finding.Target)).ToolTipText(AnaViewText(TEXT("Show it"))).OnNavigate_Lambda([this, Finding] { Show(Finding); })];
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox) + SVerticalBox::Slot().AutoHeight()[Head];
		if (bInGroup)
		{
			Head->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(10, 0, 0, 0)[AnaViewSmall(Finding.Evidence)];
		}
		else
		{
			const bool bPermanent = Finding.IsAutoFixable() && IsPermanentFix(Finding.FixType);
			Head->AddSlot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(10, 0)[AnaViewSmall(bPermanent ? TEXT("PERMANENT") : TEXT(""), AnaViewColor(TEXT("warn")))];
			Head->AddSlot().AutoWidth().VAlign(VAlign_Center)[AnaViewSmall(Finding.Id)];
			Box->AddSlot().AutoHeight().Padding(36, 2, 0, 0)[AnaViewLabel(Finding.Evidence)];
			Box->AddSlot().AutoHeight().Padding(36, 2, 0, 0)[AnaViewLabel(Finding.Recommendation, FSlateColor::UseSubduedForeground())];
		}
		if (const FString* Error = FAnalysisModel::Get().ErrorOf(Finding))
		{
			Box->AddSlot().AutoHeight().Padding(bInGroup ? 22 : 36, 2, 0, 0)[AnaViewLabel(TEXT("\u2717 ") + *Error, AnaViewColor(TEXT("critical")))];
		}
		return Box;
	}

	void SAnalysisView::RefreshPerf()
	{
		const FPerfSession& Session = FPerfRecorder::Get().Session();
		const bool bPlaying = GEditor != nullptr && GEditor->PlayWorld != nullptr;
		const int32 State = (Session.IsArmed() ? 1 : 0) + (Session.IsDone() ? 2 : 0) + (bPlaying ? 4 : 0) + (FPerfRecorder::Get().bAutoRecord ? 8 : 0) + Session.GetReport().FramesSampled * 16;
		if (State == PerfState)
		{
			return;
		}
		PerfState = State;
		const TSharedRef<SVerticalBox> Box = SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)[AnaViewHeading(TEXT("PERFORMANCE  \u00B7  PLAY MODE"))]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SCheckBox).IsChecked_Lambda([] { return FPerfRecorder::Get().bAutoRecord ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([](ECheckBoxState Ticked) { FPerfRecorder::Get().bAutoRecord = Ticked == ECheckBoxState::Checked; })
					[SNew(STextBlock).Text(AnaViewText(TEXT("Record when playing")))]
				]
				+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center).Padding(10, 0, 0, 0)
				[AnaViewSmall(FPerfRecorder::Get().bAutoRecord ? TEXT("play the level to start recording; stop playing to see the results") : TEXT("tick it, then play the level: the whole session is recorded"))]
			];
		const auto Add = [&Box](TSharedRef<SWidget> Widget, float Top = 1.0f) { Box->AddSlot().AutoHeight().Padding(0, Top, 0, 0)[Widget]; };
		if (Session.IsArmed())
		{
			if (Session.GetFramesTarget() > 0)
			{
				Add(SNew(SProgressBar).Percent_Lambda([] { const FPerfSession& Now = FPerfRecorder::Get().Session(); return TOptional<float>(float(Now.GetFramesDone()) / FMath::Max(Now.GetFramesTarget(), 1)); }), 6.0f);
			}
			Add(SNew(STextBlock).ColorAndOpacity(AnaViewColor(TEXT("critical"))).Text_Lambda([]
			{
				const FPerfSession& Now = FPerfRecorder::Get().Session();
				return AnaViewText(Now.GetFramesTarget() > 0 ? FString::Printf(TEXT("\u25CF recording \u2014 %d of %d frames"), Now.GetFramesDone(), Now.GetFramesTarget())
					: FString::Printf(TEXT("\u25CF recording \u2014 %d frames \u00B7 stop playing to finish"), Now.GetFramesDone()));
			}), 4.0f);
			if (!bPlaying)
			{
				Add(AnaViewSmall(TEXT("waiting for the level to be played\u2026")));
			}
		}
		else if (Session.IsDone())
		{
			const FPerfReport& Report = Session.GetReport();
			Add(AnaViewSmall(FString::Printf(TEXT("%d frames recorded"), Report.FramesSampled) + (Session.IsPartial() ? TEXT("  \u00B7  PARTIAL \u2014 the game was stopped early") : TEXT("")), FSlateColor::UseForeground()), 8.0f);
			Add(AnaViewPerfRow(FString(), { TEXT("min"), TEXT("avg"), TEXT("p95"), TEXT("max") }, true), 4.0f);
			for (int32 Index = 0; Index < PerfCounterCount; ++Index)
			{
				const FPerfCounterStats& Row = Report.Counters[Index];
				if (Row.bHasSamples)
				{
					const auto Show = [Index](double Value) { return EPerfCounter(Index) == EPerfCounter::Triangles ? FormatThousands(FMath::RoundToInt64(Value)) : FormatDecimal(Value); };
					Add(AnaViewPerfRow(AnaViewCounterName(EPerfCounter(Index)), { Show(Row.Min), Show(Row.Avg), Show(Row.P95), Show(Row.Max) }, false));
				}
			}
			const TArray<FPerfTopCost>& Costs = FPerfRecorder::Get().TopCosts();
			if (!Costs.IsEmpty())
			{
				Add(AnaViewSmall(TEXT("TOP CPU COST  \u00B7  average ms per frame; one can contain another")), 10.0f);
				for (const FPerfTopCost& Cost : Costs)
				{
					Add(AnaViewPerfRow(Cost.Name, { FormatDecimal(Cost.AvgMs, 3) }, false));
				}
			}
			const TArray<FPerfVerdict> Verdicts = BuildPerfVerdicts(Report, Costs.IsEmpty() ? nullptr : &Costs[0]);
			if (!Verdicts.IsEmpty())
			{
				Add(AnaViewSmall(TEXT("WHAT THIS MEANS")), 10.0f);
				Add(AnaViewLabel(PerfSummary(Verdicts)), 2.0f);
				for (const FPerfVerdict& Verdict : Verdicts)
				{
					Add(SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth()[AnaViewDot(Verdict.Severity)]
						+ SHorizontalBox::Slot().FillWidth(1.0f)[AnaViewLabel(Verdict.Text, FSlateColor::UseSubduedForeground())], 2.0f);
				}
			}
			Add(AnaViewSmall(TEXT("Numbers from the editor are only a hint \u2014 profile a packaged build on the target device for the truth.")), 8.0f);
		}
		PerfBox->SetContent(Box);
	}
}
