#include "History/HistoryJsonl.h"
#include "History/Conversation.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace AgenUnLink
{
	namespace
	{
		/** Deepest object/array nesting a line may have; the root object is level 1. */
		constexpr int32 HistJsonlMaxNestingDepth = 64;

		/**
		 * True when Line opens more than MaxDepth objects/arrays inside each other, closed or not.
		 *
		 * The engine's JSON reader has no depth limit and the tree it builds is destroyed recursively,
		 * one level per stack frame, so a deeply nested line must be refused before it is parsed.
		 * A loop on purpose, never a recursion. It follows the reader's tokens: a string runs from a
		 * quote to the next unescaped quote, a backslash inside a string consumes the unit after it,
		 * and outside strings every '{' or '[' opens a level and every '}' or ']' closes one.
		 */
		bool HistJsonlIsNestedDeeperThan(const FString& Line, const int32 MaxDepth)
		{
			int32 Depth = 0;
			bool bInString = false;
			const int32 Len = Line.Len();
			for (int32 Index = 0; Index < Len; ++Index)
			{
				const TCHAR Unit = Line[Index];
				if (bInString)
				{
					if (Unit == TEXT('\\'))
					{
						++Index; // the escaped unit can never end the string
					}
					else if (Unit == TEXT('"'))
					{
						bInString = false;
					}
					continue;
				}

				switch (Unit)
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

		/** True for an empty or whitespace-only line. */
		bool HistJsonlIsBlank(const FString& Line)
		{
			for (const TCHAR Unit : Line)
			{
				if (!FChar::IsWhitespace(Unit))
				{
					return false;
				}
			}
			return true;
		}
	}

	namespace HistoryJsonl
	{
		void ForEachObject(const FString& Text, const TFunctionRef<void(const FJsonObject&)> Fn)
		{
			TArray<FString> Lines;
			Text.ParseIntoArrayLines(Lines, /*bInCullEmpty*/ true);
			for (FString& Line : Lines)
			{
				if (HistJsonlIsBlank(Line) || HistJsonlIsNestedDeeperThan(Line, HistJsonlMaxNestingDepth))
				{
					continue;
				}

				// Deserialize fails for malformed text, for a root that is not an object and for
				// anything but whitespace after the root value. One bad line never stops the rest.
				TSharedPtr<FJsonObject> Object;
				const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(MoveTemp(Line));
				if (FJsonSerializer::Deserialize(Reader, Object) && Object.IsValid())
				{
					Fn(*Object);
				}
			}
		}

		FString StringOrEmpty(const FJsonObject& Object, const FStringView Key)
		{
			// TryGetStringField alone, on purpose: it also reads a number or a boolean as its text,
			// as the original's (string) cast does. Do not replace it by a type-strict reader.
			FString Value;
			if (!Object.TryGetStringField(Key, Value))
			{
				Value.Reset();
			}
			return Value;
		}

		bool ReadFile(const FString& Path, FString& OutText)
		{
			IFileManager& FileManager = IFileManager::Get();
			if (!FileManager.FileExists(*Path))
			{
				return false;
			}

			// The file is read whole, and LoadFileToString has no size check of its own.
			if (!IsHistoryFileSizeAllowed(FileManager.FileSize(*Path)))
			{
				return false;
			}

			// AllowWrite: a transcript that a running CLI holds open for writing is still read.
			return FFileHelper::LoadFileToString(OutText, *Path, FFileHelper::EHashOptions::None, FILEREAD_Silent | FILEREAD_AllowWrite);
		}

		bool AppendLine(const FString& Path, const FString& Line)
		{
			return FFileHelper::SaveStringToFile(Line + TEXT("\n"), *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM, &IFileManager::Get(), FILEWRITE_Append);
		}
	}
}
