#pragma once

#include "Analysis/AuditFinding.h"
#include "CoreMinimal.h"

class FJsonObject;
class UWorld;

namespace AgenUnLink
{
	/** What the Analysis page shows: the findings of the last run and which fixes are ticked. Outlives the page. Game thread. */
	class AGENUNLINKEDITOR_API FAnalysisModel
	{
	public:
		static FAnalysisModel& Get();

		/** Checks the level and its assets. Everything that can be fixed is ticked. */
		void Analyze(UWorld& World);
		/** Applies the ticked fixes. What was fixed leaves the list, what failed stays with its error. False when another level is open now. */
		bool Apply(UWorld& World, const FString& LogDir);

		bool HasRun() const { return RanAt != FDateTime(); }
		bool IsTicked(const FAuditFinding& Finding) const { return Finding.IsAutoFixable() && !Unticked.Contains(KeyOf(Finding)); }
		void SetTicked(const FAuditFinding& Finding, bool bTicked);
		void SetAllTicked(bool bTicked);
		int32 NumTicked(bool bOnlyPermanent = false) const;
		/** Why the fix of this finding failed, or null. */
		const FString* ErrorOf(const FAuditFinding& Finding) const { return Errors.Find(KeyOf(Finding)); }
		/** The line with the counts. */
		FString StatsText() const;

		TArray<FAuditFinding> Level;
		TArray<FAuditFinding> Assets;
		FDateTime RanAt;                 // local time; zero = not yet
		bool bLevelDirty = false;        // a level fix has not been saved
		int32 NumFixed = 0;              // of the last Apply
		int32 NumFailed = 0;
		FSimpleMulticastDelegate OnChanged;

	private:
		static FString KeyOf(const FAuditFinding& Finding);

		FName LevelPackage;
		TSharedPtr<FJsonObject> LevelStats;
		TSharedPtr<FJsonObject> AssetStats;
		TSet<FString> Unticked;
		TMap<FString, FString> Errors;
	};
}
