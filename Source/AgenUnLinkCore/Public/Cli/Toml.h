#pragma once
#include "CoreMinimal.h"

/** Just enough TOML to build Codex `-c key=value` overrides. All functions: pure, any thread, never fail. */
namespace AgenUnLink::Toml
{
	/** TOML basic string: Value in double quotes, with \\ \" \n \r \t escapes. Other characters below U+0020 and U+007F are dropped. */
	AGENUNLINKCORE_API FString Str(const FString& Value);

	/** TOML array of basic strings without spaces: ["a","b"]. Empty input gives []. */
	AGENUNLINKCORE_API FString StrArray(TConstArrayView<FString> Values);

	/** TOML inline table without spaces: {A="1",B="x y"}. Empty input gives {}. Keys are written as given (pass bare keys); values go through Str. */
	AGENUNLINKCORE_API FString InlineTable(TConstArrayView<TPair<FString, FString>> Pairs);

	/** True when Key may be written unquoted in TOML: one or more characters, each of A-Z a-z 0-9 _ - (ASCII only). */
	AGENUNLINKCORE_API bool IsBareKey(const FString& Key);
}
