#include "History/SessionLog.h"
#include "History/HistoryJsonl.h"
#include "Dom/JsonObject.h"

namespace AgenUnLink
{
	namespace
	{
		const TCHAR* const HistSessFileName = TEXT("sessions.jsonl");
	}

	FString SessionLogPath(const FString& ProjectDataDir)
	{
		return ProjectDataDir / HistSessFileName;
	}

	FString MakeSessionLogLine(const FString& CliId, const FDateTime& NowUtc)
	{
		const FString Timestamp = NowUtc.ToIso8601();

		FString Line;
		const TSharedRef<HistoryJsonl::FLineWriter> Writer = HistoryJsonl::FLineWriterFactory::Create(&Line);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("cli"), CliId);
		Writer->WriteValue(TEXT("ts"), Timestamp);
		Writer->WriteObjectEnd();
		Writer->Close();
		return Line;
	}

	bool AppendSessionStart(const FString& ProjectDataDir, const FString& CliId, const FDateTime& NowUtc)
	{
		// With an empty directory the path would be the bare name "sessions.jsonl", and the file would
		// be created in the process working directory.
		if (ProjectDataDir.IsEmpty())
		{
			return false;
		}
		return HistoryJsonl::AppendLine(SessionLogPath(ProjectDataDir), MakeSessionLogLine(CliId, NowUtc));
	}

	TArray<FConversation> ParseSessionLog(const FString& Text, const FString& CliId, const FString& Title)
	{
		TArray<FConversation> Result;
		HistoryJsonl::ForEachObject(Text, [&Result, &CliId, &Title](const FJsonObject& Line)
		{
			if (!HistoryJsonl::StringOrEmpty(Line, TEXT("cli")).Equals(CliId, ESearchCase::CaseSensitive))
			{
				return;
			}

			FDateTime StartedAt;
			if (!ParseHistoryTimestamp(HistoryJsonl::StringOrEmpty(Line, TEXT("ts")), StartedAt))
			{
				return;
			}

			FConversation Stub;
			Stub.Title = Title;
			Stub.StartedAt = StartedAt;
			Stub.Agent = CliId;
			Stub.bMetaOnly = true;
			Result.Add(MoveTemp(Stub));
		});
		return Result;
	}

	TArray<FConversation> LoadSessionLogFile(const FString& Path, const FString& CliId, const FString& Title)
	{
		FString Text;
		if (!HistoryJsonl::ReadFile(Path, Text))
		{
			return TArray<FConversation>();
		}
		return ParseSessionLog(Text, CliId, Title);
	}
}
