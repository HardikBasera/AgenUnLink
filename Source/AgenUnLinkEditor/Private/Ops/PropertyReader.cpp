#include "Ops/PropertyReader.h"
#include "Components/ActorComponent.h"
#include "GameFramework/Actor.h"
#include "Ops/ObjectResolver.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/AnsiStrProperty.h"
#include "UObject/EnumProperty.h"
#include "UObject/PropertyOptional.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"
#include "UObject/Utf8StrProperty.h"

namespace AgenUnLink
{
	namespace
	{
		constexpr int32 ReaderMaxElements = 25;
		constexpr int32 ReaderMaxString = 1024;
		constexpr int32 ReaderMaxObject = 16000;

		TSharedRef<FJsonValue> ReaderString(const FString& Text)
		{
			if (Text.Len() <= ReaderMaxString)
			{
				return MakeShared<FJsonValueString>(Text);
			}
			const bool bSplitsPair = Text[ReaderMaxString - 1] >= 0xD800 && Text[ReaderMaxString - 1] <= 0xDBFF;
			const TSharedRef<FJsonObject> Marker = MakeShared<FJsonObject>();
			Marker->SetStringField(TEXT("__string"), Text.Left(bSplitsPair ? ReaderMaxString - 1 : ReaderMaxString));
			Marker->SetNumberField(TEXT("__length"), Text.Len());
			Marker->SetBoolField(TEXT("__truncated"), true);
			return MakeShared<FJsonValueObject>(Marker);
		}

		TSharedRef<FJsonValue> ReaderNumber(double Value)
		{
			if (!FMath::IsFinite(Value))
			{
				return MakeShared<FJsonValueNull>();
			}
			return MakeShared<FJsonValueNumber>(Value);
		}

		TSharedRef<FJsonValue> ReaderOpaque(const FProperty* Property)
		{
			const TSharedRef<FJsonObject> Marker = MakeShared<FJsonObject>();
			Marker->SetStringField(TEXT("__opaque"), Property->GetCPPType());
			return MakeShared<FJsonValueObject>(Marker);
		}

		/** Values holds at most the first 25 of Total. */
		TSharedRef<FJsonValue> ReaderArray(TArray<TSharedPtr<FJsonValue>>&& Values, int32 Total)
		{
			if (Total <= ReaderMaxElements)
			{
				return MakeShared<FJsonValueArray>(MoveTemp(Values));
			}
			const TSharedRef<FJsonObject> Marker = MakeShared<FJsonObject>();
			Marker->SetArrayField(TEXT("__array"), MoveTemp(Values));
			Marker->SetNumberField(TEXT("__length"), Total);
			Marker->SetBoolField(TEXT("__truncated"), true);
			return MakeShared<FJsonValueObject>(Marker);
		}

		TSharedRef<FJsonValue> ReaderTriple(const TCHAR* A, const TCHAR* B, const TCHAR* C, double X, double Y, double Z, bool bRound)
		{
			const auto Clean = [bRound](double V) { return (bRound ? FMath::RoundToDouble(V * 1e6) / 1e6 : V) + 0.0; };
			const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetField(A, ReaderNumber(Clean(X)));
			Object->SetField(B, ReaderNumber(Clean(Y)));
			Object->SetField(C, ReaderNumber(Clean(Z)));
			return MakeShared<FJsonValueObject>(Object);
		}

		TSharedRef<FJsonValue> ReaderTransform(const FTransform& Transform)
		{
			const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			const FVector L = Transform.GetLocation(), S = Transform.GetScale3D();
			const FRotator R = Transform.Rotator();
			Object->SetField(TEXT("location"), ReaderTriple(TEXT("x"), TEXT("y"), TEXT("z"), L.X, L.Y, L.Z, false));
			Object->SetField(TEXT("rotation"), ReaderTriple(TEXT("pitch"), TEXT("yaw"), TEXT("roll"), R.Pitch, R.Yaw, R.Roll, true));
			Object->SetField(TEXT("scale"), ReaderTriple(TEXT("x"), TEXT("y"), TEXT("z"), S.X, S.Y, S.Z, false));
			return MakeShared<FJsonValueObject>(Object);
		}

