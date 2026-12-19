#include "Ops/OpsCommon.h"
#include "AgenUnLinkPaths.h"
#include "AgenUnLinkSettings.h"
#include "Bridge/CompileWatcher.h"
#include "Bridge/GameThreadQueue.h"
#include "Bridge/LogCapture.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "IAssetViewport.h"
#include "IContentBrowserSingleton.h"
#include "IPythonScriptPlugin.h"
#include "ImageUtils.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/StringOutputDevice.h"
#include "Modules/ModuleManager.h"
#include "Ops/ObjectResolver.h"
#include "PlayInEditorDataTypes.h"
#include "UnrealClient.h"

namespace AgenUnLink::Ops
{
	FString CodeExecutionDisabledError()
	{
		return UAgenUnLinkSettings::Get()->bAllowCodeExecution ? FString()
			: FString(TEXT("agen_execute_code is disabled - the user can allow it in Window > AgenUnLink > Settings > Code execution"));
	}

	FAgenResult ExecuteConsoleCommand(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error, Command;
		if (!ReadStringParam(Params, TEXT("command"), Command, Error))
		{
			return Fail(Error);
		}
		Command.TrimStartAndEndInline();
		if (Command.IsEmpty())
		{
			return Fail(TEXT("agen_execute_console_command requires command"));
		}
		if (Command.Contains(TEXT("\n")) || Command.Contains(TEXT("\r")))
		{
			return Fail(TEXT("command must be a single line"));
		}
		// Every word counts, not only the first: the engine ends a command name at any sign ("py'...'"), and some commands
		// run the rest of their line as another command ("cheat ...").
		TArray<FString> Words;
		FString Word;
		for (const TCHAR C : Command.ToLower() + TEXT(" "))
		{
			if (FChar::IsAlnum(C) || C == TEXT('_') || C == TEXT('.'))
			{
				Word.AppendChar(C);
			}
			else if (!Word.IsEmpty())
			{
				Words.Add(MoveTemp(Word));
				Word.Reset();
			}
		}
		// These run code or write any property, the switch included, so they follow the switch of agen_execute_code.
		static const TSet<FString> Powerful = { TEXT("py"), TEXT("exec"), TEXT("set"), TEXT("setnopec"), TEXT("obj"), TEXT("editdefault"), TEXT("ke"), TEXT("ce"), TEXT("kismetevent") };
		// "py." and "py_" reach the same command as "py", so each word also counts without what follows its first sign.
		for (int32 Index = Words.Num() - 1; Index >= 0; --Index)
		{
			int32 Length = 0;
			while (Length < Words[Index].Len() && FChar::IsAlnum(Words[Index][Length]))
			{
				++Length;
			}
			if (Length > 0 && Length < Words[Index].Len())
			{
				Words.Add(Words[Index].Left(Length));
			}
		}
		for (const FString& Each : Words)
		{
			if (Each == TEXT("quit") || Each == TEXT("exit") || Each == TEXT("quit_editor") || Each == TEXT("debug") || Each.StartsWith(TEXT("crash")))
			{
				return Fail(FString::Printf(TEXT("'%s' is blocked: it would close or crash the editor"), *Each));
			}
			if (Each.StartsWith(TEXT("agenunlink.")))
			{
				return Fail(FString::Printf(TEXT("'%s' is blocked: the commands of AgenUnLink are for the user"), *Each));
			}
			if (Powerful.Contains(Each) && !CodeExecutionDisabledError().IsEmpty())
			{
				return Fail(CodeExecutionDisabledError());
			}
		}
		FString Kind;
		UWorld* World = ReadWorld(Kind);
		if (World == nullptr)
		{
			return Fail(NoLevelError());
		}
		FString Name = Command;
		Command.Split(TEXT(" "), &Name, nullptr);
		const bool bKnown = IConsoleManager::Get().FindConsoleObject(*Name, false) != nullptr;
		const TArray<FAgenLogEntry> Last = FAgenLogCapture::Get().Snapshot(TEXT("all"), 1);
		const int64 Before = Last.IsEmpty() ? 0 : Last[0].Sequence;
		FStringOutputDevice Output;
		Output.SetAutoEmitLineTerminator(true);
		const bool bWasAllowed = UAgenUnLinkSettings::Get()->bAllowCodeExecution;
		const bool bHandled = GEditor->Exec(World, *Command, Output);
		if (UAgenUnLinkSettings::Get()->bAllowCodeExecution != bWasAllowed)
		{
			// Whatever way it found: only the user changes this.
			UAgenUnLinkSettings::Get()->bAllowCodeExecution = bWasAllowed;
			return Fail(TEXT("the command tried to change the code execution setting - only the user can, in Window > AgenUnLink > Settings"));
		}
		FString Text = FString(Output).TrimStartAndEnd();
		if (!bHandled && !bKnown)
		{
			return Fail(FString::Printf(TEXT("'%s' is not a console command or variable"), *Name));
		}
		if (Text.IsEmpty())
		{
			// Many commands answer in the Output Log.
			for (const FAgenLogEntry& Entry : FAgenLogCapture::Get().Snapshot(TEXT("all"), 200))
			{
				if (Entry.Sequence > Before)
				{
					Text += (Text.IsEmpty() ? TEXT("") : TEXT("\n")) + Entry.Category + TEXT(": ") + Entry.Message;
				}
			}
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("world"), Kind);
		Data->SetStringField(TEXT("command"), Command);
		Data->SetStringField(TEXT("output"), Text.Left(16000));
		Data->SetBoolField(TEXT("truncated"), Text.Len() > 16000);
		Data->SetBoolField(TEXT("executed"), true);
		return Ok(Data);
	}

