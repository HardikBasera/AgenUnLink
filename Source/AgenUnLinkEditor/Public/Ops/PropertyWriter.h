#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Ops/OpsCommon.h"

/** Writes reflected properties from JSON, like an edit in the Details panel. Conventions, section 8. Game thread. */
namespace AgenUnLink
{
	struct FWriteReport
	{
		TArray<FString> Applied;
		/** What each applied property holds afterwards, by the name the caller used. */
		TSharedRef<FJsonObject> Values = MakeShared<FJsonObject>();
		TArray<TPair<FString, FString>> Failed;

		/** Writes appliedCount, applied, values and failed. */
		void Write(FJsonObject& Data) const;
	};

	/** The property of Object that Key names. Null, with OutError set, when there is none or it cannot be written. */
	AGENUNLINKEDITOR_API const FProperty* FindWritableProperty(UObject* Object, const FString& Key, FString& OutError);

	/** Applies each name and value of Properties on its own; what fails is reported and changes nothing. Returns Object, or the component that took its place. */
	AGENUNLINKEDITOR_API UObject* WriteProperties(UObject* Object, const FJsonObject& Properties, FAgenEditScope& Scope, FWriteReport& Out);
}
