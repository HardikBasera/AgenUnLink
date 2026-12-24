#include "Chat/ChatSession.h"

#include "AgenUnLinkLog.h"
#include "AgenUnLinkPaths.h"
#include "AgenUnLinkSettings.h"
#include "Async/Async.h"
#include "Bridge/BridgeServer.h"
#include "Bridge/McpClientConfig.h"
#include "Chat/ChatUndo.h"
#include "Cli/CliLaunch.h"
#include "Cli/CliLauncher.h"
#include "Cli/CliProviders.h"
#include "HAL/FileManager.h"
#include "History/SessionLog.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Terminal/PtyHost.h"

namespace AgenUnLink
{
	namespace
	{
		FString ChatSessionJson(const TSharedRef<FJsonObject>& Object)
		{
			FString Out;
			FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
			return Out;
		}

		TSharedPtr<FJsonObject> ChatSessionParse(const FString& Json)
		{
			TSharedPtr<FJsonObject> Out;
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Out);
			return Out;
		}

		TArray<TSharedPtr<FJsonValue>> ChatSessionStrings(TConstArrayView<FString> Texts)
		{
			TArray<TSharedPtr<FJsonValue>> Out;
			for (const FString& Text : Texts)
			{
				Out.Add(MakeShared<FJsonValueString>(Text));
			}
			return Out;
		}

		FString ChatSessionPrefsFile(const FString& UserDir)
		{
			return UserDir / TEXT("chat.json");
		}

