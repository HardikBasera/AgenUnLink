#include "Analysis/AuditFinding.h"
#include "Algo/StableSort.h"
#include "Dom/JsonObject.h"

namespace AgenUnLink
{
	const TCHAR* AuditSeverityName(EAuditSeverity Severity)
	{
		switch (Severity)
		{
		case EAuditSeverity::Critical: return TEXT("critical");
		case EAuditSeverity::Warn: return TEXT("warn");
		case EAuditSeverity::Info: return TEXT("info");
		default: return TEXT("");
		}
	}

	int32 AuditSeverityRank(const FString& Severity)
	{
		return Severity.Equals(TEXT("critical"), ESearchCase::CaseSensitive) ? 0 : Severity.Equals(TEXT("warn"), ESearchCase::CaseSensitive) ? 1 : 2;
	}

	EAuditSeverity Classify(int64 Value, int64 Warn, int64 Critical)
	{
		return Value >= Critical ? EAuditSeverity::Critical : Value >= Warn ? EAuditSeverity::Warn : EAuditSeverity::None;
	}

	void SortFindings(TArray<FAuditFinding>& Findings)
	{
		Algo::StableSort(Findings, [](const FAuditFinding& A, const FAuditFinding& B)
		{
			const int32 RankA = AuditSeverityRank(A.Severity);
			const int32 RankB = AuditSeverityRank(B.Severity);
			return RankA != RankB ? RankA < RankB : A.Id.Compare(B.Id, ESearchCase::CaseSensitive) < 0;
		});
	}

	TSharedRef<FJsonObject> AuditFindingToJson(const FAuditFinding& Finding)
	{
		const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		const auto OrNull = [&Out](const TCHAR* Key, const FString& Text)
		{
			Out->SetField(Key, Text.IsEmpty() ? TSharedPtr<FJsonValue>(MakeShared<FJsonValueNull>()) : TSharedPtr<FJsonValue>(MakeShared<FJsonValueString>(Text)));
		};
		Out->SetStringField(TEXT("id"), Finding.Id);
		Out->SetStringField(TEXT("severity"), Finding.Severity);
		Out->SetStringField(TEXT("category"), Finding.Category);
		Out->SetStringField(TEXT("target"), Finding.Target);
		Out->SetStringField(TEXT("evidence"), Finding.Evidence);
		Out->SetStringField(TEXT("recommendation"), Finding.Recommendation);
		OrNull(TEXT("fixType"), Finding.FixType);
		OrNull(TEXT("fixValue"), Finding.FixValue);
		Out->SetBoolField(TEXT("autoFixable"), Finding.IsAutoFixable());
		return Out;
	}

	bool AuditFindingFromJson(const TSharedPtr<FJsonObject>& Object, FAuditFinding& Out)
	{
		Out = FAuditFinding();
		if (!Object.IsValid())
		{
			return false;
		}
		const auto Text = [&Object](const TCHAR* Key)
		{
			const TSharedPtr<FJsonValue> Value = Object->TryGetField(FStringView(Key));
			return Value.IsValid() && Value->Type == EJson::String ? Value->AsString() : FString();
		};
		Out.Id = Text(TEXT("id"));
		Out.Severity = Text(TEXT("severity"));
		Out.Category = Text(TEXT("category"));
		Out.Target = Text(TEXT("target"));
		Out.Evidence = Text(TEXT("evidence"));
		Out.Recommendation = Text(TEXT("recommendation"));
		Out.FixType = Text(TEXT("fixType"));
		Out.FixValue = Text(TEXT("fixValue"));
		return true;
	}

	TSharedRef<FJsonObject> BuildAuditReport(TArray<FAuditFinding>& Findings, int32 Max, const TSharedPtr<FJsonObject>& Stats)
	{
		SortFindings(Findings);
		int32 Counts[3] = {};
		for (const FAuditFinding& Finding : Findings)
		{
			++Counts[AuditSeverityRank(Finding.Severity)];
		}
		const int32 Limit = Max > 0 ? Max : DefaultAuditMaxFindings;
		TArray<TSharedPtr<FJsonValue>> Shown;
		for (int32 Index = 0; Index < FMath::Min(Limit, Findings.Num()); ++Index)
		{
			Shown.Add(MakeShared<FJsonValueObject>(AuditFindingToJson(Findings[Index])));
		}
		const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetNumberField(TEXT("total"), Findings.Num());
		Out->SetNumberField(TEXT("critical"), Counts[0]);
		Out->SetNumberField(TEXT("warnings"), Counts[1]);
		Out->SetNumberField(TEXT("infos"), Counts[2]);
		Out->SetBoolField(TEXT("truncated"), Findings.Num() > Limit);
		if (Stats.IsValid())
		{
			Out->SetObjectField(TEXT("stats"), Stats);
		}
		Out->SetArrayField(TEXT("findings"), Shown);
		return Out;
	}
}
