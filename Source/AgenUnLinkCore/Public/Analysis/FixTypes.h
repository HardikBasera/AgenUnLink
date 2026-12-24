#pragma once
#include "CoreMinimal.h"

namespace AgenUnLink
{
	enum class EFixValueKind : uint8 { Bool, Float, Enum, Name };

	/** One whitelisted fix operation. Pointers are non-null static literals. */
	struct FFixTypeSpec
	{
		const TCHAR* Name;
		bool bPermanent;							// true: asset fix, saved setting, no undo. false: level fix, undoable, never saved.
		EFixValueKind Kind;
		const TCHAR* DefaultValue;					// string form
		TConstArrayView<const TCHAR*> EnumValues;	// canonical tokens when Kind == Enum, otherwise empty
	};

	/** A fix value after parsing. Only the fields of Kind are meaningful; the others keep their defaults. */
	struct FFixValue
	{
		EFixValueKind Kind = EFixValueKind::Bool;
		bool bBool = false;			// Bool
		float Number = 0.0f;		// Float
		int32 IntNumber = 0;		// Float: Number truncated toward zero, saturated to the int32 range
		FString Token;				// Enum: the canonical token. Name: the trimmed text.
		bool bUsedDefault = false;	// true when the raw value was empty or did not parse and the default was taken
	};

	/** The 12 fix types in the order of the "Unknown fix type" message: 6 level fixes, then 6 asset fixes. Static storage. */
	AGENUNLINKCORE_API TConstArrayView<FFixTypeSpec> GetFixTypes();

	/** Exact, case-sensitive match on Name; nullptr when unknown. */
	AGENUNLINKCORE_API const FFixTypeSpec* FindFixType(const FString& Type);

	/** True for the 6 asset fix types; false for level fix types and for unknown names. */
	AGENUNLINKCORE_API bool IsPermanentFix(const FString& Type);

	/** "Unknown fix type '<Type>'. Allowed: " followed by the 12 names joined with ", ". */
	AGENUNLINKCORE_API FString UnknownFixTypeError(const FString& Type);

	/** Empty Value gives bDefault; otherwise true exactly when Value equals "true" ignoring case or equals "1". No trimming. */
	AGENUNLINKCORE_API bool ParseFixBool(const FString& Value, bool bDefault);

	/** Behaviour 20. Default when Value does not match the grammar or is outside the float range. */
	AGENUNLINKCORE_API float ParseFixFloat(const FString& Value, float Default);

	/** ParseFixFloat truncated toward zero and saturated to MIN_int32..MAX_int32; Default when the float parse fails. */
	AGENUNLINKCORE_API int32 ParseFixInt(const FString& Value, int32 Default);

	/** Index into Names of the token Value matches (Behaviour 21), else DefaultIndex (returned unchanged). */
	AGENUNLINKCORE_API int32 ParseFixEnum(const FString& Value, TConstArrayView<const TCHAR*> Names, int32 DefaultIndex);

	/** Parses RawValue for Type. False only for an unknown Type: OutError = UnknownFixTypeError(Type), Out = FFixValue(). */
	AGENUNLINKCORE_API bool ResolveFixValue(const FString& Type, const FString& RawValue, FFixValue& Out, FString& OutError);
}
