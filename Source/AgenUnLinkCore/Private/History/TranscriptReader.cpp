#include "History/TranscriptReader.h"
#include "History/HistoryJsonl.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

// Every comparison of a "type", a tool name or a conversation id is case-sensitive, so it is spelled
// with Equals(..., ESearchCase::CaseSensitive): FString::operator== ignores case.

namespace AgenUnLink
{
	namespace
	{
		const TCHAR* const HistReadWroteMarker = TEXT("\u270E wrote ");
		const TCHAR* const HistReadEditedMarker = TEXT("\u270E edited ");
		const TCHAR* const HistReadRanMarker = TEXT("\u25B6 ran: ");
		const TCHAR* const HistReadNoFileName = TEXT("(file)");

		/** Grouping key of Antigravity records without a conversationId. */
		const TCHAR* const HistReadNoConversationKey = TEXT("?");

		/** 9999-12-31T23:59:59.999Z in Unix milliseconds: the last instant an FDateTime can hold. */
		constexpr int64 HistReadMaxUnixMilliseconds = 253402300799999;

		bool HistReadIsAsciiAlnum(const TCHAR Unit)
		{
			return (Unit >= TEXT('A') && Unit <= TEXT('Z'))
				|| (Unit >= TEXT('a') && Unit <= TEXT('z'))
				|| (Unit >= TEXT('0') && Unit <= TEXT('9'));
		}

		bool HistReadIs(const FString& Value, const TCHAR* Expected)
		{
			return Value.Equals(Expected, ESearchCase::CaseSensitive);
		}

		/** The object behind a JSON value, or null when the value is anything else. */
		const FJsonObject* HistReadAsObject(const TSharedPtr<FJsonValue>& Value)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (Value.IsValid() && Value->TryGetObject(Object) && Object && Object->IsValid())
			{
				return Object->Get();
			}
			return nullptr;
		}

