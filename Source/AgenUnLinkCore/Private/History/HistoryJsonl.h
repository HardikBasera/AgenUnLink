#pragma once

#include "CoreMinimal.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonWriter.h"
#include "Templates/Function.h"

class FJsonObject;

// Module-private helpers of the History readers and writers. Not exported.
// Every function is callable from any thread and writes nothing to the log.
namespace AgenUnLink::HistoryJsonl
{
	/** Condensed (no whitespace) JSON writer for the log line builders. */
	using FLineWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;
	using FLineWriterFactory = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;

	/**
	 * Calls Fn once, in order, for every line of Text that is nested at most 64 levels deep and parses
	 * as exactly one JSON object. Lines end with LF, CRLF or a lone CR. Every other line is skipped:
	 * blank, malformed, cut off, not an object, or an object followed by more text.
	 */
	void ForEachObject(const FString& Text, TFunctionRef<void(const FJsonObject&)> Fn);

	/**
	 * Value of a string field, or empty when the field is absent: a missing key, null, an array or an
	 * object. A number or a boolean is not absent; it is read as its text ("123", "true").
	 */
	FString StringOrEmpty(const FJsonObject& Object, FStringView Key);

	/**
	 * Whole file as text (UTF-8, BOM optional). False when the file does not exist, is larger than
	 * MaxHistoryFileBytes or cannot be read. Reads a file that another process holds open for writing.
	 */
	bool ReadFile(const FString& Path, FString& OutText);

	/** Appends Line + "\n" as UTF-8 without BOM, creating parent directories. False on failure. */
	bool AppendLine(const FString& Path, const FString& Line);
}