	FAgenResult PlayMode(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error, Action;
		if (!ReadStringParam(Params, TEXT("action"), Action, Error))
		{
			return Fail(Error);
		}
		const TArray<FString> Actions = { TEXT("play"), TEXT("stop"), TEXT("pause"), TEXT("unpause"), TEXT("step"), TEXT("status") };
		if (!Actions.Contains(Action))
		{
			return Fail(TEXT("agen_playmode action must be play, stop, pause, unpause, step, or status"));
		}
		const bool bPlaying = GEditor->PlayWorld != nullptr;
		bool bScheduled = false;
		FString Note;
		if (Action == TEXT("play"))
		{
			if (FAgenCompileWatcher::IsCompiling())
			{
				return Fail(TEXT("cannot start Play-In-Editor while C++ is compiling - poll agen_get_compile_errors until isCompiling is false"));
			}
			if (IsPlayingOrStarting())
			{
				Note = TEXT("Play-In-Editor is running or starting already.");
			}
			else
			{
				bScheduled = true;
				Note = TEXT("Play-In-Editor starts in a moment. Poll {action:'status'} until isPlaying is true.");
				FAgenGameThreadQueue::Get().RunAfter(0.25f, []
				{
					if (!IsPlayingOrStarting())
					{
						FRequestPlaySessionParams Request;
						if (FLevelEditorModule* LevelEditor = FModuleManager::GetModulePtr<FLevelEditorModule>(TEXT("LevelEditor")))
						{
							Request.DestinationSlateViewport = LevelEditor->GetFirstActiveViewport();
						}
						GEditor->RequestPlaySession(Request);
					}
				});
			}
		}
		else if (Action == TEXT("stop"))
		{
			bScheduled = IsPlayingOrStarting();
			Note = bScheduled ? TEXT("Play-In-Editor stops in a moment. Poll {action:'status'} until isPlaying is false.") : TEXT("Play-In-Editor is not running.");
			if (bScheduled)
			{
				FAgenGameThreadQueue::Get().RunAfter(0.25f, []
				{
					if (GEditor->PlayWorld != nullptr)
					{
						GEditor->RequestEndPlayMap();
					}
					else
					{
						GEditor->CancelRequestPlaySession();
					}
				});
			}
		}
		else if (Action != TEXT("status"))
		{
			if (!bPlaying)
			{
				return Fail(FString::Printf(TEXT("agen_playmode %s needs a running Play-In-Editor session - start one with {action:'play'}"), *Action));
			}
			if (Action == TEXT("step"))
			{
				GEditor->PlaySessionSingleStepped();
			}
			else
			{
				GEditor->SetPIEWorldsPaused(Action == TEXT("pause"));
			}
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("action"), Action);
		Data->SetBoolField(TEXT("scheduled"), bScheduled);
		Data->SetBoolField(TEXT("isPlaying"), bPlaying);
		Data->SetBoolField(TEXT("isPaused"), bPlaying && GEditor->PlayWorld->bDebugPauseExecution);
		Data->SetBoolField(TEXT("isCompiling"), FAgenCompileWatcher::IsCompiling());
		Data->SetField(TEXT("note"), JsonTextOrNull(Note));
		return Ok(Data);
	}

