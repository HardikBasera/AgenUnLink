#include "Analysis/FindingGroups.h"
#include "Algo/Count.h"
#include "Analysis/AuditRules.h"

namespace AgenUnLink
{
	const TCHAR* SeverityFilterLabel(ESeverityFilter Filter)
	{
		switch (Filter)
		{
		case ESeverityFilter::All: return TEXT("All");
		case ESeverityFilter::Critical: return TEXT("Critical");
		case ESeverityFilter::WarnPlus: return TEXT("Warn+");
		case ESeverityFilter::Info: return TEXT("Info");
		default: return TEXT("");
		}
	}

	bool PassesSeverityFilter(const FString& Severity, ESeverityFilter Filter)
	{
		switch (Filter)
		{
		case ESeverityFilter::All: return true;
		case ESeverityFilter::Critical: return Severity.Equals(TEXT("critical"), ESearchCase::CaseSensitive);
		case ESeverityFilter::WarnPlus: return !Severity.Equals(TEXT("info"), ESearchCase::CaseSensitive);
		case ESeverityFilter::Info: return Severity.Equals(TEXT("info"), ESearchCase::CaseSensitive);
		default: return false;
		}
	}

	FString RuleGroupTitle(const FString& RuleId)
	{
		const FRuleSpec* Rule = FindRule(RuleId);
		return Rule != nullptr ? FString(Rule->Title) : RuleId;
	}

	TArray<FFindingGroup> GroupFindings(TConstArrayView<FAuditFinding> Findings, ESeverityFilter Filter)
	{
		TArray<FFindingGroup> Out;
		for (int32 Index = 0; Index < Findings.Num(); ++Index)
		{
			const FAuditFinding& Finding = Findings[Index];
			// Not a map: FString keys ignore letter case.
			FFindingGroup* Group = Out.FindByPredicate([&Finding](const FFindingGroup& Other) { return Other.RuleId.Equals(Finding.Id, ESearchCase::CaseSensitive); });
			if (Group == nullptr)
			{
				Group = &Out.AddDefaulted_GetRef();
				Group->RuleId = Finding.Id;
				Group->Title = RuleGroupTitle(Finding.Id);
				Group->WorstSeverity = AuditSeverityName(EAuditSeverity::Info);
			}
			Group->Items.Add(Index);
			if (PassesSeverityFilter(Finding.Severity, Filter))
			{
				Group->Visible.Add(Index);
				if (AuditSeverityRank(Finding.Severity) < AuditSeverityRank(Group->WorstSeverity))
				{
					Group->WorstSeverity = Finding.Severity;
				}
			}
		}
		return Out;
	}

	EGroupCheckState GroupCheckState(TConstArrayView<bool> CheckedFlags)
	{
		const int32 On = int32(Algo::Count(CheckedFlags, true));
		return On == CheckedFlags.Num() ? EGroupCheckState::Checked : On == 0 ? EGroupCheckState::Unchecked : EGroupCheckState::Mixed;
	}
}
