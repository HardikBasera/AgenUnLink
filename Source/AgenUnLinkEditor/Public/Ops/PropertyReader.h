#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

/** Reflected properties as JSON. Conventions, section 7. Game thread. */
namespace AgenUnLink
{
	/** Whether the property tools show a property: editable or visible to Blueprints, and not a delegate. */
	AGENUNLINKEDITOR_API bool IsListedProperty(const FProperty* Property);

	/**
	 * Every listed property of Object by its declared name. Structs are expanded MaxDepth levels deep. Long arrays and
	 * strings are cut, with a marker; after about 16000 characters the rest is left out and __truncated is set.
	 * OutChars, when given, receives the size of the result in characters.
	 */
	AGENUNLINKEDITOR_API TSharedRef<FJsonObject> ReadProperties(const UObject* Object, int32 MaxDepth, int32* OutChars = nullptr);

	/** One top-level property of Object. */
	AGENUNLINKEDITOR_API TSharedRef<FJsonValue> ReadProperty(const UObject* Object, const FProperty* Property, int32 MaxDepth);
	/** The value at Value, which is of the kind of Property. */
	AGENUNLINKEDITOR_API TSharedRef<FJsonValue> ReadValue(const FProperty* Property, const void* Value, int32 DepthLeft, bool bElement = false);

	/** The member names of the engine's small value types (vectors, rotators, colours); null for any other struct. */
	AGENUNLINKEDITOR_API const TArray<FString>* FixedStructFields(const UScriptStruct* Struct);

	/** How a reference to an object is written: by id, by owner and name, or by path. */
	AGENUNLINKEDITOR_API TSharedRef<FJsonValue> ObjectReference(const UObject* Object);
}
