#include "Bridge/BridgeEnvelope.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Policies/CondensedJsonPrintPolicy.h"

namespace AgenUnLink
{
	using FCondensedWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;
	using FCondensedWriterFactory = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;

	namespace
	{
		/** Deepest object/array nesting ParseRequest accepts; the root object is level 1. */
		constexpr int32 MaxRequestNestingDepth = 64;

		/**
		 * True when Line opens more than MaxDepth objects/arrays inside each other.
		 *
		 * The engine's JSON reader has no depth limit and the tree it builds is destroyed recursively,
		 * one level per stack frame, so a deeply nested line must be refused before it is parsed.
		 * This mirrors how TJsonReader tokenizes: a string runs from a quote to the next unescaped
		 * quote, a backslash inside a string consumes the character after it, and outside strings
		 * every '{' or '[' opens a level and every '}' or ']' closes one.
		 */
		bool IsRequestNestedDeeperThan(const FString& Line, const int32 MaxDepth)
		{
			int32 Depth = 0;
			bool bInString = false;
			const int32 Len = Line.Len();
			for (int32 Index = 0; Index < Len; ++Index)
			{
				const TCHAR Char = Line[Index];
				if (bInString)
				{
					if (Char == TEXT('\\'))
					{
						++Index; // the escaped character can never end the string
					}
					else if (Char == TEXT('"'))
					{
						bInString = false;
					}
					continue;
				}

				switch (Char)
				{
				case TEXT('"'):
					bInString = true;
					break;
				case TEXT('{'):
				case TEXT('['):
					if (++Depth > MaxDepth)
					{
						return true;
					}
					break;
				case TEXT('}'):
				case TEXT(']'):
					if (Depth > 0)
					{
						--Depth;
					}
					break;
				default:
					break;
				}
			}
			return false;
		}

		/**
		 * Reads a field only when its JSON type is string. FJsonObject::TryGetStringField is not a
		 * type check: it converts numbers and booleans to text and reports success.
		 */
		bool TryGetRequestString(const FJsonObject& Object, const FStringView FieldName, FString& OutString)
		{
			const TSharedPtr<FJsonValue> Field = Object.TryGetField(FieldName);
			return Field.IsValid() && Field->Type == EJson::String && Field->TryGetString(OutString);
		}

		/**
		 * True for a number the writer would print as `nan` or `inf`: it formats doubles with %.17g,
		 * and neither is JSON. A number kept as text is written as that text and is left alone.
		 */
		bool IsNonFiniteNumber(const FJsonValue& Value)
		{
			double Number = 0.0;
			return Value.Type == EJson::Number
				&& !Value.PreferStringRepresentation()
				&& Value.TryGetNumber(Number)
				&& !FMath::IsFinite(Number);
		}

		bool HasNonFiniteNumber(const FJsonObject& Object);

		bool HasNonFiniteNumber(const TSharedPtr<FJsonValue>& Value)
		{
			if (!Value.IsValid())
			{
				return false;
			}
			switch (Value->Type)
			{
			case EJson::Number:
				return IsNonFiniteNumber(*Value);
			case EJson::Array:
				for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
				{
					if (HasNonFiniteNumber(Item))
					{
						return true;
					}
				}
				return false;
			case EJson::Object:
				{
					const TSharedPtr<FJsonObject>& Object = Value->AsObject();
					return Object.IsValid() && HasNonFiniteNumber(*Object);
				}
			default:
				return false;
			}
		}

		bool HasNonFiniteNumber(const FJsonObject& Object)
		{
			for (const auto& Field : Object.Values)
			{
				if (HasNonFiniteNumber(Field.Value))
				{
					return true;
				}
			}
			return false;
		}

		TSharedRef<FJsonObject> CopyWithNonFiniteNumbersAsNull(const FJsonObject& Object);

		/** Objects and arrays are rebuilt; every other value is shared with the original, which is not modified. */
		TSharedPtr<FJsonValue> CopyWithNonFiniteNumbersAsNull(const TSharedPtr<FJsonValue>& Value)
		{
			if (!Value.IsValid())
			{
				return Value;
			}
			switch (Value->Type)
			{
			case EJson::Number:
				if (IsNonFiniteNumber(*Value))
				{
					return MakeShared<FJsonValueNull>();
				}
				return Value;
			case EJson::Array:
				{
					const TArray<TSharedPtr<FJsonValue>>& Items = Value->AsArray();
					TArray<TSharedPtr<FJsonValue>> Copies;
					Copies.Reserve(Items.Num());
					for (const TSharedPtr<FJsonValue>& Item : Items)
					{
						Copies.Add(CopyWithNonFiniteNumbersAsNull(Item));
					}
					return MakeShared<FJsonValueArray>(MoveTemp(Copies));
				}
			case EJson::Object:
				{
					const TSharedPtr<FJsonObject>& Object = Value->AsObject();
					if (!Object.IsValid())
					{
						return Value;
					}
					return MakeShared<FJsonValueObject>(CopyWithNonFiniteNumbersAsNull(*Object));
				}
			default:
				return Value;
			}
		}

