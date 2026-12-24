#pragma once
#include "CoreMinimal.h"
#include "Analysis/AuditFinding.h"

namespace AgenUnLink
{
	/** Values are the indices of the filter popup. */
	enum class ESeverityFilter : uint8 { All = 0, Critical = 1, WarnPlus = 2, Info = 3 };

	/** "All", "Critical", "Warn+", "Info"; "" for any other value. */
	AGENUNLINKCORE_API const TCHAR* SeverityFilterLabel(ESeverityFilter Filter);

	/** Behaviour 31. Pure. */
	AGENUNLINKCORE_API bool PassesSeverityFilter(const FString& Severity, ESeverityFilter Filter);

	/** Findings that share one rule id. Indices refer to the array passed to GroupFindings. */
	struct FFindingGroup
	{
		FString RuleId;
		FString Title;
		TArray<int32> Items;		// every finding of the rule, input order; never empty
		TArray<int32> Visible;		// the members of Items that pass the filter, same order; may be empty
		FString WorstSeverity;		// over Visible: "critical", "warn" or "info"

		int32 VisibleCount() const { return Visible.Num(); }
	};

	/** Title of the rule in the rule table; the raw RuleId when the table has no such rule. */
	AGENUNLINKCORE_API FString RuleGroupTitle(const FString& RuleId);

	/** Groups in order of first occurrence (Behaviour 32). Groups whose Visible is empty are still returned. Pure. */
	AGENUNLINKCORE_API TArray<FFindingGroup> GroupFindings(TConstArrayView<FAuditFinding> Findings, ESeverityFilter Filter = ESeverityFilter::All);

	enum class EGroupCheckState : uint8 { Unchecked, Checked, Mixed };

	/** State of a group checkbox from the checked flags of its visible, fixable members (Behaviour 33). Pure. */
	AGENUNLINKCORE_API EGroupCheckState GroupCheckState(TConstArrayView<bool> CheckedFlags);
}
