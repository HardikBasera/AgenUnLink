#include "Analysis/FixTypes.h"

namespace AgenUnLink
{
	namespace
	{
		// Not TrimStartAndEnd: it removes the no-break space as well.
		FString FixStrip(const FString& Text)
		{
			const auto Blank = [](TCHAR Char) { return Char == TEXT(' ') || (Char >= 9 && Char <= 13); };
			int32 First = 0;
			int32 End = Text.Len();
			while (First < End && Blank(Text[First])) { ++First; }
			while (End > First && Blank(Text[End - 1])) { --End; }
			return Text.Mid(First, End - First);
		}

		int32 FixSkipDigits(const FString& Text, int32& At)
		{
			const int32 First = At;
			while (At < Text.Len() && Text[At] >= TEXT('0') && Text[At] <= TEXT('9')) { ++At; }
			return At - First;
		}

		void FixSkipSign(const FString& Text, int32& At)
		{
			if (At < Text.Len() && (Text[At] == TEXT('+') || Text[At] == TEXT('-'))) { ++At; }
		}

		bool FixIsNumber(const FString& Text)
		{
			int32 At = 0;
			FixSkipSign(Text, At);
			int32 Digits = FixSkipDigits(Text, At);
			if (At < Text.Len() && Text[At] == TEXT('.'))
			{
				++At;
				Digits += FixSkipDigits(Text, At);
			}
			if (Digits == 0)
			{
				return false;
			}
			if (At < Text.Len() && (Text[At] == TEXT('e') || Text[At] == TEXT('E')))
			{
				++At;
				FixSkipSign(Text, At);
				if (FixSkipDigits(Text, At) == 0)
				{
					return false;
				}
			}
			return At == Text.Len();
		}

		bool FixTryFloat(const FString& Value, float& Out)
		{
			const FString Text = FixStrip(Value);
			const double Number = FixIsNumber(Text) ? FCString::Atod(*Text) : TNumericLimits<double>::Max();
			if (!FMath::IsFinite(Number) || FMath::Abs(Number) > double(TNumericLimits<float>::Max()))
			{
				return false;
			}
			Out = float(Number);
			return true;
		}

		int32 FixToInt(float Value)
		{
			return int32(FMath::Clamp(double(Value), double(MIN_int32), double(MAX_int32)));
		}

		FString FixToken(const FString& Text)
		{
			return FixStrip(Text).ToLower().Replace(TEXT("_"), TEXT("")).Replace(TEXT("-"), TEXT("")).Replace(TEXT(" "), TEXT(""));
		}
	}

	TConstArrayView<FFixTypeSpec> GetFixTypes()
	{
		static const TCHAR* const FixMobility[] = { TEXT("static"), TEXT("stationary"), TEXT("movable") };
		static const TCHAR* const FixCompression[] = { TEXT("compressed") };
		static const TCHAR* const FixLoading[] = { TEXT("retain_on_load"), TEXT("prime_on_load"), TEXT("load_on_demand") };
		static const FFixTypeSpec Types[] = {
			{ TEXT("set_mobility"), false, EFixValueKind::Enum, TEXT("static"), FixMobility },
			{ TEXT("set_light_mobility"), false, EFixValueKind::Enum, TEXT("static"), FixMobility },
			{ TEXT("set_capture_every_frame"), false, EFixValueKind::Bool, TEXT("false"), {} },
			{ TEXT("set_light_shadows"), false, EFixValueKind::Bool, TEXT("false"), {} },
			{ TEXT("set_shadow_casting"), false, EFixValueKind::Bool, TEXT("false"), {} },
			{ TEXT("set_max_draw_distance"), false, EFixValueKind::Float, TEXT("30000"), {} },
			{ TEXT("set_mesh_lod_group"), true, EFixValueKind::Name, TEXT("LargeProp"), {} },
			{ TEXT("set_texture_max_size"), true, EFixValueKind::Float, TEXT("1024"), {} },
			{ TEXT("set_texture_compression"), true, EFixValueKind::Enum, TEXT("compressed"), FixCompression },
			{ TEXT("set_texture_mip_streaming"), true, EFixValueKind::Bool, TEXT("true"), {} },
			{ TEXT("set_mesh_cpu_access"), true, EFixValueKind::Bool, TEXT("false"), {} },
			{ TEXT("set_audio_loading_behavior"), true, EFixValueKind::Enum, TEXT("retain_on_load"), FixLoading },
		};
		return Types;
	}

