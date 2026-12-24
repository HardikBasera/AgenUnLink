#pragma once

#include "CoreMinimal.h"
#include "Templates/SharedPointer.h"

class FJsonObject;

namespace AgenUnLink
{
	/** One request line from the MCP server: {"id","command","token","project","params"}. */
	struct FBridgeRequest
	{
		FString Id;
		FString Command;
		FString Token;
		FString Project;   // folder of the project the session belongs to; empty when the request names none
		TSharedPtr<FJsonObject> Params;
	};

	/**
	 * Parses one request line. On failure returns false and fills OutError.
	 * `command` must be a non-empty JSON string; an `id`, `token` or `project` that is not a JSON string counts as absent.
	 * A line nested deeper than 64 objects/arrays is refused before the JSON parser sees it.
	 * JSON whose root is not an object fails with "Malformed JSON: the request must be a JSON object".
	 *
	 * Out is reset at entry, so a reused FBridgeRequest never keeps fields of an earlier request: after a
	 * failure Command, Token and Project are empty and Params is a valid, empty object (Params is valid after every
	 * call). Out.Id is the one field a failure can fill: when the line is a JSON object with a string `id`,
	 * Out.Id holds it even though the command is missing or invalid, so the error reply can carry the id.
	 */
	AGENUNLINKCORE_API bool ParseRequest(const FString& Line, FBridgeRequest& Out, FString& OutError);

	/** Whether Folder is Root or a folder inside it. Letter case, slash direction and slashes at the end do not matter. */
	AGENUNLINKCORE_API bool IsFolderWithin(const FString& Folder, const FString& Root);

	/**
	 * {"id":"...","ok":true,"data":{...}} (compact, no trailing newline).
	 *
	 * The result is always valid JSON: a NaN or infinite number anywhere in Data, nested objects and arrays
	 * included, is written as null. Data itself is not modified; when it holds such a number, MakeOk writes
	 * a sanitised copy. If the response cannot be serialized, the result is
	 * MakeError(Id, "Internal error: could not serialize the response").
	 */
	AGENUNLINKCORE_API FString MakeOk(const FString& Id, const TSharedRef<FJsonObject>& Data);

	/** {"id":"...","ok":false,"error":"..."} (compact, no trailing newline). Empty Id yields "id":null. */
	AGENUNLINKCORE_API FString MakeError(const FString& Id, const FString& Message);
}
