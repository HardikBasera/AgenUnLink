#include "Cli/Toml.h"

namespace AgenUnLink::Toml
{
	namespace
	{
		/** Appends Value as a TOML basic string. Walks every code unit by index, so an embedded NUL does not end the scan. */
		void TomlAppendStr(FString& Out, const FString& Value)
		{
			Out.AppendChar(TEXT('"'));
			const int32 Len = Value.Len();
			for (int32 Index = 0; Index < Len; ++Index)
			{
				const TCHAR C = Value[Index];
				switch (C)
				{
				case TEXT('\\'): Out += TEXT("\\\\"); break;
				case TEXT('"'):  Out += TEXT("\\\""); break;
				case TEXT('\n'): Out += TEXT("\\n"); break;
				case TEXT('\r'): Out += TEXT("\\r"); break;
				case TEXT('\t'): Out += TEXT("\\t"); break;
				default:
					// The remaining control characters and DEL have no place in a single-line value: drop them.
					if (static_cast<uint32>(C) >= 0x20u && static_cast<uint32>(C) != 0x7Fu)
					{
						Out.AppendChar(C);
					}
					break;
				}
			}
			Out.AppendChar(TEXT('"'));
		}

		bool TomlIsBareKeyChar(TCHAR C)
		{
			return (C >= TEXT('A') && C <= TEXT('Z'))
				|| (C >= TEXT('a') && C <= TEXT('z'))
				|| (C >= TEXT('0') && C <= TEXT('9'))
				|| C == TEXT('_')
				|| C == TEXT('-');
		}
	}

	FString Str(const FString& Value)
	{
		FString Out;
		Out.Reserve(Value.Len() + 2);
		TomlAppendStr(Out, Value);
		return Out;
	}

	FString StrArray(TConstArrayView<FString> Values)
	{
		FString Out;
		Out.AppendChar(TEXT('['));
		for (int32 Index = 0; Index < Values.Num(); ++Index)
		{
			if (Index > 0)
			{
				Out.AppendChar(TEXT(','));
			}
			TomlAppendStr(Out, Values[Index]);
		}
		Out.AppendChar(TEXT(']'));
		return Out;
	}

	FString InlineTable(TConstArrayView<TPair<FString, FString>> Pairs)
	{
		FString Out;
		Out.AppendChar(TEXT('{'));
		for (int32 Index = 0; Index < Pairs.Num(); ++Index)
		{
			if (Index > 0)
			{
				Out.AppendChar(TEXT(','));
			}
			Out += Pairs[Index].Key;
			Out.AppendChar(TEXT('='));
			TomlAppendStr(Out, Pairs[Index].Value);
		}
		Out.AppendChar(TEXT('}'));
		return Out;
	}

	bool IsBareKey(const FString& Key)
	{
		const int32 Len = Key.Len();
		if (Len == 0)
		{
			return false;
		}
		for (int32 Index = 0; Index < Len; ++Index)
		{
			if (!TomlIsBareKeyChar(Key[Index]))
			{
				return false;
			}
		}
		return true;
	}
}
