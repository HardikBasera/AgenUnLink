#include "Setup/VersionCheck.h"
#include "Async/Async.h"
#include "Cli/CliLauncher.h"
#include "Dom/JsonObject.h"
#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace AgenUnLink
{
	namespace
	{
		const TCHAR* const VersionCheckClaudeLatest = TEXT("https://downloads.claude.ai/claude-code-releases/latest");
		const TCHAR* const VersionCheckClaudeStable = TEXT("https://downloads.claude.ai/claude-code-releases/stable");
		const TCHAR* const VersionCheckCodexLatest = TEXT("https://registry.npmjs.org/@openai/codex/latest");
		const TCHAR* const VersionCheckCodexModels = TEXT("https://raw.githubusercontent.com/openai/codex/main/codex-rs/models-manager/models.json");
		const TCHAR* const VersionCheckAntigravity = PLATFORM_CPU_ARM_FAMILY
			? TEXT("https://antigravity-cli-auto-updater-974169037036.us-central1.run.app/manifests/windows_arm64.json")
			: TEXT("https://antigravity-cli-auto-updater-974169037036.us-central1.run.app/manifests/windows_amd64.json");
		const TCHAR* const VersionCheckOwn = TEXT("https://api.github.com/repos/HardikBasera/AgenUnLink/releases/latest");
		/** One field for each Unreal version: a release needs a file of its own for each, and one may still be missing. */
		FString VersionCheckOwnField(const FString& Engine)
		{
			return TEXT("agenunlink ") + Engine;
		}
		constexpr int32 VersionCheckMaxBytes = 4 * 1024 * 1024;   // OpenAI's model list is about 0.7 MB

		/** Changes whenever the file is replaced; empty when it is gone. */
		FString VersionCheckStamp(const FString& Path)
		{
			const FFileStatData Stat = IFileManager::Get().GetStatData(*Path);
			return Stat.bIsValid && !Stat.bIsDirectory ? FString::Printf(TEXT("%lld:%lld"), Stat.ModificationTime.GetTicks(), Stat.FileSize) : FString();
		}

		FString VersionCheckText(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
		{
			FString Out;
			if (Object.IsValid())
			{
				Object->TryGetStringField(Field, Out);
			}
			return Out;
		}

		TSharedPtr<FJsonObject> VersionCheckEntry(const TSharedPtr<FJsonObject>& Known, EProgram Program)
		{
			const TSharedPtr<FJsonObject>* Entry = nullptr;
			return Known.IsValid() && Known->TryGetObjectField(ProgramKey(Program), Entry) ? *Entry : nullptr;
		}

		void VersionCheckKeep(FJsonObject& To, const TCHAR* Field, const FString& Fresh)
		{
			if (!Fresh.IsEmpty())
			{
				To.SetStringField(Field, Fresh);
			}
		}

		FString VersionCheckFetch(const FString& Url, const std::atomic<bool>& bQuit)
		{
			struct FAnswer
			{
				FString Body;
				FEventRef Done{ EEventMode::ManualReset };
			};
			const TSharedRef<FAnswer, ESPMode::ThreadSafe> Answer = MakeShared<FAnswer, ESPMode::ThreadSafe>();
			const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Request = FHttpModule::Get().CreateRequest();
			Request->SetURL(Url);
			Request->SetVerb(TEXT("GET"));
			// The engine's own would name the project.
			Request->SetHeader(TEXT("User-Agent"), TEXT("AgenUnLink"));
			Request->SetTimeout(10.0f);
			Request->SetDelegateThreadPolicy(EHttpRequestDelegateThreadPolicy::CompleteOnHttpThread);
			Request->OnProcessRequestComplete().BindLambda([Answer](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
			{
				if (bOk && Response.IsValid() && Response->GetResponseCode() == 200 && Response->GetContent().Num() <= VersionCheckMaxBytes)
				{
					Answer->Body = Response->GetContentAsString();
				}
				Answer->Done->Trigger();
			});
			if (!Request->ProcessRequest())
			{
				return FString();
			}
			for (int32 Round = 0; Round < 150 && !bQuit; ++Round)
			{
				if (Answer->Done->Wait(100))
				{
					return Answer->Body;
				}
			}
			Request->CancelRequest();
			return FString();
		}
	}

	FVersionCheck::FVersionCheck(const FString& InFile, FSources InSources)
		: File(InFile)
		, Sources(MoveTemp(InSources))
	{
	}

	FVersionCheck::~FVersionCheck()
	{
		Shutdown();
	}

	FVersionCheck& FVersionCheck::Get()
	{
		static FVersionCheck Instance(UserDataRoot() / TEXT("versions.json"), {
			&VersionCheckFetch,
			&NodeVersionOf,
			[](EProgram Program)
			{
				FString Error;
				return ResolveCliExe(ProviderIdOf(Program), FString(), Error);
			} });
		return Instance;
	}

	void FVersionCheck::Load()
	{
		const double Now = FPlatformTime::Seconds();
		if (LookedAt >= 0.0 && Now - LookedAt < FileCheckSeconds)
		{
			return;
		}
		LookedAt = Now;
		// Another editor may have written a newer answer.
		Known = nullptr;
		FString Text;
		if (FFileHelper::LoadFileToString(Text, *File, FFileHelper::EHashOptions::None, FILEREAD_Silent))
		{
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Known);
		}
		if (!Known.IsValid())
		{
			Known = MakeShared<FJsonObject>();
		}
	}

	void FVersionCheck::Save()
	{
		FString Text;
		FJsonSerializer::Serialize(Known.ToSharedRef(), TJsonWriterFactory<>::Create(&Text));
		// Through a second file, so that no other editor reads half of it.
		const FString Temp = File + TEXT(".") + FGuid::NewGuid().ToString() + TEXT(".tmp");
		if (!FFileHelper::SaveStringToFile(Text, *Temp, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) || !IFileManager::Get().Move(*File, *Temp, true, true, false, true))
		{
			IFileManager::Get().Delete(*Temp, false, false, true);
		}
	}

	bool FVersionCheck::StartJob(TUniqueFunction<void()> Work)
	{
		if (bQuit || (Job.IsValid() && !Job.IsReady()))
		{
			return false;
		}
		Job = Async(EAsyncExecution::Thread, MoveTemp(Work));
		return true;
	}

	void FVersionCheck::RunIfDue(const TMap<EProgram, FString>& PathOverrides, FDateTime NowUtc)
	{
		FScopeLock Guard(&Lock);
		Overrides = PathOverrides;
		LookedAt = -1.0;
		Load();
		const int64 Last = FCString::Atoi64(*VersionCheckText(Known, TEXT("lastAttempt")));
		const FTimespan Since(NowUtc.GetTicks() - Last);
		// A clock that was set back must not stop the checks.
		if (Last != 0 && Since >= FTimespan::Zero() && Since < FTimespan::FromHours(24))
		{
			return;
		}
		StartJob([this, NowUtc] { Check(NowUtc); });
	}

	TSharedPtr<FJsonObject> FVersionCheck::CheckProgram(EProgram Program, const FString& Exe, const TSharedPtr<FJsonObject>& Old) const
	{
		const TSharedRef<FJsonObject> Out = Old.IsValid() ? MakeShared<FJsonObject>(*Old) : MakeShared<FJsonObject>();
		Out->SetStringField(TEXT("path"), Exe);
		if (Exe.IsEmpty())
		{
			return Out;   // nothing to compare, so nothing is asked
		}
		const FString Stamp = VersionCheckStamp(Exe);
		FString Version = VersionCheckText(Old, TEXT("installed"));
		if (VersionCheckText(Old, TEXT("path")) != Exe || VersionCheckText(Old, TEXT("stamp")) != Stamp || Version.IsEmpty())
		{
			Version = Sources.ReadVersion(Exe);
		}
		const TOptional<FIntVector> Have = ParseVersion(Version);
		Out->SetStringField(TEXT("stamp"), Stamp);
		Out->SetStringField(TEXT("installed"), Have.IsSet() ? FString::Printf(TEXT("%d.%d.%d"), Have->X, Have->Y, Have->Z) : FString());
		if (Program == EProgram::Claude)
		{
			VersionCheckKeep(*Out, TEXT("version"), ExactVersion(Sources.Fetch(VersionCheckClaudeLatest, bQuit)));
			VersionCheckKeep(*Out, TEXT("stable"), ExactVersion(Sources.Fetch(VersionCheckClaudeStable, bQuit)));
		}
		else if (Program == EProgram::Antigravity)
		{
			VersionCheckKeep(*Out, TEXT("version"), VersionField(Sources.Fetch(VersionCheckAntigravity, bQuit)));
		}
		else
		{
			VersionCheckKeep(*Out, TEXT("version"), VersionField(Sources.Fetch(VersionCheckCodexLatest, bQuit)));
			const TOptional<FIntVector> Newest = ParseVersion(VersionCheckText(Out, TEXT("version")));
			if (Have.IsSet() && Newest.IsSet() && CompareVersions(*Have, *Newest) < 0)
			{
				if (const TOptional<TArray<FCodexModel>> Models = ReadCodexModels(Sources.Fetch(VersionCheckCodexModels, bQuit)))
				{
					TArray<TSharedPtr<FJsonValue>> List;
					for (const FCodexModel& Model : *Models)
					{
						const TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
						Item->SetStringField(TEXT("name"), Model.Name);
						Item->SetStringField(TEXT("needs"), Model.Needs);
						List.Add(MakeShared<FJsonValueObject>(Item));
					}
					Out->SetArrayField(TEXT("models"), List);
				}
			}
		}
		return Out;
	}

	void FVersionCheck::Check(FDateTime NowUtc)
	{
		TMap<EProgram, TSharedPtr<FJsonObject>> Entries;
		{
			FScopeLock Guard(&Lock);
			for (const EProgram Program : AiPrograms())
			{
				// A project can bring the setting with it, and nothing of a project's may run without a click.
				if (Overrides.FindRef(Program).IsEmpty())
				{
					Entries.Add(Program, VersionCheckEntry(Known, Program));
				}
			}
		}
		for (TPair<EProgram, TSharedPtr<FJsonObject>>& Entry : Entries)
		{
			Entry.Value = CheckProgram(Entry.Key, Sources.Locate(Entry.Key), Entry.Value);
		}
		const FString OwnAnswer = Sources.Fetch(VersionCheckOwn, bQuit), Own = ReleaseVersion(OwnAnswer);
		if (bQuit)
		{
			return;
		}
		FScopeLock Guard(&Lock);
		LookedAt = -1.0;
		Load();
		for (const FString& Engine : ReleaseEngines(OwnAnswer))
		{
			VersionCheckKeep(*Known, *VersionCheckOwnField(Engine), Own);
		}
		for (const TPair<EProgram, TSharedPtr<FJsonObject>>& Entry : Entries)
		{
			Known->SetObjectField(ProgramKey(Entry.Key), Entry.Value);
		}
		// Also when nobody answered. A check that the end of the editor cut off does not come here and is done again.
		Known->SetStringField(TEXT("lastAttempt"), LexToString(NowUtc.GetTicks()));
		Stamps.Reset();
		Save();
	}

	FString FVersionCheck::NewerPlugin(const FString& Installed)
	{
		FScopeLock Guard(&Lock);
		Load();
		const FString Latest = VersionCheckText(Known, *VersionCheckOwnField(RunningEngine()));
		const TOptional<FIntVector> Have = ParseVersion(Installed), Newest = ParseVersion(Latest);
		return Have.IsSet() && Newest.IsSet() && CompareVersions(*Have, *Newest) < 0 ? Latest : FString();
	}

	FVersionAnswer FVersionCheck::For(EProgram Program)
	{
		FScopeLock Guard(&Lock);
		Load();
		FVersionAnswer Out;
		if (!Overrides.FindRef(Program).IsEmpty())
		{
			return Out;   // the file knows about another program than the one this project uses
		}
		const TSharedPtr<FJsonObject> Entry = VersionCheckEntry(Known, Program);
		Out.Exe = VersionCheckText(Entry, TEXT("path"));
		if (Out.Exe.IsEmpty())
		{
			return Out;
		}
		TPair<double, FString>& Stamp = Stamps.FindOrAdd(Program, { -1.0, FString() });
		const double Now = FPlatformTime::Seconds();
		if (Stamp.Key < 0.0 || Now - Stamp.Key >= FileCheckSeconds)
		{
			Stamp = { Now, VersionCheckStamp(Out.Exe) };
		}
		if (Stamp.Value != VersionCheckText(Entry, TEXT("stamp")))
		{
			// It was updated or removed.
			StartJob([this, Program, Exe = Out.Exe]
			{
				const FString Before = VersionCheckStamp(Exe);
				const TOptional<FIntVector> Version = ParseVersion(Before.IsEmpty() ? FString() : Sources.ReadVersion(Exe));
				FScopeLock JobGuard(&Lock);
				LookedAt = -1.0;
				Load();
				const TSharedPtr<FJsonObject> Now = VersionCheckEntry(Known, Program);
				if (VersionCheckText(Now, TEXT("path")) == Exe)
				{
					Now->SetStringField(TEXT("stamp"), Before);
					Now->SetStringField(TEXT("installed"), Version.IsSet() ? FString::Printf(TEXT("%d.%d.%d"), Version->X, Version->Y, Version->Z) : FString());
					Save();
				}
				Stamps.Remove(Program);
			});
			return Out;
		}
		Out.Installed = VersionCheckText(Entry, TEXT("installed"));
		Out.Latest.Version = VersionCheckText(Entry, TEXT("version"));
		Out.Latest.Stable = VersionCheckText(Entry, TEXT("stable"));
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (Entry->TryGetArrayField(TEXT("models"), List))
		{
			TArray<FCodexModel> Models;
			for (const TSharedPtr<FJsonValue>& Item : *List)
			{
				const TSharedPtr<FJsonObject>* Model = nullptr;
				if (Item->TryGetObject(Model))
				{
					Models.Add({ VersionCheckText(*Model, TEXT("name")), VersionCheckText(*Model, TEXT("needs")) });
				}
			}
			Out.Latest.bModelsKnown = true;
			NameMissingModel(Out.Latest, Out.Installed, Models);
		}
		Out.Age = JudgeAge(Program, Out.Installed, Out.Latest);
		return Out;
	}

	void FVersionCheck::Wait()
	{
		TFuture<void> Ending;
		{
			FScopeLock Guard(&Lock);
			Ending = MoveTemp(Job);
		}
		if (Ending.IsValid())
		{
			Ending.Wait();
		}
	}

	void FVersionCheck::Shutdown()
	{
		bQuit = true;
		Wait();
	}
}
