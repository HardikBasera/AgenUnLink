#pragma once

#include "Analysis/AuditFinding.h"
#include "Analysis/FindingGroups.h"
#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SBox;
class SVerticalBox;

namespace AgenUnLink
{
	/** The Analysis page: findings about the open level and its assets, their fixes, and the performance recorder. */
	class SAnalysisView : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SAnalysisView) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs);
		virtual ~SAnalysisView() override;

	private:
		void Analyze();
		void Apply();
		void SaveLevel();
		/** Opens what a finding is about. */
		void Show(const FAuditFinding& Finding);

		/** Builds the findings again. */
		void Refresh();
		/** Builds the performance part again. */
		void RefreshPerf();
		TSharedRef<SWidget> MakeToolbar();
		TSharedRef<SWidget> MakeFixBar();
		void AddSection(SVerticalBox& To, const FString& Title, const TArray<FAuditFinding>& Findings);
		TSharedRef<SWidget> MakeGroup(const FString& Section, const FFindingGroup& Group, const TArray<FAuditFinding>& Findings);
		TSharedRef<SWidget> MakeFinding(const FAuditFinding& Finding, bool bInGroup);
		TSharedRef<SWidget> MakeTick(const TArray<FAuditFinding>& Findings);

		ESeverityFilter Filter = ESeverityFilter::All;
		TSet<FString> OpenGroups;
		FString Message;             // why the last click did nothing
		TSharedPtr<SBox> FindingsBox;
		TSharedPtr<SBox> PerfBox;
		int32 PerfState = -1;        // what PerfBox shows
		FDelegateHandle ChangedHandle;
	};
}
