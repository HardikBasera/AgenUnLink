#pragma once
#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

class FJsonObject;

namespace AgenUnLink
{
	/** None means "no finding". */
	enum class EAuditSeverity : uint8 { None = 0, Info = 1, Warn = 2, Critical = 3 };

	/** Number of findings BuildAuditReport emits when the caller passes Max <= 0. */
	inline constexpr int32 DefaultAuditMaxFindings = 200;

	/** One audit result. An empty FixType means "not auto-fixable". */
	struct FAuditFinding
	{
		FString Id;				// stable rule id, e.g. "mesh.high-poly"
		FString Severity;		// "critical" | "warn" | "info"
		FString Category;		// geometry | lighting | rendering | assets | physics | settings
		FString Target;			// actor path, asset path, level name or "Project Settings"
		FString Evidence;		// the numbers behind the verdict
		FString Recommendation;	// what to do about it
		FString FixType;		// fix type name when auto-fixable, else empty
		FString FixValue;		// suggested value for the fix (string form), else empty

		bool IsAutoFixable() const { return !FixType.IsEmpty(); }
	};

	/** "critical", "warn", "info"; "" for None or any other value. Pure. */
	AGENUNLINKCORE_API const TCHAR* AuditSeverityName(EAuditSeverity Severity);

	/** 0 for "critical", 1 for "warn", 2 for everything else. Case-sensitive. Pure. */
	AGENUNLINKCORE_API int32 AuditSeverityRank(const FString& Severity);

	/** Critical when Value >= Critical, else Warn when Value >= Warn, else None. Pure. */
	AGENUNLINKCORE_API EAuditSeverity Classify(int64 Value, int64 Warn, int64 Critical);

	/** Stable sort: rank ascending (critical, warn, the rest), then Id ascending by ordinal comparison. */
	AGENUNLINKCORE_API void SortFindings(TArray<FAuditFinding>& Findings);

	/** Nine fields in the fixed order of Behaviour 4. Never fails. */
	AGENUNLINKCORE_API TSharedRef<FJsonObject> AuditFindingToJson(const FAuditFinding& Finding);

	/** Inverse of AuditFindingToJson. False (and Out = FAuditFinding()) only when Object is not valid. */
	AGENUNLINKCORE_API bool AuditFindingFromJson(const TSharedPtr<FJsonObject>& Object, FAuditFinding& Out);

	/**
	 * Sorts Findings in place, then builds {total, critical, warnings, infos, truncated, stats?, findings}.
	 * Max <= 0 means DefaultAuditMaxFindings. Stats may be null (the key is then omitted); it is referenced, not copied.
	 */
	AGENUNLINKCORE_API TSharedRef<FJsonObject> BuildAuditReport(TArray<FAuditFinding>& Findings, int32 Max, const TSharedPtr<FJsonObject>& Stats);
}