		/** The helper takes the first message of a large conversation in one piece. */
		constexpr int32 ChatSessionMaxFrame = 256 * 1024 * 1024;
	}

	FString ChatAiName(const FString& ProviderId)
	{
		const FCliProviderInfo& Provider = CliProviderOrDefault(ProviderId);
		return Provider.Id == TEXT("claude") ? FString(TEXT("Claude")) : Provider.Id == TEXT("codex") ? FString(TEXT("ChatGPT")) : FString(TEXT("Gemini"));
	}

	FChatPrefs FChatPrefs::Load(const FString& File)
	{
		FChatPrefs Out;
		FString Json;
		TSharedPtr<FJsonObject> Root;
		if (!FPaths::FileExists(File) || !FFileHelper::LoadFileToString(Json, *File) || !(Root = ChatSessionParse(Json)).IsValid())
		{
			return Out;
		}
		FString Text;
		Root->TryGetStringField(TEXT("ai"), Text);
		Out.Cli = CliProviderOrDefault(Text).Id;
		Out.Mode = Root->TryGetStringField(TEXT("mode"), Text) && Text == TEXT("auto") ? TEXT("auto") : TEXT("ask");
		Root->TryGetStringField(TEXT("lastEmail"), Out.LastEmail);
		if (Root->TryGetStringField(TEXT("view"), Text) && (Text == TEXT("chat") || Text == TEXT("terminal")))
		{
			Out.View = Text;
		}
		const TSharedPtr<FJsonObject>* Later = nullptr;
		if (Root->TryGetObjectField(TEXT("notNow"), Later))
		{
			for (const FCliProviderInfo& Provider : CliProviders())
			{
				if ((*Later)->TryGetStringField(Provider.Id, Text))
				{
					Out.NotNow.Add(Provider.Id, Text);
				}
			}
		}
		const TSharedPtr<FJsonObject>* Models = nullptr;
		if (Root->TryGetObjectField(TEXT("models"), Models))
		{
			for (const FCliProviderInfo& Provider : CliProviders())
			{
				const TSharedPtr<FJsonObject>* One = nullptr;
				if ((*Models)->TryGetObjectField(Provider.Id, One))
				{
					FPerAi& Ai = Out.Ai.Add(Provider.Id);
					(*One)->TryGetStringField(TEXT("model"), Ai.Model);
					(*One)->TryGetStringField(TEXT("effort"), Ai.Effort);
				}
			}
		}
		return Out;
	}

	bool FChatPrefs::Save(const FString& File) const
	{
		const TSharedRef<FJsonObject> Models = MakeShared<FJsonObject>();
		for (const TPair<FString, FPerAi>& One : Ai)
		{
			const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetStringField(TEXT("model"), One.Value.Model);
			Object->SetStringField(TEXT("effort"), One.Value.Effort);
			Models->SetObjectField(One.Key, Object);
		}
		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("ai"), Cli);
		Root->SetStringField(TEXT("mode"), Mode == TEXT("auto") ? TEXT("auto") : TEXT("ask"));
		Root->SetStringField(TEXT("lastEmail"), LastEmail);
		Root->SetObjectField(TEXT("models"), Models);
		Root->SetStringField(TEXT("view"), View);
		const TSharedRef<FJsonObject> Later = MakeShared<FJsonObject>();
		for (const TPair<FString, FString>& One : NotNow)
		{
			Later->SetStringField(One.Key, One.Value);
		}
		Root->SetObjectField(TEXT("notNow"), Later);
		return FFileHelper::SaveStringToFile(ChatSessionJson(Root), *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	}

	TSharedPtr<FPtyHost> StartChatHelper(const FChatLaunchRequest& Request, const FChatProgram& Program, FString& OutError)
	{
		const TSharedRef<FJsonObject> Config = MakeShared<FJsonObject>();
		Config->SetStringField(TEXT("cli"), Request.ProviderId);
		Config->SetStringField(TEXT("name"), ChatAiName(Request.ProviderId));
		Config->SetStringField(TEXT("exe"), Program.Exe);
		Config->SetArrayField(TEXT("exeArgs"), ChatSessionStrings(Program.ExeArgs));
		Config->SetArrayField(TEXT("args"), ChatSessionStrings(Program.Args));
		Config->SetStringField(TEXT("cwd"), Request.ProjectRoot);
		Config->SetStringField(TEXT("model"), Request.Model);
		Config->SetStringField(TEXT("effort"), Request.Effort);
		Config->SetStringField(TEXT("mode"), Request.Mode);
		Config->SetStringField(TEXT("prompt"), Program.Prompt);
		Config->SetStringField(TEXT("home"), Request.UserDir / TEXT("antigravity"));
		if (Program.Mcp.IsValid())
		{
			Config->SetObjectField(TEXT("mcp"), Program.Mcp);
		}
		FString HandOver;
		if (!Request.Conversation.IsEmpty())
		{
			Config->SetStringField(TEXT("resume"), Request.Conversation);
			if (!Request.ItemsJson.IsEmpty())
			{
				// The helper reads it once and deletes it. When it can't be written, the helper says so and goes on without.
				HandOver = Request.UserDir / TEXT("chat") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
				const FString File = HandOver / TEXT("items.json");
				FFileHelper::SaveStringToFile(Request.ItemsJson, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
				Config->SetStringField(TEXT("restore"), File);
			}
		}

		FChatHostSpec Spec;
		Spec.NodeExe = Program.NodeExe;
		Spec.HostJs = Request.PtyHostDir / TEXT("chat.js");
		Spec.WorkingDir = Request.ProjectRoot;
		Spec.ConfigJson = ChatSessionJson(Config);
		TSharedPtr<FPtyHost> Host = FPtyHost::StartChat(Spec, OutError);
		if (!Host.IsValid() && !HandOver.IsEmpty())
		{
			IFileManager::Get().DeleteDirectory(*HandOver, false, true);
		}
		return Host;
	}

	FTerminalLaunchResult LaunchChat(const FChatLaunchRequest& Request)
	{
		FTerminalLaunchResult Result;
		FChatProgram Program;
		Result.Issues = ProbePrerequisites(Request, Program.NodeExe, Program.Exe);
		if (Result.Issues.Num() > 0)
		{
			Result.Error = Result.Issues[0].Message;
			return Result;
		}
		FString FilesError;
		if (!EnsureProjectMemoryFiles(Request.ProjectRoot, Request.Facts, FilesError))
		{
			UE_LOG(LogAgenUnLink, Warning, TEXT("Project memory files: %s"), *FilesError);
		}

		FMcpLaunchInfo Info;
		Info.McpServerJs = Request.McpServerJs;
		Info.NodeExe = Program.NodeExe;
		Info.Port = Request.BridgePort;
		Info.Token = Request.BridgeToken;
		Info.ProjectRoot = Request.ProjectRoot;
		Info.CliId = Request.ProviderId;
		Program.Prompt = ChatSystemPrompt();
		if (Request.BridgePort == 0)
		{
			Result.McpProblem = TEXT("the editor bridge is not running; see Settings, Bridge server");
		}
		else if (Request.ProviderId == TEXT("antigravity"))
		{
			// Its chat has a settings folder of its own, so the user's is left alone.
			const TSharedPtr<FJsonObject> Merged = ChatSessionParse(MergeAntigravityMcpConfig(FString(), Info));
			const TSharedPtr<FJsonObject>* Servers = nullptr;
			const TSharedPtr<FJsonObject>* Server = nullptr;
			if (Merged.IsValid() && Merged->TryGetObjectField(TEXT("mcpServers"), Servers) && (*Servers)->TryGetObjectField(McpServerKey, Server))
			{
				Program.Mcp = *Server;
			}
		}
		else
		{
			const bool bPrompt = Request.ProviderId == TEXT("claude") && CliHelpMentions(Program.Exe, TEXT("--append-system-prompt"));
			Program.Args = WireCli(Request.ProviderId, Info, SessionFilesDir(), FString(), bPrompt, Result.McpProblem, Program.Prompt);
		}
		if (!Result.McpProblem.IsEmpty())
		{
			UE_LOG(LogAgenUnLink, Warning, TEXT("The chat starts without the agen_* tools: %s."), *Result.McpProblem);
		}
		Result.Host = StartChatHelper(Request, Program, Result.Error);
		return Result;
	}

	FChatSession& FChatSession::Get()
	{
		static FChatSession Session(&LaunchChat, UserDataRoot(), ProjectDataDir());
		return Session;
	}

	FChatSession::FChatSession(FLaunch InLaunch, const FString& InUserDir, const FString& InDataDir)
		: Launch(MoveTemp(InLaunch))
		, UserDir(InUserDir)
		, DataDir(InDataDir)
		, Choices(FChatPrefs::Load(ChatSessionPrefsFile(InUserDir)))
	{
		Chat.OnReset = [this]
		{
			// An empty conversation is a new one. Otherwise the old items are back, and the latest reply can still be undone.
			if (Chat.Items.IsEmpty())
			{
				FChatUndo::Get().Clear();
			}
			else if (!Chat.IsBusy())
			{
				FChatUndo::Get().End();
			}
			OnReset.Broadcast();
		};
		Chat.OnItem = [this](const FChatItem& Item, bool bNew)
		{
			if (bNew && Item.Kind() == TEXT("user"))
			{
				FChatUndo::Get().Begin(Item.Id());
				// Claude keeps transcripts that History reads; for the others, History gets a line of our own.
				if (Chat.Items.Num() == 1 && AiId() != TEXT("claude"))
				{
					AppendSessionStart(DataDir, AiId(), FDateTime::UtcNow());
				}
			}
			else if (bNew && Item.Kind() == TEXT("turn"))
			{
				FChatUndo::Get().End();
			}
			OnItem.Broadcast(Item, bNew);
		};
		Chat.OnSession = [this]
		{
			if (Chat.Cli == TEXT("claude") && !Chat.Email.IsEmpty() && Chat.Email != Choices.LastEmail)
			{
				Choices.LastEmail = Chat.Email;
				SavePrefs();
			}
			OnChanged.Broadcast();
		};
		Chat.OnRejected = [this](const FString& Reason, const TSharedRef<FJsonObject>& Command)
		{
			// Back into the message box, unless the user has begun another one.
			FChatItem Sent{ Command };
			if (Draft.IsEmpty())
			{
				Draft = Sent.Str(TEXT("text"));
			}
			if (Attachments.IsEmpty())
			{
				Attachments = Sent.List(TEXT("attachments"));
			}
			DraftProblem = Reason;
			OnChanged.Broadcast();
		};
	}

	FChatSession::~FChatSession()
	{
		FTSTicker::RemoveTicker(TickHandle);
	}

	void FChatSession::SavePrefs() const
	{
		if (!Choices.Save(ChatSessionPrefsFile(UserDir)))
		{
			UE_LOG(LogAgenUnLink, Warning, TEXT("The chat's choices could not be saved in %s."), *UserDir);
		}
	}

	bool FChatSession::IsChatView()
	{
		if (Choices.View.IsEmpty())
		{
			SetChatView(!FPaths::FileExists(DataDir / TEXT("sessions.jsonl")));
		}
		return Choices.View == TEXT("chat");
	}

	void FChatSession::SetChatView(bool bChat)
	{
		Choices.View = bChat ? TEXT("chat") : TEXT("terminal");
		SavePrefs();
	}

	void FChatSession::SetNotNow(const FString& Version)
	{
		Choices.NotNow.Add(AiId(), Version);
		SavePrefs();
	}

	void FChatSession::EnsureStarted()
	{
		if (!bStarted)
		{
			Start(false);
		}
	}

	void FChatSession::Start(bool bContinue)
	{
		EndHelper();
		bStarted = true;
		LastIssues.Reset();

		const UAgenUnLinkSettings& Settings = *UAgenUnLinkSettings::Get();
		const FChatPrefs::FPerAi Ai = Choices.Ai.FindRef(Choices.Cli);
		FChatLaunchRequest Request;
		Request.ProviderId = Choices.Cli;
		Request.PathOverride = Settings.PathOverrideOf(Request.ProviderId);
		Request.PtyHostDir = DefaultPtyHostDir();
		Request.McpServerJs = DefaultMcpServerJs();
		Request.ProjectRoot = ProjectRoot();
		Request.DataDir = DataDir;
		Request.BridgePort = FAgenBridgeServer::Get().Port();
		Request.BridgeToken = FAgenBridgeServer::Get().Token();
		Request.Facts.EngineVersion = FEngineVersion::Current().ToString(EVersionComponent::Patch);
		Request.Facts.ProjectName = FApp::GetProjectName();
		Request.Model = Ai.Model;
		Request.Effort = Ai.Effort;
		Request.Mode = Choices.Mode;
		Request.UserDir = UserDir;
		if (bContinue && !Chat.Conversation.IsEmpty())
		{
			Request.Conversation = Chat.Conversation;
			TArray<TSharedPtr<FJsonValue>> Items;
			for (const FChatItem& Item : Chat.Items)
			{
				Items.Add(MakeShared<FJsonValueObject>(Item.Data));
			}
			FJsonSerializer::Serialize(Items, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Request.ItemsJson));
		}

		Pending.AddDefaulted_GetRef().Result = Async(EAsyncExecution::Thread, [Run = Launch, Request] { return Run(Request); });
		if (!TickHandle.IsValid())
		{
			TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
			{
				Tick();
				return true;
			}));
		}
		Chat.Phase = TEXT("starting");
		Chat.Error.Reset();
		OnChanged.Broadcast();
	}

	void FChatSession::EndHelper()
	{
		for (FPending& Launching : Pending)
		{
			Launching.bAbandoned = true;
		}
		Client.Disconnect();
		Host.Reset();
	}

	void FChatSession::Fail(const FString& Why)
	{
		FChatUndo::Get().End();
		Chat.Phase = TEXT("offline");
		Chat.Error = Why;
		OnChanged.Broadcast();
	}

	void FChatSession::Retry()
	{
		if (Host.IsValid() && Client.IsConnected() && Chat.Phase != TEXT("offline"))
		{
			Send(TEXT("restart"));
			return;
		}
		Start(true);
	}

	void FChatSession::SwitchAi(const FString& ProviderId)
	{
		if (FindCliProvider(ProviderId) == nullptr || ProviderId == AiId())
		{
			return;
		}
		Choices.Cli = ProviderId;
		SavePrefs();
		EndHelper();
		Chat.Clear();
		Start(false);
	}

	void FChatSession::Stop()
	{
		EndHelper();
		bStarted = false;
		Chat.Phase = TEXT("offline");
		OnChanged.Broadcast();
	}

	void FChatSession::Shutdown()
	{
		EndHelper();
		for (FPending& Launching : Pending)
		{
			Launching.Result.Wait();
		}
		Pending.Reset();   // ends the helpers that came too late
		FTSTicker::RemoveTicker(TickHandle);
		TickHandle.Reset();
	}

	void FChatSession::Send(const TCHAR* Type)
	{
		const TSharedRef<FJsonObject> Command = MakeShared<FJsonObject>();
		Command->SetStringField(TEXT("t"), Type);
		Send(Command);
	}

	void FChatSession::Send(const TSharedRef<FJsonObject>& Command)
	{
		const FChatItem Read{ Command };
		const FString Type = Read.Str(TEXT("t"));
		if (Type == TEXT("send"))
		{
			Command->SetStringField(TEXT("news"), FChatUndo::Get().TakeNews());
		}
		else if (Type == TEXT("setModel") || Type == TEXT("setEffort") || Type == TEXT("setMode"))
		{
			FChatPrefs::FPerAi& Ai = Choices.Ai.FindOrAdd(AiId());
			if (Type == TEXT("setModel"))
			{
				Ai.Model = Read.Str(TEXT("model"));
			}
			else if (Type == TEXT("setEffort"))
			{
				Ai.Effort = Read.Str(TEXT("effort"));
			}
			else
			{
				Choices.Mode = Read.Str(TEXT("mode")) == TEXT("auto") ? TEXT("auto") : TEXT("ask");
			}
			SavePrefs();
		}
		Client.SendMessage(ChatSessionJson(Command));
	}

	void FChatSession::Tick()
	{
		for (int32 Index = Pending.Num() - 1; Index >= 0; --Index)
		{
			if (!Pending[Index].Result.IsReady())
			{
				continue;
			}
			FTerminalLaunchResult Result = Pending[Index].Result.Consume();
			const bool bAbandoned = Pending[Index].bAbandoned;
			Pending.RemoveAt(Index);
			if (bAbandoned)
			{
				continue;
			}
			LastIssues = MoveTemp(Result.Issues);
			Host = MoveTemp(Result.Host);
			if (Host.IsValid())
			{
				Client.Connect(Host->Port(), Host->Token(), ChatSessionMaxFrame);
			}
			else
			{
				Fail(Result.Error);
			}
		}

		FTermEvent Event;
		for (int32 Budget = 1024 * 1024; Budget > 0 && Client.Poll(Event); Budget -= Event.Bytes.Num() + 1)
		{
			if (Event.Type == ETermEvent::Message)
			{
				const FUTF8ToTCHAR Json(reinterpret_cast<const ANSICHAR*>(Event.Bytes.GetData()), Event.Bytes.Num());
				Chat.Apply(FString::ConstructFromPtrSize(Json.Get(), Json.Length()));
			}
			else if (Event.Type == ETermEvent::Disconnected)
			{
				Host.Reset();
				Fail(TEXT("The chat helper stopped."));
				break;
			}
		}
	}
}