		/** Fields are added in the original's order, so the copy prints its keys in the same order. */
		TSharedRef<FJsonObject> CopyWithNonFiniteNumbersAsNull(const FJsonObject& Object)
		{
			const TSharedRef<FJsonObject> Copy = MakeShared<FJsonObject>();
			Copy->Values.Reserve(Object.Values.Num());
			for (const auto& Field : Object.Values)
			{
				Copy->Values.Add(Field.Key, CopyWithNonFiniteNumbersAsNull(Field.Value));
			}
			return Copy;
		}

		const TCHAR* const ResponseNotSerializable = TEXT("Internal error: could not serialize the response");
	}

	bool ParseRequest(const FString& Line, FBridgeRequest& Out, FString& OutError)
	{
		// Out may be reused between calls: nothing of an earlier request may survive a failure.
		Out = FBridgeRequest();
		Out.Params = MakeShared<FJsonObject>();

		if (IsRequestNestedDeeperThan(Line, MaxRequestNestingDepth))
		{
			OutError = TEXT("Malformed JSON: nesting too deep");
			return false;
		}

		TSharedPtr<FJsonValue> RootValue;
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Line);
		if (!FJsonSerializer::Deserialize(Reader, RootValue) || !RootValue.IsValid())
		{
			OutError = FString::Printf(TEXT("Malformed JSON: %s"), *Reader->GetErrorMessage());
			return false;
		}

		// The reader also accepts an array as the root, and then has no error message of its own.
		const TSharedPtr<FJsonObject>* RootPtr = nullptr;
		if (!RootValue->TryGetObject(RootPtr) || !RootPtr || !RootPtr->IsValid())
		{
			OutError = TEXT("Malformed JSON: the request must be a JSON object");
			return false;
		}
		const FJsonObject& Root = **RootPtr;

		// A non-string id or token counts as absent, like a missing one. The id is filled before the
		// command is checked, so the caller can address the error reply for a request it must refuse.
		TryGetRequestString(Root, TEXT("id"), Out.Id);

		FString Command;
		if (!TryGetRequestString(Root, TEXT("command"), Command) || Command.IsEmpty())
		{
			OutError = TEXT("Missing or invalid command");
			return false;
		}
		Out.Command = MoveTemp(Command);

		TryGetRequestString(Root, TEXT("token"), Out.Token);
		TryGetRequestString(Root, TEXT("project"), Out.Project);

		const TSharedPtr<FJsonObject>* ParamsPtr = nullptr;
		if (Root.TryGetObjectField(TEXT("params"), ParamsPtr) && ParamsPtr && ParamsPtr->IsValid())
		{
			Out.Params = *ParamsPtr;
		}
		return true;
	}

	bool IsFolderWithin(const FString& Folder, const FString& Root)
	{
		const auto Clean = [](const FString& Path)
		{
			FString Out = Path.Replace(TEXT("\\"), TEXT("/"), ESearchCase::CaseSensitive);
			while (Out.RemoveFromEnd(TEXT("/")))
			{
			}
			return Out + TEXT("/");
		};
		return Clean(Folder).StartsWith(Clean(Root), ESearchCase::IgnoreCase);
	}

	FString MakeOk(const FString& Id, const TSharedRef<FJsonObject>& Data)
	{
		// The usual reply has only finite numbers and is written as it is; the copy is the rare path.
		const TSharedRef<FJsonObject> Printable = HasNonFiniteNumber(*Data) ? CopyWithNonFiniteNumbersAsNull(*Data) : Data;

		FString DataStr;
		{
			const TSharedRef<FCondensedWriter> W = FCondensedWriterFactory::Create(&DataStr);
			if (!FJsonSerializer::Serialize(Printable, W))
			{
				// Qualified on purpose: unqualified, argument-dependent lookup also finds the engine's
				// global MakeError template (Templates/ValueOrError.h), which matches better.
				return AgenUnLink::MakeError(Id, ResponseNotSerializable);
			}
		}

		FString Result;
		const TSharedRef<FCondensedWriter> Writer = FCondensedWriterFactory::Create(&Result);
		Writer->WriteObjectStart();
		Writer->WriteValue(TEXT("id"), Id);
		Writer->WriteValue(TEXT("ok"), true);
		Writer->WriteRawJSONValue(TEXT("data"), DataStr);
		Writer->WriteObjectEnd();
		if (!Writer->Close())
		{
			return AgenUnLink::MakeError(Id, ResponseNotSerializable);
		}
		return Result;
	}

	FString MakeError(const FString& Id, const FString& Message)
	{
		FString Result;
		const TSharedRef<FCondensedWriter> Writer = FCondensedWriterFactory::Create(&Result);
		Writer->WriteObjectStart();
		if (Id.IsEmpty())
		{
			Writer->WriteNull(TEXT("id"));
		}
		else
		{
			Writer->WriteValue(TEXT("id"), Id);
		}
		Writer->WriteValue(TEXT("ok"), false);
		Writer->WriteValue(TEXT("error"), Message);
		Writer->WriteObjectEnd();
		Writer->Close();
		return Result;
	}
}
