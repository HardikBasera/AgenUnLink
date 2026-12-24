#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

namespace AgenUnLink
{
	/** One thing in the conversation: a message, a step, an approval card and so on, as the chat helper describes it. */
	struct AGENUNLINKCORE_API FChatItem
	{
		TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();

		FString Id() const { return Str(TEXT("id")); }
		FString Kind() const { return Str(TEXT("kind")); }
		/** Empty when there is no such text. */
		FString Str(const FString& Key) const;
		int32 Int(const FString& Key) const;
		/** The objects of a list; anything else in it is left out. */
		TArray<TSharedRef<FJsonObject>> List(const FString& Key) const;
	};

	struct FChatModelInfo
	{
		FString Id;
		FString Label;
		FString Description;
		TArray<FString> Efforts;
	};

	/** What the chat helper says is true right now. The helper owns the conversation; this is a copy. One thread. */
	class AGENUNLINKCORE_API FChatModel
	{
	public:
		TArray<FChatItem> Items;
		TArray<FChatModelInfo> Models;
		FString Phase = TEXT("offline");
		FString Error;
		FString Title;
		FString Model = TEXT("default");
		FString Effort;
		FString Mode = TEXT("ask");
		FString Email;
		FString Plan;
		FString LoginUrl;
		FString Editor;         // how the AI reaches the editor, in the helper's words
		FString Cli;            // provider id of the AI the helper runs; empty before it has said so
		FString Conversation;   // the AI's own id for it, so that a new helper can go on with it

		TFunction<void()> OnReset;                                           // draw the whole conversation again
		TFunction<void(const FChatItem& Item, bool bNew)> OnItem;            // new, different, or more text
		TFunction<void()> OnSession;
		TFunction<void(const FString& Reason, const TSharedRef<FJsonObject>& Command)> OnRejected;   // not sent; the draft is in Command

		bool IsBusy() const { return Phase == TEXT("working") || Phase == TEXT("waiting"); }

		/** Another AI was picked: forgets the conversation, account and models of the old one. */
		void Clear();
		/** One message of the helper. Anything that is not one is ignored. */
		void Apply(const FString& Json);

	private:
		int32 Find(const FString& Id) const;
		void ReadSession(const FJsonObject& Session);
	};
}
