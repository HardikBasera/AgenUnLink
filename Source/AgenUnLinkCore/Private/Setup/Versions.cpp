#include "Setup/Versions.h"
#include "Misc/EngineVersion.h"
#include "Dom/JsonObject.h"
#include "Internationalization/Regex.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace AgenUnLink
{
	namespace
	{
		TSharedPtr<FJsonObject> VersionsJson(const FString& Text)
		{
			TSharedPtr<FJsonObject> Object;
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Object);
			return Object;
		}

		FString VersionsString(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
		{
			const TSharedPtr<FJsonValue> Value = Object.IsValid() ? Object->TryGetField(Field) : nullptr;
			return Value.IsValid() && Value->Type == EJson::String ? Value->AsString() : FString();
		}
	}

	TOptional<FIntVector> ParseVersion(const FString& Text)
	{
		FRegexMatcher Match(FRegexPattern(TEXT("([0-9]+)\\.([0-9]+)\\.([0-9]+)")), Text);
		if (!Match.FindNext())
		{
			return {};
		}
		FIntVector Out;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			const FString Part = Match.GetCaptureGroup(Index + 1);
			if (Part.Len() > 9)
			{
				return {};
			}
			Out[Index] = FCString::Atoi(*Part);
		}
		return Out;
	}

	int32 CompareVersions(const FIntVector& A, const FIntVector& B)
	{
		for (int32 Index = 0; Index < 3; ++Index)
		{
			if (A[Index] != B[Index])
			{
				return A[Index] < B[Index] ? -1 : 1;
			}
		}
		return 0;
	}

	EAge JudgeAge(EProgram Program, const FString& Installed, const FLatestVersion& Latest)
	{
		const TOptional<FIntVector> Have = ParseVersion(Installed);
		const TOptional<FIntVector> Stable = ParseVersion(Latest.Stable);
		TOptional<FIntVector> Newest = ParseVersion(Latest.Version);
		if (!Newest.IsSet() || (Stable.IsSet() && CompareVersions(*Stable, *Newest) > 0))
		{
			Newest = Stable;
		}
		if (!AiPrograms().Contains(Program) || !Have.IsSet() || !Newest.IsSet())
		{
			return EAge::Unknown;
		}
		if (CompareVersions(*Have, *Newest) >= 0)
		{
			return EAge::Current;
		}
		bool bClearly = false;
		if (Program == EProgram::Claude)
		{
			bClearly = Stable.IsSet() && CompareVersions(*Have, *Stable) < 0;
		}
		else if (Program == EProgram::Codex)
		{
			const TOptional<FIntVector> Needed = ParseVersion(Latest.NeededVersion);
			bClearly = (Needed.IsSet() && CompareVersions(*Have, *Needed) < 0) || Have->X < Newest->X || Newest->Y - Have->Y >= 5;
		}
		else
		{
			bClearly = Have->X < Newest->X || Have->Y < Newest->Y || Newest->Z - Have->Z >= 10;
		}
		return bClearly ? EAge::Clearly : EAge::Slightly;
	}

	FString ExactVersion(const FString& Body)
	{
		const FString Text = Body.TrimStartAndEnd();
		return Text.Len() < 100 && FRegexMatcher(FRegexPattern(TEXT("^[0-9]+\\.[0-9]+\\.[0-9]+(?:[-+][0-9A-Za-z.+-]+)?$")), Text).FindNext() ? Text : FString();
	}

	FString VersionField(const FString& Json)
	{
		return ExactVersion(VersionsString(VersionsJson(Json), TEXT("version")));
	}

	FString ReleaseVersion(const FString& Json)
	{
		FString Tag = VersionsString(VersionsJson(Json), TEXT("tag_name"));
		Tag.RemoveFromStart(TEXT("v"));
		return ExactVersion(Tag);
	}

	TArray<FString> ReleaseEngines(const FString& Json)
	{
		TArray<FString> Engines;
		const TSharedPtr<FJsonObject> Root = VersionsJson(Json);
		const TArray<TSharedPtr<FJsonValue>>* Files = nullptr;
		if (Root.IsValid() && Root->TryGetArrayField(TEXT("assets"), Files))
		{
			for (const TSharedPtr<FJsonValue>& File : *Files)
			{
				FString Name = VersionsString(File->AsObject(), TEXT("name")), Engine;
				if (Name.StartsWith(TEXT("AgenUnLink-")) && Name.RemoveFromEnd(TEXT(".zip")) && Name.Split(TEXT("-UE"), nullptr, &Engine, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
				{
					Engines.Add(Engine);
				}
			}
		}
		return Engines;
	}

	FString RunningEngine()
	{
		return FString::Printf(TEXT("%d.%d"), FEngineVersion::Current().GetMajor(), FEngineVersion::Current().GetMinor());
	}

	TOptional<TArray<FCodexModel>> ReadCodexModels(const FString& Json)
	{
		const TSharedPtr<FJsonObject> Root = VersionsJson(Json);
		const TArray<TSharedPtr<FJsonValue>>* All = nullptr;
		if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("models"), All))
		{
			return {};
		}
		TArray<FCodexModel> Out;
		for (const TSharedPtr<FJsonValue>& Value : *All)
		{
			const TSharedPtr<FJsonObject>* Model = nullptr;
			if (!Value->TryGetObject(Model) || VersionsString(*Model, TEXT("visibility")) != TEXT("list"))
			{
				continue;
			}
			FString Name = VersionsString(*Model, TEXT("display_name"));
			if (Name.TrimStartAndEnd().IsEmpty())
			{
				Name = VersionsString(*Model, TEXT("slug"));
			}
			const FString Needs = ExactVersion(VersionsString(*Model, TEXT("minimal_client_version")));
			if (!Needs.IsEmpty() && !Name.TrimStartAndEnd().IsEmpty())
			{
				Out.Add({ Name, Needs });
			}
		}
		return Out;
	}

	void NameMissingModel(FLatestVersion& Latest, const FString& Installed, TConstArrayView<FCodexModel> Models)
	{
		const TOptional<FIntVector> Have = ParseVersion(Installed);
		const TOptional<FIntVector> Newest = ParseVersion(Latest.Version);
		TOptional<FIntVector> Best;
		for (const FCodexModel& Model : Models)
		{
			const TOptional<FIntVector> Needs = ParseVersion(Model.Needs);
			if (!Have.IsSet() || !Needs.IsSet() || CompareVersions(*Needs, *Have) <= 0 || (Newest.IsSet() && CompareVersions(*Needs, *Newest) > 0)
				|| (Best.IsSet() && CompareVersions(*Needs, *Best) <= 0))
			{
				continue;
			}
			Best = Needs;
			Latest.NeededFor = Model.Name;
			Latest.NeededVersion = Model.Needs;
		}
	}

	FString OutdatedText(EProgram Program, const FString& Installed, const FLatestVersion& Latest)
	{
		FString Out = FString::Printf(TEXT("Your %s is out of date: %s \u2192 %s."), *InstallRecipe(Program, FRecipeEnv()).Name, *Installed, *Latest.Version);
		if (Program == EProgram::Codex && !Latest.NeededFor.IsEmpty())
		{
			Out += FString::Printf(TEXT(" You're missing newer models, including %s."), *Latest.NeededFor);
		}
		else if (Program == EProgram::Codex && !Latest.bModelsKnown)
		{
			Out += TEXT(" Newer models may be missing.");
		}
		return Out;
	}
}
