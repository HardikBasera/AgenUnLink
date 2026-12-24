#pragma once
#include "CoreMinimal.h"
#include "Analysis/AuditFinding.h"

namespace AgenUnLink
{
	/** Mobile/VR-biased budgets. The rule table and the perf verdicts read these; nothing else hard-codes them. */
	namespace AuditThresholds
	{
		inline constexpr int64 TriWarn = 30000;					// per mesh component, LOD0
		inline constexpr int64 TriCritical = 100000;
		inline constexpr int64 LevelTriWarn = 500000;				// whole level, non-Nanite
		inline constexpr int64 LevelTriCritical = 1200000;
		inline constexpr int64 LodlessTriWarn = 20000;
		inline constexpr int64 ComplexCollisionTriWarn = 10000;
		inline constexpr int64 MovableLightsWarn = 3;
		inline constexpr int64 MovableLightsCritical = 6;
		inline constexpr int64 ShadowedMovableLightsWarn = 2;
		inline constexpr int64 TranslucentSlotsWarn = 20;
		inline constexpr int64 SimulatingBodiesWarn = 50;
		inline constexpr int64 ShadowCascadesWarn = 3;
		inline constexpr int64 TexSizeWarn = 2048;
		inline constexpr int64 TexSizeCritical = 4096;
		inline constexpr int64 AudioInlineWarnBytes = 1000000;
	}

	enum class ERuleScope : uint8 { Level, Asset };

	/** How EvaluateRule turns one number into a severity. */
	enum class ERuleTest : uint8
	{
		Flag,		// the auditor decides a yes/no condition: Value != 0 gives Severity
		Above,		// Value > WarnThreshold gives Severity
		Classify	// Classify(Value, WarnThreshold, CriticalThreshold)
	};

	/** One row of the rule table. Every pointer is a non-null static literal ("" when there is nothing). */
	struct FRuleSpec
	{
		const TCHAR* Id;
		ERuleScope Scope;
		const TCHAR* Category;
		ERuleTest Test;
		EAuditSeverity Severity;		// Flag and Above: the severity of a finding. Classify: Warn (unused by EvaluateRule).
		int64 WarnThreshold;			// 0 for Flag
		int64 CriticalThreshold;		// 0 unless Test == Classify
		const TCHAR* FixType;			// "" when the rule has no fix
		const TCHAR* FixValue;			// "" when the rule has no fix
		const TCHAR* Title;				// group title in the Analysis tab
		const TCHAR* EvidenceFormat;	// placeholders {0}, {1}
		const TCHAR* Recommendation;
	};

	/** The 23 rules in table order: 17 level rules, then 6 asset rules. Static storage. */
	AGENUNLINKCORE_API TConstArrayView<FRuleSpec> GetAuditRules();

	/** Exact, case-sensitive match on Id; nullptr when unknown. */
	AGENUNLINKCORE_API const FRuleSpec* FindRule(const FString& Id);

	/** Severity of a finding for Value under Rule.Test, or None for "no finding". Pure. */
	AGENUNLINKCORE_API EAuditSeverity EvaluateRule(const FRuleSpec& Rule, int64 Value);

	/** N > 0 and exactly one bit set. Pure. */
	AGENUNLINKCORE_API bool IsPowerOfTwo(int32 N);

	/** Decimal digits in groups of three separated by ",": 1234567 -> "1,234,567"; "-" prefix for negatives. Pure. */
	AGENUNLINKCORE_API FString FormatThousands(int64 Value);

	/** Rule.EvidenceFormat with {N} replaced by Args[N] (Behaviour 12). Pure. */
	AGENUNLINKCORE_API FString FormatRuleEvidence(const FRuleSpec& Rule, TConstArrayView<FString> Args);

	/** A finding filled from the rule row: Id, Category, Recommendation, FixType, FixValue; Severity = AuditSeverityName(Severity); Evidence = FormatRuleEvidence(Rule, EvidenceArgs). */
	AGENUNLINKCORE_API FAuditFinding MakeFinding(const FRuleSpec& Rule, EAuditSeverity Severity, const FString& Target, TConstArrayView<FString> EvidenceArgs);
}