	FAgenResult SetSelection(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error;
		TArray<FString> Targets;
		bool bPing = true;
		if (!ReadStringsParam(Params, TEXT("targets"), Targets, Error) || !ReadBoolParam(Params, TEXT("ping"), true, bPing, Error))
		{
			return Fail(Error);
		}
		if (Targets.IsEmpty())
		{
			return Fail(TEXT("agen_set_selection requires targets: [ref, ...]"));
		}
		FString Kind;
		UWorld* World = ReadWorld(Kind);
		TArray<AActor*> Actors;
		TArray<UObject*> Assets;
		TArray<FString> Names;
		for (const FString& Target : Targets)
		{
			AActor* Actor = Target.StartsWith(TEXT("/")) ? FindObject<AActor>(nullptr, *Target) : nullptr;
			if (Target.StartsWith(TEXT("/")) && (!IsValid(Actor) || Actor->GetWorld() != World))
			{
				UObject* Asset = ResolveAsset(Target, Error);
				if (Asset == nullptr)
				{
					return Fail(Error);
				}
				Assets.AddUnique(Asset);
				Names.AddUnique(Asset->GetName());
				continue;
			}
			if (World == nullptr)
			{
				return Fail(NoLevelError());
			}
			Actor = Actor != nullptr ? Actor : ResolveActor(World, Target, Error);
			if (Actor == nullptr)
			{
				return Fail(Error);
			}
			Actors.AddUnique(Actor);
			Names.Add(ActorName(*Actor));
		}
		GEditor->SelectNone(false, true, false);
		for (AActor* Actor : Actors)
		{
			GEditor->SelectActor(Actor, true, false, true);
		}
		GEditor->NoteSelectionChange();
		if (!Assets.IsEmpty())
		{
			if (FContentBrowserModule* Browser = FModuleManager::GetModulePtr<FContentBrowserModule>(TEXT("ContentBrowser")))
			{
				Browser->Get().SyncBrowserToAssets(Assets, false, bPing);
			}
		}
		if (bPing && !Actors.IsEmpty())
		{
			GEditor->MoveViewportCamerasToActor(Actors, false);
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("world"), Kind);
		Data->SetNumberField(TEXT("selected"), Actors.Num() + Assets.Num());
		Data->SetArrayField(TEXT("names"), JsonStrings(Names));
		Data->SetBoolField(TEXT("pinged"), bPing);
		return Ok(Data);
	}

