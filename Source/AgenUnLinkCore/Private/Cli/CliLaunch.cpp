#include "Cli/CliLaunch.h"
#include "Cli/Toml.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/SecureHash.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Policies/PrettyJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace AgenUnLink
{
	namespace
	{
		using FCliLaunchCondensedWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;
		using FCliLaunchCondensedWriterFactory = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;
		using FCliLaunchPrettyWriter = TJsonWriter<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>;
		using FCliLaunchPrettyWriterFactory = TJsonWriterFactory<TCHAR, TPrettyJsonPrintPolicy<TCHAR>>;

		const TCHAR* const CliLaunchNodeCommand = TEXT("node");
		const TCHAR* const CliLaunchServersKey = TEXT("mcpServers");
		const TCHAR* const CliLaunchCommandKey = TEXT("command");
		const TCHAR* const CliLaunchArgsKey = TEXT("args");
		const TCHAR* const CliLaunchEnvKey = TEXT("env");

		// AGEN_UNLINK_CLI values: each builder writes its own, whatever FMcpLaunchInfo::CliId says.
		const TCHAR* const CliLaunchClaudeId = TEXT("claude");
		const TCHAR* const CliLaunchAntigravityId = TEXT("antigravity");
		const TCHAR* const CliLaunchCodexId = TEXT("codex");

		/** Existing Antigravity configuration nested deeper than this is not parsed. Same bound as the bridge envelope. */
		constexpr int32 CliLaunchMaxJsonDepth = 64;

		constexpr TCHAR CliLaunchByteOrderMark = TCHAR(0xFEFF);

		/** S with every backslash replaced by a slash and nothing else changed. */
		FString CliLaunchFwd(const FString& S)
		{
			FString Out = S;
			const int32 Len = Out.Len();
			for (int32 Index = 0; Index < Len; ++Index)
			{
				if (Out[Index] == TEXT('\\'))
				{
					Out[Index] = TEXT('/');
				}
			}
			return Out;
		}

		FString CliLaunchNode(const FMcpLaunchInfo& Info)
		{
			return Info.NodeExe.IsEmpty() ? FString(CliLaunchNodeCommand) : Info.NodeExe;
		}

		/** How the MCP server gets the session token. Other local programs can read argv, so there it only names a file. */
		enum class ECliLaunchToken { Value, File };

		/** The four environment variables of the MCP server entry, in the order every builder writes them. */
		TArray<TPair<FString, FString>> CliLaunchEnvPairs(const FMcpLaunchInfo& Info, const TCHAR* OwnCliId, ECliLaunchToken TokenAs)
		{
			TArray<TPair<FString, FString>> Pairs;
			Pairs.Reserve(4);
			Pairs.Emplace(FString(TEXT("AGEN_UNLINK_PORT")), FString::FromInt(Info.Port));
			if (TokenAs == ECliLaunchToken::Value)
			{
				Pairs.Emplace(FString(TEXT("AGEN_UNLINK_TOKEN")), Info.Token);
			}
			else
			{
				Pairs.Emplace(FString(TEXT("AGEN_UNLINK_TOKEN_FILE")), CliLaunchFwd(Info.TokenFile));
			}
			Pairs.Emplace(FString(TEXT("AGEN_UNLINK_PROJECT_ROOT")), CliLaunchFwd(Info.ProjectRoot));
			Pairs.Emplace(FString(TEXT("AGEN_UNLINK_CLI")), FString(OwnCliId));
			return Pairs;
		}

		/**
		 * True when the brackets or string literals of Text rule it out before parsing: it opens more than
		 * CliLaunchMaxJsonDepth nested objects and arrays, or it closes one with the other kind of bracket, or it closes one
		 * that was never opened, or it ends inside a string literal. One pass, no parsing: brackets inside string literals do
		 * not count, and a backslash inside a literal consumes the next character.
		 *
		 * The pairing check is not left to the parser because the engine reader pops its state on either closer without
		 * looking at what it closes. Deserialize then returns true for `{"a":[}}` with a null object under "a" (a fatal assert
		 * when the tree is serialized), and for `{"mcpServers":{...,"x":]}` with the servers object replaced by an empty array.
		 *
		 * Text that ends inside a literal is not left to the parser either: after a backslash the engine reader reads the
		 * next character without checking for the end of the text, a fatal assert in editor builds when the backslash is the
		 * last character.
		 */
		bool CliLaunchHasUnusableBrackets(const FString& Text)
		{
			TCHAR Openers[CliLaunchMaxJsonDepth];
			int32 Depth = 0;
			bool bInString = false;
			const int32 Len = Text.Len();
			for (int32 Index = 0; Index < Len; ++Index)
			{
				const TCHAR C = Text[Index];
				if (bInString)
				{
					if (C == TEXT('\\'))
					{
						++Index;
					}
					else if (C == TEXT('"'))
					{
						bInString = false;
					}
					continue;
				}

				switch (C)
				{
				case TEXT('"'):
					bInString = true;
					break;
				case TEXT('{'):
				case TEXT('['):
					if (Depth == CliLaunchMaxJsonDepth)
					{
						return true;
					}
					Openers[Depth++] = C;
					break;
				case TEXT('}'):
				case TEXT(']'):
					if (Depth == 0 || Openers[Depth - 1] != (C == TEXT('}') ? TEXT('{') : TEXT('[')))
					{
						return true;
					}
					--Depth;
					break;
				default:
					break;
				}
			}
			return bInString;
		}

		/** The root object of existing Antigravity configuration text, or null when the text cannot be kept. */
		TSharedPtr<FJsonObject> CliLaunchParseExistingRoot(const FString& Text)
		{
			if (CliLaunchHasUnusableBrackets(Text))
			{
				return nullptr;
			}

			TSharedPtr<FJsonObject> Root;
			const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Text);
			if (!FJsonSerializer::Deserialize(Reader, Root, FJsonSerializer::EFlags::StoreNumbersAsStrings))
			{
				return nullptr;
			}
			return Root;
		}
	}

	FString BuildClaudeMcpConfigJson(const FMcpLaunchInfo& Info)
	{
		if (Info.McpServerJs.IsEmpty())
		{
			return FString();
		}

		FString Result;
		const TSharedRef<FCliLaunchCondensedWriter> Writer = FCliLaunchCondensedWriterFactory::Create(&Result);
		Writer->WriteObjectStart();
		Writer->WriteObjectStart(CliLaunchServersKey);
		Writer->WriteObjectStart(McpServerKey);
		Writer->WriteValue(CliLaunchCommandKey, CliLaunchNode(Info));
		Writer->WriteArrayStart(CliLaunchArgsKey);
		Writer->WriteValue(CliLaunchFwd(Info.McpServerJs));
		Writer->WriteArrayEnd();
		Writer->WriteObjectStart(CliLaunchEnvKey);
		for (const TPair<FString, FString>& Pair : CliLaunchEnvPairs(Info, CliLaunchClaudeId, ECliLaunchToken::Value))
		{
			Writer->WriteValue(Pair.Key, Pair.Value);
		}
		Writer->WriteObjectEnd();
		Writer->WriteObjectEnd();
		Writer->WriteObjectEnd();
		Writer->WriteObjectEnd();
		Writer->Close();
		return Result;
	}

	FString ClaudeMcpConfigFileName(const FString& ProjectRoot)
	{
		// FString::ToLower lower-cases ASCII letters only, so the name is the same on every machine and locale.
		const FString Lower = ProjectRoot.ToLower();
		const FTCHARToUTF8 Utf8(*Lower, Lower.Len());
		const FString Hash = FMD5::HashBytes(reinterpret_cast<const uint8*>(Utf8.Get()), static_cast<uint64>(Utf8.Length()));
		return FString::Printf(TEXT("agenunlink-mcp-%s.json"), *Hash.Left(8));
	}

	TArray<FString> BuildClaudeArgs(const FString& ConfigFilePath, bool bSupportsAppendSystemPrompt, const FString& SystemPrompt)
	{
		TArray<FString> Args;
		if (ConfigFilePath.IsEmpty())
		{
			// No config file means no tools; steering the CLI towards tools it does not have helps nobody.
			return Args;
		}

		Args.Add(TEXT("--mcp-config"));
		Args.Add(ConfigFilePath);
		if (bSupportsAppendSystemPrompt && !SystemPrompt.IsEmpty())
		{
			Args.Add(TEXT("--append-system-prompt"));
			Args.Add(SystemPrompt);
		}
		return Args;
	}

	FString MergeAntigravityMcpConfig(const FString& ExistingJsonText, const FMcpLaunchInfo& Info, bool* bOutExistingDiscarded)
	{
		if (bOutExistingDiscarded != nullptr)
		{
			*bOutExistingDiscarded = false;
		}
		if (Info.McpServerJs.IsEmpty())
		{
			return FString();
		}

		const bool bHasByteOrderMark = ExistingJsonText.Len() > 0 && ExistingJsonText[0] == CliLaunchByteOrderMark;
		const FString Text = bHasByteOrderMark ? ExistingJsonText.RightChop(1) : ExistingJsonText;

		TSharedPtr<FJsonObject> Root;
		if (!Text.TrimStartAndEnd().IsEmpty())
		{
			Root = CliLaunchParseExistingRoot(Text);
			const TSharedPtr<FJsonValue> Servers = Root.IsValid() ? Root->TryGetField(FStringView(CliLaunchServersKey)) : nullptr;
			if (Servers.IsValid() && Servers->Type != EJson::Object && Servers->Type != EJson::Null)
			{
				Root.Reset();   // something of the user's that no server can be added to
			}
			if (!Root.IsValid() && bOutExistingDiscarded != nullptr)
			{
				*bOutExistingDiscarded = true;
			}
		}
		if (!Root.IsValid())
		{
			Root = MakeShared<FJsonObject>();
		}

		// Decide by Type: the non-Try accessors log an error on a type mismatch.
		TSharedPtr<FJsonObject> Servers;
		const TSharedPtr<FJsonValue> ServersValue = Root->TryGetField(FStringView(CliLaunchServersKey));
		if (ServersValue.IsValid() && ServersValue->Type == EJson::Object)
		{
			Servers = ServersValue->AsObject();
		}
		if (!Servers.IsValid())
		{
			Servers = MakeShared<FJsonObject>();
			Root->SetObjectField(FStringView(CliLaunchServersKey), Servers);
		}

		TArray<TSharedPtr<FJsonValue>> ArgsArray;
		ArgsArray.Add(MakeShared<FJsonValueString>(CliLaunchFwd(Info.McpServerJs)));

		const TSharedPtr<FJsonObject> Env = MakeShared<FJsonObject>();
		for (const TPair<FString, FString>& Pair : CliLaunchEnvPairs(Info, CliLaunchAntigravityId, ECliLaunchToken::Value))
		{
			Env->SetStringField(FStringView(Pair.Key), Pair.Value);
		}

		const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(FStringView(CliLaunchCommandKey), CliLaunchNode(Info));
		Entry->SetArrayField(FStringView(CliLaunchArgsKey), MoveTemp(ArgsArray));
		Entry->SetObjectField(FStringView(CliLaunchEnvKey), Env);
		Servers->SetObjectField(FStringView(McpServerKey), Entry);

		FString Result;
		const TSharedRef<FCliLaunchPrettyWriter> Writer = FCliLaunchPrettyWriterFactory::Create(&Result);
		FJsonSerializer::Serialize(Root, Writer);
		return Result;
	}

	TArray<FString> BuildCodexArgs(const FMcpLaunchInfo& Info, const FString& SystemPrompt)
	{
		TArray<FString> Args;
		if (Info.McpServerJs.IsEmpty())
		{
			return Args;
		}

		const auto AddOverride = [&Args](FString KeyValue)
		{
			Args.Add(TEXT("-c"));
			Args.Add(MoveTemp(KeyValue));
		};

		const FString Prefix = FString::Printf(TEXT("mcp_servers.%s."), McpServerKey);
		const FString ScriptPath = CliLaunchFwd(Info.McpServerJs);

		AddOverride(Prefix + TEXT("command=") + Toml::Str(CliLaunchNode(Info)));
		AddOverride(Prefix + TEXT("args=") + Toml::StrArray(MakeArrayView(&ScriptPath, 1)));
		AddOverride(Prefix + TEXT("env=") + Toml::InlineTable(CliLaunchEnvPairs(Info, CliLaunchCodexId, ECliLaunchToken::File)));
		AddOverride(Prefix + TEXT("default_tools_approval_mode=") + Toml::Str(TEXT("auto")));
		AddOverride(Prefix + TEXT("startup_timeout_sec=30"));
		if (!SystemPrompt.IsEmpty())
		{
			// An empty override would blank the user's own developer_instructions.
			AddOverride(TEXT("developer_instructions=") + Toml::Str(SystemPrompt));
		}
		return Args;
	}

	const FString& AgentSystemPrompt()
	{
		static const FString Prompt =
			TEXT("You are connected to a LIVE Unreal Editor via agen_* MCP tools that read AND modify it. Rules: query ")
			TEXT("editor state with tools (agen_get_level_hierarchy, agen_find_actors, agen_get_actor, ")
			TEXT("agen_read_console) instead of asking the user; perform editor operations with tools ")
			TEXT("(agen_create_actor, agen_set_component_properties, agen_manage_level, agen_playmode) instead of ")
			TEXT("writing editor scripts; call agen_get_actor before setting properties; after editing C++ run ")
			TEXT("agen_refresh_assets then poll agen_get_compile_errors; if a tool call fails because the editor is busy, ")
			TEXT("retry, don't abandon tools; level edits are unsaved, so ask before saving.");
		return Prompt;
	}

	const FString& ChatSystemPrompt()
	{
		static const FString Prompt = AgentSystemPrompt() +
			TEXT(" The user is in a simple chat window and may be new to Unreal. Every use of agen_execute_code, agen_execute_console_command ")
			TEXT("or a shell command interrupts them with a question, so use those only when no other tool can do the job, and do not run ")
			TEXT("code or take screenshots just to double-check a simple edit. Keep replies short and in plain words.");
		return Prompt;
	}

	FString SerializeArgvJson(TConstArrayView<FString> Args)
	{
		FString Result;
		const TSharedRef<FCliLaunchCondensedWriter> Writer = FCliLaunchCondensedWriterFactory::Create(&Result);
		Writer->WriteArrayStart();
		for (const FString& Arg : Args)
		{
			Writer->WriteValue(Arg);
		}
		Writer->WriteArrayEnd();
		Writer->Close();
		return Result;
	}
}