		TSharedRef<FJsonValue> ReaderStruct(const FStructProperty* Property, const void* Value, int32 DepthLeft)
		{
			const UScriptStruct* Struct = Property->Struct;
			if (const TArray<FString>* Fields = FixedStructFields(Struct))
			{
				const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
				for (const FString& Field : *Fields)
				{
					if (const FProperty* Member = Struct->FindPropertyByName(*Field))
					{
						Object->SetField(Field.ToLower(), ReadValue(Member, Member->ContainerPtrToValuePtr<void>(Value), 0));
					}
				}
				return MakeShared<FJsonValueObject>(Object);
			}
			if (Struct == TBaseStructure<FTransform>::Get())
			{
				return ReaderTransform(*static_cast<const FTransform*>(Value));
			}
			if (Struct == TBaseStructure<FSoftObjectPath>::Get() || Struct == TBaseStructure<FSoftClassPath>::Get())
			{
				const FString Path = static_cast<const FSoftObjectPath*>(Value)->ToString();
				return Path.IsEmpty() ? StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()) : ReaderString(Path);
			}
			if (DepthLeft <= 0)
			{
				return ReaderOpaque(Property);
			}
			const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			for (TFieldIterator<FProperty> It(Struct); It; ++It)
			{
				if (IsListedProperty(*It))
				{
					Object->SetField(It->GetAuthoredName(), ReadValue(*It, It->ContainerPtrToValuePtr<void>(Value), DepthLeft - 1));
				}
			}
			if (Object->Values.IsEmpty())
			{
				FString Text;
				Property->ExportTextItem_Direct(Text, Value, nullptr, nullptr, PPF_None);
				return ReaderString(Text);
			}
			return MakeShared<FJsonValueObject>(Object);
		}
	}

	const TArray<FString>* FixedStructFields(const UScriptStruct* Struct)
	{
		static const TArray<FString> Xy = { TEXT("X"), TEXT("Y") }, Xyz = { TEXT("X"), TEXT("Y"), TEXT("Z") }, Xyzw = { TEXT("X"), TEXT("Y"), TEXT("Z"), TEXT("W") };
		static const TArray<FString> Angles = { TEXT("Pitch"), TEXT("Yaw"), TEXT("Roll") }, Rgba = { TEXT("R"), TEXT("G"), TEXT("B"), TEXT("A") };
		static const TMap<FName, const TArray<FString>*> Known = {
			{ TEXT("Vector"), &Xyz }, { TEXT("Vector3f"), &Xyz }, { TEXT("Vector3d"), &Xyz }, { TEXT("Vector2D"), &Xy }, { TEXT("Vector2f"), &Xy },
			{ TEXT("Vector4"), &Xyzw }, { TEXT("Vector4f"), &Xyzw }, { TEXT("Vector4d"), &Xyzw }, { TEXT("IntPoint"), &Xy }, { TEXT("IntVector"), &Xyz },
			{ TEXT("Rotator"), &Angles }, { TEXT("Rotator3f"), &Angles }, { TEXT("Rotator3d"), &Angles },
			{ TEXT("Quat"), &Xyzw }, { TEXT("Quat4f"), &Xyzw }, { TEXT("Quat4d"), &Xyzw }, { TEXT("LinearColor"), &Rgba }, { TEXT("Color"), &Rgba } };
		const TArray<FString>* const* Found = Struct->GetOutermost()->GetFName() == TEXT("/Script/CoreUObject") ? Known.Find(Struct->GetFName()) : nullptr;
		return Found != nullptr ? *Found : nullptr;
	}

	bool IsListedProperty(const FProperty* Property)
	{
		return Property->HasAnyPropertyFlags(CPF_Edit | CPF_BlueprintVisible) && !Property->HasAnyPropertyFlags(CPF_Deprecated)
			&& !Property->IsA<FDelegateProperty>() && !Property->IsA<FMulticastDelegateProperty>();
	}

	TSharedRef<FJsonValue> ObjectReference(const UObject* Object)
	{
		if (!IsValid(Object))
		{
			return MakeShared<FJsonValueNull>();
		}
		const TSharedRef<FJsonObject> Reference = MakeShared<FJsonObject>();
		const UActorComponent* Component = Cast<UActorComponent>(Object);
		if (const AActor* Actor = Cast<AActor>(Object))
		{
			Reference->SetStringField(TEXT("id"), ActorId(*Actor));
			Reference->SetStringField(TEXT("name"), ActorName(*Actor));
		}
		else if (Component != nullptr && Component->GetOwner() != nullptr)
		{
			Reference->SetStringField(TEXT("actor"), ActorId(*Component->GetOwner()));
			Reference->SetStringField(TEXT("component"), Component->GetName());
		}
		else
		{
			Reference->SetStringField(TEXT("objectPath"), Object->GetPathName());
		}
		Reference->SetStringField(TEXT("class"), Object->GetClass()->GetName());
		return MakeShared<FJsonValueObject>(Reference);
	}

	TSharedRef<FJsonValue> ReadValue(const FProperty* Property, const void* Value, int32 DepthLeft, bool bElement)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		if (Property->ArrayDim > 1 && !bElement)
		{
			for (int32 Index = 0; Index < FMath::Min(Property->ArrayDim, ReaderMaxElements); ++Index)
			{
				Values.Add(ReadValue(Property, static_cast<const uint8*>(Value) + Index * Property->GetElementSize(), DepthLeft - 1, true));
			}
			return ReaderArray(MoveTemp(Values), Property->ArrayDim);
		}

		const FEnumProperty* EnumProperty = CastField<FEnumProperty>(Property);
		const FNumericProperty* Numeric = EnumProperty != nullptr ? EnumProperty->GetUnderlyingProperty() : CastField<FNumericProperty>(Property);
		if (const UEnum* Enum = EnumProperty != nullptr ? EnumProperty->GetEnum() : Numeric != nullptr ? Numeric->GetIntPropertyEnum() : nullptr)
		{
			const int64 Number = Numeric->GetSignedIntPropertyValue(Value);
			if (Enum->IsValidEnumValue(Number))
			{
				return MakeShared<FJsonValueString>(Enum->GetNameStringByValue(Number));
			}
			return MakeShared<FJsonValueNumber>(double(Number));
		}
		if (Numeric != nullptr && Numeric->IsInteger())
		{
			constexpr int64 Exact = 9007199254740991;
			if (Property->IsA<FUInt64Property>())
			{
				const uint64 Number = Numeric->GetUnsignedIntPropertyValue(Value);
				return Number > uint64(Exact) ? StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueString>(LexToString(Number))) : ReaderNumber(double(Number));
			}
			const int64 Number = Numeric->GetSignedIntPropertyValue(Value);
			return Number > Exact || Number < -Exact ? StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueString>(LexToString(Number))) : ReaderNumber(double(Number));
		}
		if (Property->IsA<FFloatProperty>())
		{
			const double Number = Numeric->GetFloatingPointPropertyValue(Value);
			return ReaderNumber(FMath::IsFinite(Number) ? FCString::Atod(*FString::Printf(TEXT("%.7g"), Number)) : Number);
		}
		if (Numeric != nullptr)
		{
			return ReaderNumber(Numeric->GetFloatingPointPropertyValue(Value));
		}
		if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
		{
			return MakeShared<FJsonValueBoolean>(Bool->GetPropertyValue(Value));
		}
		if (const FStrProperty* String = CastField<FStrProperty>(Property))
		{
			return ReaderString(String->GetPropertyValue(Value));
		}
		if (Property->IsA<FUtf8StrProperty>() || Property->IsA<FAnsiStrProperty>())
		{
			FString Text;
			Property->ExportTextItem_Direct(Text, Value, nullptr, nullptr, PPF_None);
			return ReaderString(Text);
		}
		if (const FNameProperty* Name = CastField<FNameProperty>(Property))
		{
			return ReaderString(Name->GetPropertyValue(Value).ToString());
		}
		if (const FTextProperty* Text = CastField<FTextProperty>(Property))
		{
			return ReaderString(Text->GetPropertyValue(Value).ToString());
		}
		if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
		{
			return ReaderStruct(Struct, Value, DepthLeft);
		}
		if (const FClassProperty* Class = CastField<FClassProperty>(Property))
		{
			const UObject* Object = Class->GetObjectPropertyValue(Value);
			return Object != nullptr ? ReaderString(Object->GetPathName()) : StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNull>());
		}
		if (Property->IsA<FSoftObjectProperty>())
		{
			const FString Path = static_cast<const FSoftObjectPtr*>(Value)->ToSoftObjectPath().ToString();
			return Path.IsEmpty() ? StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()) : ReaderString(Path);
		}
		if (const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Property))
		{
			return ObjectReference(Object->GetObjectPropertyValue(Value));
		}
		if (Property->IsA<FInterfaceProperty>())
		{
			return ObjectReference(static_cast<const FScriptInterface*>(Value)->GetObject());
		}
		if (const FArrayProperty* Array = CastField<FArrayProperty>(Property))
		{
			FScriptArrayHelper Helper(Array, Value);
			for (int32 Index = 0; Index < FMath::Min(Helper.Num(), ReaderMaxElements); ++Index)
			{
				Values.Add(ReadValue(Array->Inner, Helper.GetRawPtr(Index), DepthLeft - 1));
			}
			return ReaderArray(MoveTemp(Values), Helper.Num());
		}
		if (const FSetProperty* Set = CastField<FSetProperty>(Property))
		{
			FScriptSetHelper Helper(Set, Value);
			for (int32 Index = 0; Index < Helper.GetMaxIndex() && Values.Num() < ReaderMaxElements; ++Index)
			{
				if (Helper.IsValidIndex(Index))
				{
					Values.Add(ReadValue(Set->ElementProp, Helper.GetElementPtr(Index), DepthLeft - 1));
				}
			}
			return ReaderArray(MoveTemp(Values), Helper.Num());
		}
		if (const FMapProperty* Map = CastField<FMapProperty>(Property))
		{
			FScriptMapHelper Helper(Map, Value);
			for (int32 Index = 0; Index < Helper.GetMaxIndex() && Values.Num() < ReaderMaxElements; ++Index)
			{
				if (Helper.IsValidIndex(Index))
				{
					const TSharedRef<FJsonObject> Pair = MakeShared<FJsonObject>();
					Pair->SetField(TEXT("key"), ReadValue(Map->KeyProp, Helper.GetKeyPtr(Index), DepthLeft - 1));
					Pair->SetField(TEXT("value"), ReadValue(Map->ValueProp, Helper.GetValuePtr(Index), DepthLeft - 1));
					Values.Add(MakeShared<FJsonValueObject>(Pair));
				}
			}
			return ReaderArray(MoveTemp(Values), Helper.Num());
		}
		if (const FOptionalProperty* Optional = CastField<FOptionalProperty>(Property))
		{
			return Optional->IsSet(Value) ? ReadValue(Optional->GetValueProperty(), Optional->GetValuePointerForRead(Value), DepthLeft) : StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNull>());
		}
		return ReaderOpaque(Property);
	}

	TSharedRef<FJsonValue> ReadProperty(const UObject* Object, const FProperty* Property, int32 MaxDepth)
	{
		if (Property->HasGetter() && Property->ArrayDim == 1 && !Property->IsA<FBoolProperty>())
		{
			void* Scratch = Property->AllocateAndInitializeValue();
			Property->GetValue_InContainer(Object, Scratch);
			const TSharedRef<FJsonValue> Result = ReadValue(Property, Scratch, MaxDepth);
			Property->DestroyAndFreeValue(Scratch);
			return Result;
		}
		return ReadValue(Property, Property->ContainerPtrToValuePtr<void>(Object), MaxDepth);
	}

	TSharedRef<FJsonObject> ReadProperties(const UObject* Object, int32 MaxDepth, int32* OutChars)
	{
		const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
		int32 Chars = 0;
		for (TFieldIterator<FProperty> It(Object->GetClass()); It; ++It)
		{
			if (!IsListedProperty(*It))
			{
				continue;
			}
			if (Chars > ReaderMaxObject)
			{
				Result->SetBoolField(TEXT("__truncated"), true);
				break;
			}
			const TSharedRef<FJsonValue> Value = ReadProperty(Object, *It, MaxDepth);
			const TSharedRef<FJsonObject> Single = MakeShared<FJsonObject>();
			Single->SetField(It->GetAuthoredName(), Value);
			FString Text;
			FJsonSerializer::Serialize(Single, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
			Chars += Text.Len() - 2;
			Result->SetField(It->GetAuthoredName(), Value);
		}
		if (OutChars != nullptr)
		{
			*OutChars = Chars;
		}
		return Result;
	}
}
