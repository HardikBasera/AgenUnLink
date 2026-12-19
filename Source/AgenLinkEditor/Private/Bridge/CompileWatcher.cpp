#include "Bridge/CompileWatcher.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/Blueprint.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "ILiveCodingModule.h"
#include "Internationalization/Regex.h"
#include "Kismet2/CompilerResultsLog.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectIterator.h"

FAgenCompileWatcher& FAgenCompileWatcher::Get()
{
	static FAgenCompileWatcher Watcher;
	return Watcher;
}

bool FAgenCompileWatcher::IsCompiling()
{
	const ILiveCodingModule* LiveCoding = FModuleManager::GetModulePtr<ILiveCodingModule>(LIVE_CODING_MODULE_NAME);
	return LiveCoding != nullptr && LiveCoding->IsCompiling();
}

void FAgenCompileWatcher::Start()
{
	if (!TickHandle.IsValid())
	{
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float) { Poll(); return true; }), 0.1f);
	}
}

void FAgenCompileWatcher::Stop()
{
	FTSTicker::RemoveTicker(TickHandle);
	TickHandle.Reset();
}

void FAgenCompileWatcher::CompileStarted()
{
	Found.Reset();
	StartedAt = FDateTime::UtcNow();
}

void FAgenCompileWatcher::Poll()
{
	const bool bCompiling = IsCompiling();
	if (bCompiling && !bWasCompiling)
	{
		CompileStarted();
	}
	else if (!bCompiling && bWasCompiling)
	{
		// Live Coding shows the compiler's output in its own console only; the build tool writes the same to its log.
		const FString Log = FPlatformMisc::GetEnvironmentVariable(TEXT("LOCALAPPDATA")) / TEXT("UnrealBuildTool/Log.txt");
		FString Text;
		if (IFileManager::Get().GetTimeStamp(*Log) >= StartedAt - FTimespan::FromSeconds(2) && FFileHelper::LoadFileToString(Text, *Log, FFileHelper::EHashOptions::None, FILEREAD_AllowWrite))
		{
			TArray<FString> Lines;
			Text.ParseIntoArrayLines(Lines);
			for (const FString& Line : Lines)
			{
				AddOutputLine(Line);
			}
		}
	}
	bWasCompiling = bCompiling;
}

void FAgenCompileWatcher::AddOutputLine(const FString& Line)
{
	if (!Line.Contains(TEXT("error")) && !Line.Contains(TEXT("warning")))
	{
		return;
	}
	// <file>(<line>[,<column>]): [fatal] error <code>: <text>, or the linker's form without a line number
	static const FRegexPattern WithLine(TEXT("^\\s*(.+?)\\((\\d+)(?:,\\d+)?\\)\\s*:\\s*(?:fatal )?([Ee]rror|[Ww]arning)\\s*:?\\s*(.*)$"));
	static const FRegexPattern Linker(TEXT("^\\s*(\\S.*?)\\s*:\\s*(?:fatal )?(error|warning)\\s+(LNK\\d+.*)$"));
	FAgenCompileMessage Message;
	FString Kind;
	FRegexMatcher Match(WithLine, Line);
	if (Match.FindNext())
	{
		Message.File = Match.GetCaptureGroup(1);
		Message.Line = FCString::Atoi(*Match.GetCaptureGroup(2));
		Kind = Match.GetCaptureGroup(3);
		Message.Message = Match.GetCaptureGroup(4).TrimStartAndEnd();
	}
	else
	{
		FRegexMatcher LinkerMatch(Linker, Line);
		if (!LinkerMatch.FindNext())
		{
			return;
		}
		Message.File = LinkerMatch.GetCaptureGroup(1);
		Kind = LinkerMatch.GetCaptureGroup(2);
		Message.Message = LinkerMatch.GetCaptureGroup(3).TrimStartAndEnd();
	}
	Message.Type = Kind.Equals(TEXT("error"), ESearchCase::IgnoreCase) ? TEXT("Error") : TEXT("Warning");
	FPaths::NormalizeFilename(Message.File);
	const bool bKnown = Found.ContainsByPredicate([&Message](const FAgenCompileMessage& Other)
	{
		return Other.Line == Message.Line && Other.File == Message.File && Other.Message == Message.Message;
	});
	if (!bKnown && Found.Num() < 200)
	{
		Found.Add(MoveTemp(Message));
	}
}

TArray<FAgenCompileMessage> FAgenCompileWatcher::AllMessages() const
{
	TArray<FAgenCompileMessage> Result = Found;
	for (TObjectIterator<UBlueprint> It; It; ++It)
	{
		if (It->Status != BS_Error || It->GetOutermost() == GetTransientPackage())
		{
			continue;
		}
		const FString Package = It->GetOutermost()->GetName();
		const int32 Before = Result.Num();
		TArray<UEdGraph*> Graphs;
		It->GetAllGraphs(Graphs);
		for (const UEdGraph* Graph : Graphs)
		{
			for (const UEdGraphNode* Node : Graph->Nodes)
			{
				if (Node != nullptr && Node->bHasCompilerMessage && Node->ErrorType <= EMessageSeverity::Error)
				{
					Result.Add({ TEXT("Error"), FString::Printf(TEXT("%s: %s"), *Graph->GetName(), *Node->ErrorMsg.Replace(TEXT("\n"), TEXT(" "))), Package, 0 });
				}
			}
		}
		if (Result.Num() == Before)
		{
			Result.Add({ TEXT("Error"), FString::Printf(TEXT("Blueprint '%s' does not compile - open it to see why"), *It->GetName()), Package, 0 });
		}
	}
	return Result;
}