	const FFixTypeSpec* FindFixType(const FString& Type)
	{
		return GetFixTypes().FindByPredicate([&Type](const FFixTypeSpec& Spec) { return FCString::Strcmp(Spec.Name, *Type) == 0; });
	}

	bool IsPermanentFix(const FString& Type)
	{
		const FFixTypeSpec* Spec = FindFixType(Type);
		return Spec != nullptr && Spec->bPermanent;
	}

	FString UnknownFixTypeError(const FString& Type)
	{
		return FString::Printf(TEXT("Unknown fix type '%s'. Allowed: "), *Type)
			+ FString::JoinBy(GetFixTypes(), TEXT(", "), [](const FFixTypeSpec& Spec) { return FString(Spec.Name); });
	}

	bool ParseFixBool(const FString& Value, bool bDefault)
	{
		return Value.IsEmpty() ? bDefault : Value.Equals(TEXT("true"), ESearchCase::IgnoreCase) || Value.Equals(TEXT("1"), ESearchCase::CaseSensitive);
	}

	float ParseFixFloat(const FString& Value, float Default)
	{
		float Out = Default;
		FixTryFloat(Value, Out);
		return Out;
	}

	int32 ParseFixInt(const FString& Value, int32 Default)
	{
		float Number = 0.0f;
		return FixTryFloat(Value, Number) ? FixToInt(Number) : Default;
	}

	int32 ParseFixEnum(const FString& Value, TConstArrayView<const TCHAR*> Names, int32 DefaultIndex)
	{
		const FString Wanted = FixToken(Value);
		const int32 Index = Names.IndexOfByPredicate([&Wanted](const TCHAR* Name) { return FixToken(Name).Equals(Wanted, ESearchCase::CaseSensitive); });
		return Index == INDEX_NONE ? DefaultIndex : Index;
	}

	bool ResolveFixValue(const FString& Type, const FString& RawValue, FFixValue& Out, FString& OutError)
	{
		Out = FFixValue();
		OutError.Reset();
		const FFixTypeSpec* Spec = FindFixType(Type);
		if (Spec == nullptr)
		{
			OutError = UnknownFixTypeError(Type);
			return false;
		}
		Out.Kind = Spec->Kind;
		switch (Spec->Kind)
		{
		case EFixValueKind::Bool:
			Out.bBool = ParseFixBool(RawValue, FCString::Strcmp(Spec->DefaultValue, TEXT("true")) == 0);
			Out.bUsedDefault = RawValue.IsEmpty();
			break;
		case EFixValueKind::Float:
			Out.bUsedDefault = !FixTryFloat(RawValue, Out.Number);
			if (Out.bUsedDefault)
			{
				Out.Number = FCString::Atof(Spec->DefaultValue);
			}
			Out.IntNumber = FixToInt(Out.Number);
			break;
		case EFixValueKind::Enum:
		{
			const int32 Index = ParseFixEnum(RawValue, Spec->EnumValues, INDEX_NONE);
			Out.bUsedDefault = Index == INDEX_NONE;
			Out.Token = Out.bUsedDefault ? Spec->DefaultValue : Spec->EnumValues[Index];
			break;
		}
		case EFixValueKind::Name:
			Out.Token = FixStrip(RawValue);
			Out.bUsedDefault = Out.Token.IsEmpty();
			if (Out.bUsedDefault)
			{
				Out.Token = Spec->DefaultValue;
			}
			break;
		}
		return true;
	}
}