		/** The object in a field, or null when the field is missing or anything else. */
		const FJsonObject* HistReadObjectField(const FJsonObject& Parent, const FStringView Key)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (Parent.TryGetObjectField(Key, Object) && Object && Object->IsValid())
			{
				return Object->Get();
			}
			return nullptr;
		}

		/** "(file)" for an empty path; otherwise the text after the last '/' or '\' (empty when the path ends with one). */
		FString HistReadFileNameOf(const FString& FilePath)
		{
			if (FilePath.IsEmpty())
			{
				return HistReadNoFileName;
			}
			int32 NameStart = 0;
			for (int32 Index = FilePath.Len() - 1; Index >= 0; --Index)
			{
				if (FilePath[Index] == TEXT('/') || FilePath[Index] == TEXT('\\'))
				{
					NameStart = Index + 1;
					break;
				}
			}
			return FilePath.RightChop(NameStart);
		}

		/** The trimmed prompt of a user message. False when the message carries no prompt text. */
		bool HistReadPromptText(const FJsonObject& Message, FString& OutPrompt)
		{
			const TSharedPtr<FJsonValue> Content = Message.TryGetField(TEXT("content"));
			if (!Content.IsValid())
			{
				return false;
			}

			FString Prompt;
			if (Content->Type == EJson::String)
			{
				Content->TryGetString(Prompt);
			}
			else if (Content->Type == EJson::Array)
			{
				const TArray<TSharedPtr<FJsonValue>>* Elements = nullptr;
				if (!Content->TryGetArray(Elements) || !Elements)
				{
					return false;
				}
				TArray<FString> Blocks;
				for (const TSharedPtr<FJsonValue>& ElementValue : *Elements)
				{
					const FJsonObject* Element = HistReadAsObject(ElementValue);
					if (!Element)
					{
						continue;
					}
					const FString Type = HistoryJsonl::StringOrEmpty(*Element, TEXT("type"));
					if (HistReadIs(Type, TEXT("tool_result")))
					{
						return false; // a tool result echoed back to the model, not something the user typed
					}
					if (HistReadIs(Type, TEXT("text")))
					{
						Blocks.Add(HistoryJsonl::StringOrEmpty(*Element, TEXT("text")));
					}
				}
				Prompt = FString::Join(Blocks, TEXT("\n"));
			}
			else
			{
				return false;
			}

			Prompt.TrimStartAndEndInline();
			if (Prompt.IsEmpty())
			{
				return false;
			}
			OutPrompt = MoveTemp(Prompt);
			return true;
		}

		/** Adds the Action turn of one tool_use element; tools that change nothing add no turn. */
		void HistReadAddActionTurn(const FJsonObject& ToolUse, TArray<FHistoryTurn>& Turns)
		{
			const FString Name = HistoryJsonl::StringOrEmpty(ToolUse, TEXT("name"));
			const FJsonObject* Input = HistReadObjectField(ToolUse, TEXT("input"));
			const auto InputString = [Input](const FStringView Key)
			{
				return Input ? HistoryJsonl::StringOrEmpty(*Input, Key) : FString();
			};

			FHistoryTurn Turn;
			Turn.Kind = EHistoryTurnKind::Action;
			if (HistReadIs(Name, TEXT("Write")))
			{
				Turn.ActionKind = EHistoryActionKind::FileWrite;
				Turn.Detail = InputString(TEXT("file_path"));
				Turn.Text = HistReadWroteMarker + HistReadFileNameOf(Turn.Detail);
			}
			else if (HistReadIs(Name, TEXT("Edit")) || HistReadIs(Name, TEXT("MultiEdit")))
			{
				Turn.ActionKind = EHistoryActionKind::FileEdit;
				Turn.Detail = InputString(TEXT("file_path"));
				Turn.Text = HistReadEditedMarker + HistReadFileNameOf(Turn.Detail);
			}
			else if (HistReadIs(Name, TEXT("NotebookEdit")))
			{
				Turn.ActionKind = EHistoryActionKind::FileEdit;
				Turn.Detail = InputString(TEXT("notebook_path"));
				Turn.Text = HistReadEditedMarker + HistReadFileNameOf(Turn.Detail);
			}
			else if (HistReadIs(Name, TEXT("Bash")))
			{
				const FString Command = InputString(TEXT("command"));
				const FString Description = InputString(TEXT("description"));
				Turn.ActionKind = EHistoryActionKind::ShellCommand;
				Turn.Text = HistReadRanMarker + ClipTitle(Command);
				Turn.Detail = Description.TrimStartAndEnd().IsEmpty() ? Command : Description + TEXT("\n") + Command;
			}
			else
			{
				return;
			}

			// The detail is what the row expands to: nothing when the marker already shows all of it.
			Turn.Detail.TrimStartAndEndInline();
			if (!Turn.Detail.IsEmpty() && Turn.Text.EndsWith(Turn.Detail, ESearchCase::CaseSensitive))
			{
				Turn.Detail.Reset();
			}
			Turns.Add(MoveTemp(Turn));
		}

		/** Adds the Reply and Action turns of one assistant message. Thinking and unknown blocks are dropped. */
		void HistReadAddAssistantTurns(const FJsonObject& Message, TArray<FHistoryTurn>& Turns)
		{
			const TArray<TSharedPtr<FJsonValue>>* Content = nullptr;
			if (!Message.TryGetArrayField(TEXT("content"), Content) || !Content)
			{
				return;
			}
			for (const TSharedPtr<FJsonValue>& ElementValue : *Content)
			{
				const FJsonObject* Element = HistReadAsObject(ElementValue);
				if (!Element)
				{
					continue;
				}
				const FString Type = HistoryJsonl::StringOrEmpty(*Element, TEXT("type"));
				if (HistReadIs(Type, TEXT("text")))
				{
					FString Reply = HistoryJsonl::StringOrEmpty(*Element, TEXT("text"));
					Reply.TrimStartAndEndInline();
					if (!Reply.IsEmpty())
					{
						FHistoryTurn Turn;
						Turn.Kind = EHistoryTurnKind::Reply;
						Turn.Text = MoveTemp(Reply);
						Turns.Add(MoveTemp(Turn));
					}
				}
				else if (HistReadIs(Type, TEXT("tool_use")))
				{
					HistReadAddActionTurn(*Element, Turns);
				}
			}
		}

		/**
		 * Start time of an Antigravity record: its "timestamp" in Unix milliseconds. Ticks 0 (unknown) when
		 * the field is absent, not positive, outside int64 or beyond the FDateTime range; FromUnixTimestamp
		 * has no range check of its own, and an out-of-range FDateTime is fatal when it is used later.
		 */
		FDateTime HistReadStartOf(const FJsonObject& Record)
		{
			int64 Milliseconds = 0;
			if (!Record.TryGetNumberField(TEXT("timestamp"), Milliseconds) || Milliseconds < 1 || Milliseconds > HistReadMaxUnixMilliseconds)
			{
				return FDateTime();
			}
			return FDateTime::FromUnixTimestamp(Milliseconds / 1000) + FTimespan::FromMilliseconds(static_cast<double>(Milliseconds % 1000));
		}
	}

	FString EncodeClaudeProjectDir(const FString& ProjectRoot)
	{
		// ASCII only, as the CLI does. FChar::IsAlnum would also keep letters and digits outside ASCII.
		FString Encoded = ProjectRoot;
		for (TCHAR& Unit : Encoded)
		{
			if (!HistReadIsAsciiAlnum(Unit))
			{
				Unit = TEXT('-');
			}
		}
		return Encoded;
	}

	FString ClaudeProjectDir(const FString& HomeDir, const FString& ProjectRoot)
	{
		return HomeDir / TEXT(".claude") / TEXT("projects") / EncodeClaudeProjectDir(ProjectRoot);
	}

	FConversation ParseClaudeTranscript(const FString& Text)
	{
		FConversation Conversation;
		Conversation.Agent = HistoryAgent::Claude;

		FString AiTitle;
		FString FirstPrompt;
		bool bHasFirstPrompt = false;

		HistoryJsonl::ForEachObject(Text, [&Conversation, &AiTitle, &FirstPrompt, &bHasFirstPrompt](const FJsonObject& Line)
		{
			const FString Type = HistoryJsonl::StringOrEmpty(Line, TEXT("type"));
			if (HistReadIs(Type, TEXT("ai-title")))
			{
				AiTitle = HistoryJsonl::StringOrEmpty(Line, TEXT("aiTitle")); // the last one wins
				return;
			}

			const bool bUser = HistReadIs(Type, TEXT("user"));
			if (!bUser && !HistReadIs(Type, TEXT("assistant")))
			{
				return;
			}

			// No check of the JSON type: a non-zero number and the string "true" count as true too.
			bool bIsMeta = false;
			if (Line.TryGetBoolField(TEXT("isMeta"), bIsMeta) && bIsMeta)
			{
				return;
			}

			const FJsonObject* Message = HistReadObjectField(Line, TEXT("message"));
			if (!Message)
			{
				return;
			}

			// Before the line is known to produce a turn: the first usable timestamp is the start time.
			if (Conversation.StartedAt.GetTicks() == 0)
			{
				ParseHistoryTimestamp(HistoryJsonl::StringOrEmpty(Line, TEXT("timestamp")), Conversation.StartedAt);
			}

			if (bUser)
			{
				FString Prompt;
				if (!HistReadPromptText(*Message, Prompt))
				{
					return;
				}
				if (!bHasFirstPrompt)
				{
					FirstPrompt = Prompt;
					bHasFirstPrompt = true;
				}
				FHistoryTurn Turn;
				Turn.Kind = EHistoryTurnKind::You;
				Turn.Text = MoveTemp(Prompt);
				Conversation.Turns.Add(MoveTemp(Turn));
			}
			else
			{
				HistReadAddAssistantTurns(*Message, Conversation.Turns);
			}
		});

		// The AI title is used verbatim and unclipped; only the fallback is clipped.
		if (!AiTitle.TrimStartAndEnd().IsEmpty())
		{
			Conversation.Title = MoveTemp(AiTitle);
		}
		else if (bHasFirstPrompt)
		{
			Conversation.Title = ClipTitle(FirstPrompt);
		}
		else
		{
			Conversation.Title = UntitledSessionTitle;
		}
		return Conversation;
	}

	bool LoadClaudeTranscriptFile(const FString& Path, FConversation& Out)
	{
		FString Text;
		if (!HistoryJsonl::ReadFile(Path, Text))
		{
			return false;
		}

		FConversation Conversation = ParseClaudeTranscript(Text);
		if (Conversation.Turns.Num() == 0)
		{
			return false;
		}

		Conversation.FilePath = Path;
		Conversation.SessionId = FPaths::GetBaseFilename(Path);
		if (Conversation.StartedAt.GetTicks() == 0)
		{
			Conversation.StartedAt = IFileManager::Get().GetTimeStamp(*Path);
		}
		Out = MoveTemp(Conversation);
		return true;
	}

	TArray<FConversation> LoadClaudeHistory(const FString& HomeDir, const FString& ProjectRoot)
	{
		TArray<FConversation> Result;
		if (HomeDir.IsEmpty() || ProjectRoot.IsEmpty())
		{
			return Result; // never a path relative to the process directory
		}

		const FString Dir = ClaudeProjectDir(HomeDir, ProjectRoot);
		TArray<FString> FileNames;
		IFileManager::Get().FindFiles(FileNames, *Dir, TEXT("jsonl")); // files directly inside Dir, bare names
		for (const FString& FileName : FileNames)
		{
			FConversation Conversation;
			if (LoadClaudeTranscriptFile(Dir / FileName, Conversation))
			{
				Result.Add(MoveTemp(Conversation));
			}
		}

		// Newest first. FString::operator< ignores case, so ties are ordered with Compare.
		Result.Sort([](const FConversation& A, const FConversation& B)
		{
			if (A.StartedAt != B.StartedAt)
			{
				return A.StartedAt > B.StartedAt;
			}
			return A.FilePath.Compare(B.FilePath, ESearchCase::CaseSensitive) < 0;
		});
		return Result;
	}

	FString AntigravityHistoryPath(const FString& HomeDir)
	{
		return HomeDir / TEXT(".gemini") / TEXT("antigravity-cli") / TEXT("history.jsonl");
	}

	TArray<FConversation> ParseAntigravityHistory(const FString& Text, const FString& ProjectRoot)
	{
		TArray<FConversation> Result;
		const FString Want = NormalizeProjectPath(ProjectRoot);
		if (Want.IsEmpty())
		{
			return Result; // otherwise records without a workspace would match
		}

		// Keys[i] is the grouping key of Result[i]. Not a TMap: FString map keys ignore case, and the
		// ids "Ab" and "aB" are two conversations.
		TArray<FString> Keys;
		HistoryJsonl::ForEachObject(Text, [&Result, &Keys, &Want](const FJsonObject& Record)
		{
			if (!NormalizeProjectPath(HistoryJsonl::StringOrEmpty(Record, TEXT("workspace"))).Equals(Want, ESearchCase::CaseSensitive))
			{
				return;
			}

			FString Prompt = HistoryJsonl::StringOrEmpty(Record, TEXT("display"));
			Prompt.TrimStartAndEndInline();
			if (Prompt.IsEmpty())
			{
				return;
			}

			FString ConversationId;
			const bool bHasId = Record.TryGetStringField(TEXT("conversationId"), ConversationId);
			const FString Key = bHasId ? ConversationId : FString(HistReadNoConversationKey);

			int32 Index = Keys.IndexOfByPredicate([&Key](const FString& Existing)
			{
				return Existing.Equals(Key, ESearchCase::CaseSensitive);
			});
			if (Index == INDEX_NONE)
			{
				// Only the first record of a conversation supplies its title and start time.
				FConversation Conversation;
				Conversation.Title = ClipTitle(Prompt);
				Conversation.Agent = HistoryAgent::Antigravity;
				Conversation.SessionId = bHasId ? ConversationId : FString();
				Conversation.StartedAt = HistReadStartOf(Record);
				Index = Result.Add(MoveTemp(Conversation));
				Keys.Add(Key);
			}

			FHistoryTurn Turn;
			Turn.Kind = EHistoryTurnKind::You;
			Turn.Text = MoveTemp(Prompt);
			Result[Index].Turns.Add(MoveTemp(Turn));
		});
		return Result;
	}

	TArray<FConversation> LoadAntigravityHistoryFile(const FString& Path, const FString& ProjectRoot)
	{
		FString Text;
		if (!HistoryJsonl::ReadFile(Path, Text))
		{
			return TArray<FConversation>();
		}
		return ParseAntigravityHistory(Text, ProjectRoot);
	}
}