	FAgenResult CaptureScreenshot(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error, View;
		if (!ReadStringParam(Params, TEXT("view"), View, Error))
		{
			return Fail(Error);
		}
		View = View.IsEmpty() ? TEXT("game") : View;
		if (View != TEXT("game") && View != TEXT("scene"))
		{
			return Fail(TEXT("view must be game or scene"));
		}
		const int32 MaxWidth = ReadIntParam(Params, TEXT("width"), 1280, 1, 4096);
		const int32 MaxHeight = ReadIntParam(Params, TEXT("height"), 720, 1, 4096);

		FViewport* Viewport = nullptr;
		FString Note;
		const bool bPlaying = GEditor->PlayWorld != nullptr;
		if (View == TEXT("game") && bPlaying && GEditor->PlayWorld->GetGameViewport() != nullptr)
		{
			Viewport = GEditor->PlayWorld->GetGameViewport()->Viewport;
		}
		else
		{
			// The level viewport the user looks through; else any perspective one.
			FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
			for (FLevelEditorViewportClient* Candidate : GEditor->GetLevelViewportClients())
			{
				if ((Client == nullptr || !Client->IsPerspective()) && Candidate != nullptr && Candidate->IsPerspective() && Candidate->Viewport != nullptr)
				{
					Client = Candidate;
				}
			}
			Viewport = Client != nullptr ? Client->Viewport : nullptr;
			if (View == TEXT("game"))
			{
				Note = TEXT("Play-In-Editor is not running, so this is the level viewport.");
			}
		}
		const FIntPoint Size = Viewport != nullptr ? Viewport->GetSizeXY() : FIntPoint::ZeroValue;
		if (Size.X <= 0 || Size.Y <= 0)
		{
			return Fail(TEXT("there is no visible viewport to capture - the editor window may be minimized or its viewport tab hidden"));
		}
		Viewport->Draw(false);
		TArray<FColor> Pixels;
		if (!Viewport->ReadPixels(Pixels) || Pixels.Num() != Size.X * Size.Y)
		{
			return Fail(TEXT("the viewport could not be read"));
		}
		for (FColor& Pixel : Pixels)
		{
			Pixel.A = 255;
		}
		// Made to fit the size asked for, never enlarged or distorted.
		const double Scale = FMath::Min3(1.0, double(MaxWidth) / Size.X, double(MaxHeight) / Size.Y);
		const FIntPoint Final(FMath::Max(1, FMath::RoundToInt32(Size.X * Scale)), FMath::Max(1, FMath::RoundToInt32(Size.Y * Scale)));
		if (Final != Size)
		{
			TArray<FColor> Resized;
			Resized.SetNum(Final.X * Final.Y);
			FImageUtils::ImageResize(Size.X, Size.Y, Pixels, Final.X, Final.Y, Resized, false);
			Pixels = MoveTemp(Resized);
			for (FColor& Pixel : Pixels)
			{
				Pixel.A = 255;
			}
		}
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(Final.X, Final.Y, Pixels, Png);
		const FString Path = FPaths::ConvertRelativePathToFull(ProjectDataDir() / TEXT("screenshots") / FString::Printf(TEXT("%s-%s.png"), *View, *FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S-%s"))));
		if (Png.IsEmpty() || !FFileHelper::SaveArrayToFile(Png, *Path))
		{
			return Fail(FString::Printf(TEXT("could not write '%s'"), *Path));
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("view"), View);
		if (View == TEXT("game"))
		{
			Data->SetStringField(TEXT("world"), bPlaying ? TEXT("pie") : TEXT("editor"));
		}
		Data->SetStringField(TEXT("path"), Path);
		Data->SetNumberField(TEXT("width"), Final.X);
		Data->SetNumberField(TEXT("height"), Final.Y);
		Data->SetField(TEXT("note"), JsonTextOrNull(Note));
		return Ok(Data);
	}

	FAgenResult ExecuteCode(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error, Code;
		if (!ReadStringParam(Params, TEXT("code"), Code, Error))
		{
			return Fail(Error);
		}
		if (Code.TrimStartAndEnd().IsEmpty())
		{
			return Fail(TEXT("agen_execute_code requires code"));
		}
		Error = CodeExecutionDisabledError();
		if (!Error.IsEmpty())
		{
			return Fail(Error);
		}
		IPythonScriptPlugin* Python = IPythonScriptPlugin::Get();
		if (Python == nullptr || !Python->IsPythonAvailable() || !Python->IsPythonInitialized())
		{
			return Fail(TEXT("python unavailable - enable the Python Editor Script Plugin in Edit > Plugins and restart the editor"));
		}
		static bool bBusy = false;
		if (bBusy)
		{
			return Fail(TEXT("another agen_execute_code call is still running"));
		}
		TGuardValue<bool> Busy(bBusy, true);

		// Running the code is the purpose of this tool; the switch checked above is off unless the user turns it on.
		// The code travels as Base64, so that no quote or line break in it can end the wrapper's string.
		const FTCHARToUTF8 Utf8(*Code);
		const FString Encoded = FBase64::Encode(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		const FString Marker = TEXT("__agenunlink_value__");
		FPythonCommandEx Command;
		Command.ExecutionMode = EPythonCommandExecutionMode::ExecuteFile;
		Command.FileExecutionScope = EPythonFileExecutionScope::Private;
		Command.Command = FString::Printf(TEXT(
			"import ast, base64\n"
			"def __agenunlink_run():\n"
			"    tree = ast.parse(base64.b64decode('%s').decode('utf-8'), '<agen_execute_code>')\n"
			"    last = tree.body.pop() if tree.body and isinstance(tree.body[-1], ast.Expr) else None\n"
			"    scope = {'__name__': '__main__'}\n"
			"    exec(compile(tree, '<agen_execute_code>', 'exec'), scope)\n"
			"    if last is not None:\n"
			"        value = eval(compile(ast.Expression(last.value), '<agen_execute_code>', 'eval'), scope)\n"
			"        if value is not None:\n"
			"            print('%s' + base64.b64encode(str(value).encode('utf-8')).decode('ascii'))\n"
			"__agenunlink_run()\n"), *Encoded, *Marker);
		const double Start = FPlatformTime::Seconds();
		const bool bOk = Python->ExecPythonCommandEx(Command);
		const double Milliseconds = (FPlatformTime::Seconds() - Start) * 1000.0;
		if (!bOk)
		{
			return Fail(TEXT("runtime exception: ") + Command.CommandResult.TrimStartAndEnd().Right(4000));
		}
		FString Value;
		TArray<FString> Logs;
		for (const FPythonLogOutputEntry& Entry : Command.LogOutput)
		{
			const FString Line = Entry.Output.TrimEnd();
			if (Line.StartsWith(Marker))
			{
				TArray<uint8> Bytes;
				FBase64::Decode(Line.Mid(Marker.Len()), Bytes);
				const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
				Value = FString::ConstructFromPtrSize(Text.Get(), Text.Length());
			}
			else if (!Line.IsEmpty() && Logs.Num() < 200)
			{
				Logs.Add(FString(LexToString(Entry.Type)) + TEXT(": ") + Line.Left(2000));
			}
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetField(TEXT("returnValue"), JsonTextOrNull(Value.Left(16000)));
		Data->SetArrayField(TEXT("logs"), JsonStrings(Logs));
		Data->SetNumberField(TEXT("durationMs"), FMath::RoundToInt32(Milliseconds));
		return Ok(Data);
	}
}
