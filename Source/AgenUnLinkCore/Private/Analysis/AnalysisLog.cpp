#include "Analysis/AnalysisLog.h"
#include "Dom/JsonObject.h"
#include "History/HistoryJsonl.h"
#include "Serialization/JsonSerializer.h"

namespace AgenUnLink
{
	TSharedRef<FJsonObject> FixResultToJson(const FFixResult& Result)
	{
		const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		Out->SetStringField(TEXT("type"), Result.Type);
		Out->SetStringField(TEXT("target"), Result.Target);
		Out->SetBoolField(TEXT("ok"), Result.bOk);
		Out->SetStringField(Result.bOk ? TEXT("result") : TEXT("error"), Result.Text);
		if (Result.bOk)
		{
			Out->SetBoolField(TEXT("permanent"), Result.bPermanent);
		}
		return Out;
	}

	FString AnalysisLogPath(const FString& ProjectDataDir)
	{
		return ProjectDataDir / TEXT("analysis.jsonl");
	}

	bool AppendAnalysisLog(const FString& ProjectDataDir, const FString& Source, TConstArrayView<FFixResult> Results, bool bLevelDirty, const FDateTime& NowUtc)
	{
		if (ProjectDataDir.IsEmpty())
		{
			return false;
		}
		int32 NumOk = 0;
		TArray<TSharedPtr<FJsonValue>> Fixes;
		for (const FFixResult& Result : Results)
		{
			NumOk += Result.bOk ? 1 : 0;
			Fixes.Add(MakeShared<FJsonValueObject>(FixResultToJson(Result)));
		}
		const TSharedRef<FJsonObject> Line = MakeShared<FJsonObject>();
		Line->SetStringField(TEXT("ts"), NowUtc.ToIso8601());
		Line->SetStringField(TEXT("source"), Source);
		Line->SetNumberField(TEXT("ok"), NumOk);
		Line->SetNumberField(TEXT("failed"), Results.Num() - NumOk);
		Line->SetBoolField(TEXT("levelDirty"), bLevelDirty);
		Line->SetArrayField(TEXT("fixes"), Fixes);
		FString Text;
		return FJsonSerializer::Serialize(Line, HistoryJsonl::FLineWriterFactory::Create(&Text)) && HistoryJsonl::AppendLine(AnalysisLogPath(ProjectDataDir), Text);
	}

	TArray<FConversation> ParseAnalysisLog(const FString& Text)
	{
		TArray<FConversation> Out;
		HistoryJsonl::ForEachObject(Text, [&Out](const FJsonObject& Line)
		{
			FConversation Card;
			if (!ParseHistoryTimestamp(HistoryJsonl::StringOrEmpty(Line, TEXT("ts")), Card.StartedAt))
			{
				return;
			}
			Card.Agent = HistoryAgent::Analysis;
			Card.SourceNote = HistoryJsonl::StringOrEmpty(Line, TEXT("source")) == TEXT("tab") ? TEXT("Analysis tab") : TEXT("Terminal/MCP");
			int32 NumOk = 0;
			const TArray<TSharedPtr<FJsonValue>>* Fixes = nullptr;
			if (Line.TryGetArrayField(TEXT("fixes"), Fixes))
			{
				for (const TSharedPtr<FJsonValue>& Value : *Fixes)
				{
					const TSharedPtr<FJsonObject>* Fix = nullptr;
					if (!Value.IsValid() || !Value->TryGetObject(Fix))
					{
						continue;
					}
					bool bOk = false;
					bool bPermanent = false;
					(*Fix)->TryGetBoolField(TEXT("ok"), bOk);
					(*Fix)->TryGetBoolField(TEXT("permanent"), bPermanent);
					NumOk += bOk ? 1 : 0;
					FHistoryTurn& Turn = Card.Turns.AddDefaulted_GetRef();
					Turn.Kind = EHistoryTurnKind::Action;
					Turn.ActionKind = EHistoryActionKind::Fix;
					Turn.Text = FString::Printf(TEXT("%s %s \u2192 %s%s"), bOk ? TEXT("\u2713") : TEXT("\u2717"), *HistoryJsonl::StringOrEmpty(**Fix, TEXT("type")),
						*HistoryJsonl::StringOrEmpty(**Fix, TEXT("target")), bPermanent ? TEXT("  [permanent]") : TEXT(""));
					Turn.Detail = HistoryJsonl::StringOrEmpty(**Fix, bOk ? TEXT("result") : TEXT("error"));
				}
			}
			const int32 NumFailed = Card.Turns.Num() - NumOk;
			Card.Title = FString::Printf(TEXT("Applied %d %s"), NumOk, NumOk == 1 ? TEXT("fix") : TEXT("fixes")) + (NumFailed > 0 ? FString::Printf(TEXT(", %d failed"), NumFailed) : FString());
			Out.Add(MoveTemp(Card));
		});
		return Out;
	}

	TArray<FConversation> LoadAnalysisLogFile(const FString& Path)
	{
		FString Text;
		return HistoryJsonl::ReadFile(Path, Text) ? ParseAnalysisLog(Text) : TArray<FConversation>();
	}
}
