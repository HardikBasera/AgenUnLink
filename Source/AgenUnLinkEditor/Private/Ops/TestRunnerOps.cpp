#include "Ops/OpsCommon.h"
#include "AgenUnLinkPaths.h"
#include "Bridge/CompileWatcher.h"
#include "Containers/Ticker.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace AgenUnLink::Ops
{
	namespace
	{
		/** Runs automation tests one after the other, a step per frame, so that the bridge keeps answering. */
		struct FTestRun
		{
			TArray<FAutomationTestInfo> Queue;
			int32 Next = 0;
			bool bInTest = false;
			bool bRunning = false;
			FString Filter;
			int32 Passed = 0, Failed = 0;
			TArray<TSharedPtr<FJsonValue>> Failures;

			static FTestRun& Get()
			{
				static FTestRun Run;
				return Run;
			}

			static FString StatePath()
			{
				return ProjectDataDir() / TEXT("tests-run.json");
			}

			TSharedRef<FJsonObject> State() const
			{
				const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
				Data->SetStringField(TEXT("status"), bRunning ? TEXT("running") : TEXT("finished"));
				Data->SetBoolField(TEXT("finished"), !bRunning);
				Data->SetStringField(TEXT("filter"), Filter);
				Data->SetNumberField(TEXT("total"), Queue.Num());
				Data->SetNumberField(TEXT("passed"), Passed);
				Data->SetNumberField(TEXT("failed"), Failed);
				Data->SetNumberField(TEXT("skipped"), bRunning ? 0 : Queue.Num() - Passed - Failed);
				Data->SetArrayField(TEXT("failures"), Failures);
				return Data;
			}

			void Save() const
			{
				FString Text;
				FJsonSerializer::Serialize(State(), TJsonWriterFactory<>::Create(&Text));
				FFileHelper::SaveStringToFile(Text, *StatePath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
			}

			void AddFailure(const FString& Message, const FString& Places)
			{
				++Failed;
				if (Failures.Num() < 100)
				{
					const TSharedRef<FJsonObject> Failure = MakeShared<FJsonObject>();
					Failure->SetStringField(TEXT("test"), Queue[Next].GetFullTestPath());
					Failure->SetStringField(TEXT("message"), Message.Left(1000));
					Failure->SetStringField(TEXT("stack"), Places.Left(2000));
					Failures.Add(MakeShared<FJsonValueObject>(Failure));
				}
			}

			bool Step()
			{
				FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
				if (!bInTest)
				{
					if (Next >= Queue.Num())
					{
						bRunning = false;
						Save();
						return false;
					}
					if (GIsSlowTask || GIsPlayInEditorWorld || GIsAutomationTesting)
					{
						return true;   // the framework would skip the test, or stop the one that runs
					}
					Framework.StartTestByName(Queue[Next].GetTestName(), 0, Queue[Next].GetFullTestPath());
					if (!GIsAutomationTesting)
					{
						AddFailure(TEXT("the test could not be started - see agen_read_console"), FString());
						++Next;
						return true;
					}
					bInTest = true;
				}
				if (!GIsAutomationTesting)
				{
					bInTest = false;
					AddFailure(TEXT("the test was ended from outside this run"), FString());
					++Next;
					return true;
				}
				if (!Framework.ExecuteLatentCommands())
				{
					return true;
				}
				FAutomationTestExecutionInfo Info;
				const bool bPassed = Framework.StopTest(Info);
				bInTest = false;
				Passed += bPassed ? 1 : 0;
				if (!bPassed)
				{
					FString Messages, Places;
					for (const FAutomationExecutionEntry& Entry : Info.GetEntries())
					{
						if (Entry.Event.Type == EAutomationEventType::Error)
						{
							Messages += (Messages.IsEmpty() ? TEXT("") : TEXT("\n")) + Entry.Event.Message;
							Places += Entry.Filename.IsEmpty() ? FString() : FString::Printf(TEXT("%s(%d)\n"), *Entry.Filename, Entry.LineNumber);
						}
					}
					AddFailure(Messages, Places.TrimEnd());
				}
				++Next;
				return true;
			}
		};
	}

	FAgenResult RunTests(const FJsonObject& Params)
	{
		check(IsInGameThread());
		static const FString Tool = TEXT("agen_run_tests");
		FString Error, Action, Filter;
		if (!ReadStringParam(Params, TEXT("action"), Action, Error) || !ReadStringParam(Params, TEXT("testFilter"), Filter, Error))
		{
			return Fail(Error);
		}
		if (Action != TEXT("start") && Action != TEXT("status") && Action != TEXT("report"))
		{
			return Fail(Tool + TEXT(" action must be start, status, or report"));
		}
		FTestRun& Run = FTestRun::Get();
		if (Action == TEXT("start"))
		{
			if (Run.bRunning || GIsAutomationTesting)
			{
				return Fail(TEXT("a test run is already in progress - poll agen_run_tests {action:'status'}"));
			}
			if (IsPlayingOrStarting())
			{
				return Fail(PlayingError(Tool));
			}
			FAutomationTestFramework& Framework = FAutomationTestFramework::Get();
			Framework.SetRequestedTestFilter(EAutomationTestFlags_FilterMask);
			TArray<FAutomationTestInfo> Tests;
			Framework.GetValidTestNames(Tests);
			const FString Project = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir());
			Tests.RemoveAll([&Filter, &Project](const FAutomationTestInfo& Test)
			{
				// Without a filter: the project's own tests, not the thousands of the engine.
				return Filter.IsEmpty() ? !FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Test.GetSourceFile()), Project) : !Test.GetFullTestPath().StartsWith(Filter, ESearchCase::IgnoreCase);
			});
			if (Tests.IsEmpty())
			{
				return Fail(Filter.IsEmpty() ? FString(TEXT("the project has no automation tests - pass testFilter to run others")) : FString::Printf(TEXT("no automation test name starts with '%s'"), *Filter));
			}
			Run = FTestRun();
			Run.Queue = MoveTemp(Tests);
			Run.Filter = Filter;
			Run.bRunning = true;
			Run.Save();
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float) { return FTestRun::Get().Step(); }), 0.0f);
			const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
			Data->SetStringField(TEXT("status"), TEXT("started"));
			Data->SetStringField(TEXT("filter"), Filter);
			Data->SetNumberField(TEXT("total"), Run.Queue.Num());
			return Ok(Data);
		}

		// The last run may have been in an editor that has been closed since.
		TSharedPtr<FJsonObject> State;
		if (!Run.Queue.IsEmpty())
		{
			State = Run.State();
		}
		else
		{
			FString Text;
			if (FFileHelper::LoadFileToString(Text, *FTestRun::StatePath()))
			{
				FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), State);
			}
			FString Status;
			if (State.IsValid() && State->TryGetStringField(TEXT("status"), Status) && Status == TEXT("running"))
			{
				State->SetStringField(TEXT("status"), TEXT("interrupted"));   // the editor was closed during the run
				State->SetBoolField(TEXT("finished"), true);
			}
		}
		if (Action == TEXT("status"))
		{
			if (!State.IsValid())
			{
				State = MakeShared<FJsonObject>();
				State->SetStringField(TEXT("status"), TEXT("idle"));
				State->SetBoolField(TEXT("finished"), false);
			}
			State->RemoveField(TEXT("failures"));
			State->SetBoolField(TEXT("isCompiling"), FAgenCompileWatcher::IsCompiling());
			return Ok(State.ToSharedRef());
		}
		bool bFinished = false;
		if (!State.IsValid() || !State->TryGetBoolField(TEXT("finished"), bFinished) || !bFinished)
		{
			return Fail(State.IsValid() ? TEXT("the test run is not finished - poll agen_run_tests {action:'status'}") : TEXT("no test run yet - start one with agen_run_tests {action:'start'}"));
		}
		return Ok(State.ToSharedRef());
	}
}
