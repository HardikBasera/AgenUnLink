#include "Chat/ChatModel.h"

#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace AgenUnLink
{
	namespace
	{
		FString ChatModelText(const FJsonObject& From, const TCHAR* Key)
		{
			FString Out;
			From.TryGetStringField(Key, Out);
			return Out;
		}

		TArray<TSharedRef<FJsonObject>> ChatModelObjects(const FJsonObject& From, const FString& Key)
		{
			TArray<TSharedRef<FJsonObject>> Out;
			const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
			if (From.TryGetArrayField(Key, Values))
			{
				for (const TSharedPtr<FJsonValue>& Value : *Values)
				{
					const TSharedPtr<FJsonObject>* Object = nullptr;
					if (Value.IsValid() && Value->TryGetObject(Object) && Object->IsValid())
					{
						Out.Add(Object->ToSharedRef());
					}
				}
			}
			return Out;
		}

		template <typename... ArgTypes>
		void ChatModelTell(const TFunction<void(ArgTypes...)>& Listener, ArgTypes... Args)
		{
			if (Listener)
			{
				Listener(Args...);
			}
		}
	}

	FString FChatItem::Str(const FString& Key) const
	{
		return ChatModelText(*Data, *Key);
	}

	int32 FChatItem::Int(const FString& Key) const
	{
		int32 Out = 0;
		Data->TryGetNumberField(Key, Out);
		return Out;
	}

	TArray<TSharedRef<FJsonObject>> FChatItem::List(const FString& Key) const
	{
		return ChatModelObjects(*Data, Key);
	}

	void FChatModel::Clear()
	{
		Items.Reset();
		Models.Reset();
		for (FString* Text : { &Error, &Title, &Email, &Plan, &LoginUrl, &Editor, &Cli, &Conversation })
		{
			Text->Reset();
		}
		ChatModelTell(OnReset);
	}

	int32 FChatModel::Find(const FString& Id) const
	{
		// The newest change most.
		return Items.FindLastByPredicate([&Id](const FChatItem& Item) { return Item.Id().Equals(Id, ESearchCase::CaseSensitive); });
	}

	void FChatModel::Apply(const FString& Json)
	{
		TSharedPtr<FJsonObject> Event;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json), Event) || !Event.IsValid())
		{
			return;
		}
		const FString Type = ChatModelText(*Event, TEXT("t"));
		const TSharedPtr<FJsonObject>* Object = nullptr;
		if (Type == TEXT("snapshot"))
		{
			Items.Reset();
			for (const TSharedRef<FJsonObject>& Data : ChatModelObjects(*Event, TEXT("items")))
			{
				Items.Add(FChatItem{ Data });
			}
			if (Event->TryGetObjectField(TEXT("session"), Object))
			{
				ReadSession(**Object);
			}
			ChatModelTell(OnReset);
		}
		else if (Type == TEXT("clear"))
		{
			Items.Reset();
			ChatModelTell(OnReset);
		}
		else if (Type == TEXT("session") && Event->TryGetObjectField(TEXT("session"), Object))
		{
			ReadSession(**Object);
		}
		else if (Type == TEXT("item") && Event->TryGetObjectField(TEXT("item"), Object))
		{
			const FChatItem Item{ Object->ToSharedRef() };
			const int32 Index = Find(Item.Id());
			if (Index == INDEX_NONE)
			{
				Items.Add(Item);
			}
			else
			{
				Items[Index] = Item;
			}
			if (OnItem)
			{
				OnItem(Item, Index == INDEX_NONE);
			}
		}
		else if (Type == TEXT("delta"))
		{
			const int32 Index = Find(ChatModelText(*Event, TEXT("id")));
			if (Index != INDEX_NONE)
			{
				const FChatItem Item = Items[Index];
				Item.Data->SetStringField(TEXT("text"), Item.Str(TEXT("text")) + ChatModelText(*Event, TEXT("text")));
				if (OnItem)
				{
					OnItem(Item, false);
				}
			}
		}
		else if (Type == TEXT("rejected") && OnRejected)
		{
			OnRejected(ChatModelText(*Event, TEXT("message")), Event.ToSharedRef());
		}
	}

	void FChatModel::ReadSession(const FJsonObject& Session)
	{
		Phase = ChatModelText(Session, TEXT("phase"));
		Error = ChatModelText(Session, TEXT("error"));
		Title = ChatModelText(Session, TEXT("title"));
		Editor = ChatModelText(Session, TEXT("editor"));
		Cli = ChatModelText(Session, TEXT("cli"));
		Conversation = ChatModelText(Session, TEXT("conversation"));
		Model = ChatModelText(Session, TEXT("model"));
		Effort = ChatModelText(Session, TEXT("effort"));
		Mode = ChatModelText(Session, TEXT("mode"));
		Email.Reset();
		Plan.Reset();
		LoginUrl.Reset();
		const TSharedPtr<FJsonObject>* Part = nullptr;
		if (Session.TryGetObjectField(TEXT("account"), Part))
		{
			Email = ChatModelText(**Part, TEXT("email"));
			Plan = ChatModelText(**Part, TEXT("plan"));
		}
		if (Session.TryGetObjectField(TEXT("login"), Part))
		{
			LoginUrl = ChatModelText(**Part, TEXT("url"));
		}
		Models.Reset();
		for (const TSharedRef<FJsonObject>& Data : ChatModelObjects(Session, TEXT("models")))
		{
			FChatModelInfo& Info = Models.AddDefaulted_GetRef();
			Info.Id = ChatModelText(*Data, TEXT("id"));
			Info.Label = ChatModelText(*Data, TEXT("label"));
			Info.Description = ChatModelText(*Data, TEXT("description"));
			Data->TryGetStringArrayField(TEXT("efforts"), Info.Efforts);
		}
		ChatModelTell(OnSession);
	}
}
