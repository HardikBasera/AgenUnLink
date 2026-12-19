#include "Ops/PropertyWriter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Components/ActorComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/StringOutputDevice.h"
#include "Ops/ObjectResolver.h"
#include "Ops/PropertyReader.h"
#include "UObject/EnumProperty.h"
#include "UObject/FieldPathProperty.h"
#include "UObject/PropertyOptional.h"
#include "UObject/TextProperty.h"
#include "UObject/UnrealType.h"

namespace AgenUnLink
{
	namespace
	{
		using FJsonPtr = TSharedPtr<FJsonValue>;

		const TCHAR* WriterJsonKind(const FJsonPtr& Json)
		{
			switch (Json.IsValid() ? Json->Type : EJson::Null)
			{
			case EJson::Boolean: return TEXT("a boolean");
			case EJson::Number: return TEXT("a number");
			case EJson::String: return TEXT("a string");
			case EJson::Array: return TEXT("an array");
			case EJson::Object: return TEXT("an object");
			default: return TEXT("null");
			}
		}

		FString WriterNormalized(const FString& Name)
		{
			return Name.Replace(TEXT(" "), TEXT(""));
		}

		/** Exact name, then any case, then the display name. OutOther is a second match. */
		const FProperty* WriterMatch(const UStruct* Struct, const FString& Key, const FProperty*& OutOther)
		{
			OutOther = nullptr;
			const FProperty* Any = nullptr;
			const FProperty* AnyOther = nullptr;
			const FProperty* Display = nullptr;
			const FProperty* DisplayOther = nullptr;
			for (TFieldIterator<FProperty> It(Struct); It; ++It)
			{
				if (!IsListedProperty(*It))
				{
					continue;
				}
				const FString Name = It->GetAuthoredName();
				if (Name.Equals(Key, ESearchCase::CaseSensitive))
				{
					return *It;
				}
				if (Name.Equals(Key, ESearchCase::IgnoreCase))
				{
					(Any == nullptr ? Any : AnyOther) = *It;
				}
				else if (WriterNormalized(It->GetDisplayNameText().ToString()).Equals(WriterNormalized(Key), ESearchCase::IgnoreCase))
				{
					(Display == nullptr ? Display : DisplayOther) = *It;
				}
			}
			OutOther = Any != nullptr ? AnyOther : DisplayOther;
			return Any != nullptr ? Any : Display;
		}

		/** Turns JSON into property values. Writes to memory that belongs to nobody yet, so a failure half-way does no harm. */
		struct FConverter
		{
			UObject* Owner = nullptr;
			UWorld* World = nullptr;
			FString Name;
			FString Error;

			bool Fail(const FString& Message)
			{
				Error = Message;
				return false;
			}

			bool Expects(const TCHAR* Shape, const FJsonPtr& Json)
			{
				return Fail(FString::Printf(TEXT("'%s' expects %s; got %s"), *Name, Shape, WriterJsonKind(Json)));
			}

			bool Import(const FProperty* Property, void* Value, const FString& Text)
			{
				FStringOutputDevice Errors;
				if (Property->ImportText_Direct(*Text, Value, Owner, PPF_None, &Errors) != nullptr && Errors.IsEmpty())
				{
					return true;
				}
				const FString Reason = FString(Errors).Replace(TEXT("\""), TEXT("'")).Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(" ")).TrimStartAndEnd();
				return Fail(FString::Printf(TEXT("could not parse '%s' as %s for '%s'%s%s"), *Text, *Property->GetCPPType(), *Name, Reason.IsEmpty() ? TEXT("") : TEXT(": "), *Reason));
			}

			bool Enum(const UEnum* Enumeration, const FNumericProperty* Numeric, void* Value, const FJsonPtr& Json)
			{
				TArray<FString> Options;
				FString Wanted = Json->Type == EJson::String ? Json->AsString() : FString();
				const int32 Colons = Wanted.Find(TEXT("::"), ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				Wanted = Colons == INDEX_NONE ? Wanted : Wanted.Mid(Colons + 2);
				for (int32 Index = 0; Index < Enumeration->NumEnums(); ++Index)
				{
					const FString Entry = Enumeration->GetNameStringByIndex(Index);
					if (Entry.EndsWith(TEXT("MAX")) || Enumeration->HasMetaData(TEXT("Hidden"), Index))
					{
						continue;
					}
					if (Json->Type == EJson::String && (Entry.Equals(Wanted, ESearchCase::IgnoreCase) || Enumeration->GetDisplayNameTextByIndex(Index).ToString().Equals(Wanted, ESearchCase::IgnoreCase)))
					{
						Numeric->SetIntPropertyValue(Value, Enumeration->GetValueByIndex(Index));
						return true;
					}
					Options.Add(Entry);
				}
				if (Json->Type == EJson::Number)
				{
					const double Number = Json->AsNumber();
					if (Number == FMath::TruncToDouble(Number) && Enumeration->IsValidEnumValue(int64(Number)))
					{
						Numeric->SetIntPropertyValue(Value, int64(Number));
						return true;
					}
				}
				else if (Json->Type != EJson::String)
				{
					return Expects(TEXT("a string"), Json);
				}
				const FString Sent = Json->Type == EJson::String ? Json->AsString() : FString::SanitizeFloat(Json->AsNumber(), 0);
				const bool bMore = Options.Num() > 30;
				Options.SetNum(FMath::Min(Options.Num(), 30));
				return Fail(FString::Printf(TEXT("'%s' is not valid for '%s'. Options: %s%s"), *Sent, *Name, *FString::Join(Options, TEXT(", ")), bMore ? TEXT(", ...") : TEXT("")));
			}

			bool Number(const FNumericProperty* Numeric, void* Value, const FJsonPtr& Json)
			{
				const FString& Min = Numeric->GetMetaData(TEXT("ClampMin"));
				const FString& Max = Numeric->GetMetaData(TEXT("ClampMax"));
				if (!Numeric->IsInteger())
				{
					if (Json->Type == EJson::String)
					{
						return Import(Numeric, Value, Json->AsString());
					}
					if (Json->Type != EJson::Number || !FMath::IsFinite(Json->AsNumber()))
					{
						return Expects(TEXT("a number"), Json);
					}
					double Wanted = Json->AsNumber();
					Wanted = Min.IsEmpty() ? Wanted : FMath::Max(Wanted, FCString::Atod(*Min));
					Wanted = Max.IsEmpty() ? Wanted : FMath::Min(Wanted, FCString::Atod(*Max));
					if (Numeric->IsA<FFloatProperty>() && FMath::Abs(Wanted) > MAX_flt)
					{
						return Fail(FString::Printf(TEXT("%s is out of range for '%s' (%s)"), *FString::SanitizeFloat(Wanted, 0), *Name, *Numeric->GetCPPType()));
					}
					Numeric->SetFloatingPointPropertyValue(Value, Wanted);
					return true;
				}

				const bool bUnsigned = Numeric->IsA<FByteProperty>() || Numeric->IsA<FUInt16Property>() || Numeric->IsA<FUInt32Property>() || Numeric->IsA<FUInt64Property>();
				const int32 Bits = Numeric->GetElementSize() * 8;
				FString Text;
				if (Json->Type == EJson::Number && Json->AsNumber() == FMath::TruncToDouble(Json->AsNumber()) && FMath::Abs(Json->AsNumber()) < 1e18)
				{
					Text = LexToString(int64(Json->AsNumber()));
				}
				else if (Json->Type == EJson::String)
				{
					Text = Json->AsString().TrimStartAndEnd();
				}
				const bool bNegative = Text.StartsWith(TEXT("-"));
				const FString Digits = bNegative ? Text.Mid(1) : Text;
				bool bDigits = !Digits.IsEmpty();
				for (const TCHAR C : Digits)
				{
					bDigits &= FChar::IsDigit(C);
				}
				if (!bDigits)
				{
					return Expects(TEXT("an integer"), Json);
				}
				const uint64 Size = FCString::Strtoui64(*Digits, nullptr, 10);
				const uint64 Limit = bUnsigned ? (bNegative ? 0 : Bits == 64 ? MAX_uint64 : (uint64(1) << Bits) - 1) : (uint64(1) << (Bits - 1)) - (bNegative ? 0 : 1);
				if (Digits.Len() > 20 || Size > Limit)
				{
					return Fail(FString::Printf(TEXT("%s is out of range for '%s' (%s)"), *Text, *Name, *Numeric->GetCPPType()));
				}
				if (bUnsigned)
				{
					uint64 Wanted = Size;
					Wanted = Min.IsEmpty() ? Wanted : FMath::Max(Wanted, uint64(FMath::Max(FCString::Atod(*Min), 0.0)));
					Wanted = Max.IsEmpty() ? Wanted : FMath::Min(Wanted, uint64(FMath::Max(FCString::Atod(*Max), 0.0)));
					Numeric->SetIntPropertyValue(Value, Wanted);
				}
				else
				{
					int64 Wanted = bNegative ? int64(0 - Size) : int64(Size);
					Wanted = Min.IsEmpty() ? Wanted : FMath::Max(Wanted, int64(FCString::Atod(*Min)));
					Wanted = Max.IsEmpty() ? Wanted : FMath::Min(Wanted, int64(FCString::Atod(*Max)));
					Numeric->SetIntPropertyValue(Value, Wanted);
				}
				return true;
			}

			/** Vectors, rotators, colours: an array of every number, or an object with some of them. */
			bool FixedStruct(const FStructProperty* Property, const TArray<FString>& Fields, void* Value, const FJsonPtr& Json)
			{
				const UScriptStruct* Struct = Property->Struct;
				TArray<FString> Keys;
				for (const FString& Field : Fields)
				{
					Keys.Add(Field.ToLower());
				}
				const FString List = FString::Join(Keys, TEXT(","));
				const FString Shape = FString::Printf(TEXT("[%s] or {%s}"), *List, *List);
				const bool bColor = Fields[0] == TEXT("R");
				const bool bQuat = Struct->GetName().StartsWith(TEXT("Quat"));
				const auto SetMember = [&](int32 Index, const FJsonPtr& Number)
				{
					const FProperty* Member = Struct->FindPropertyByName(*Fields[Index]);
					return Number.IsValid() && Number->Type == EJson::Number && Convert(Member, Member->ContainerPtrToValuePtr<void>(Value), Number);
				};

				if (Json->Type == EJson::String)
				{
					const FString Text = Json->AsString();
					if (bColor && Text.StartsWith(TEXT("#")))
					{
						bool bHex = Text.Len() == 7 || Text.Len() == 9;
						for (int32 Index = 1; Index < Text.Len(); ++Index)
						{
							bHex &= FChar::IsHexDigit(Text[Index]);
						}
						if (!bHex)
						{
							return Fail(FString::Printf(TEXT("could not parse '%s' as %s for '%s'"), *Text, *Struct->GetStructCPPName(), *Name));
						}
						const FColor Color = FColor::FromHex(Text);
						if (Struct->GetFName() == NAME_Color)
						{
							*static_cast<FColor*>(Value) = Color;
						}
						else
						{
							*static_cast<FLinearColor*>(Value) = FLinearColor(Color);
						}
						return true;
					}
					return Import(Property, Value, Text);
				}
				bool bValid = false;
				if (Json->Type == EJson::Array)
				{
					const TArray<FJsonPtr>& Numbers = Json->AsArray();
					bValid = Numbers.Num() == Fields.Num() || (bColor && Numbers.Num() == 3);
					for (int32 Index = 0; bValid && Index < Numbers.Num(); ++Index)
					{
						bValid = SetMember(Index, Numbers[Index]);
					}
					if (bValid && bColor && Numbers.Num() == 3)
					{
						SetMember(3, MakeShared<FJsonValueNumber>(Struct->GetFName() == NAME_Color ? 255.0 : 1.0));
					}
				}
				else if (Json->Type == EJson::Object)
				{
					int32 Given = 0;
					bValid = true;
					for (int32 Index = 0; bValid && Index < Fields.Num(); ++Index)
					{
						const FJsonPtr Number = Json->AsObject()->TryGetField(Keys[Index]);
						if (Number.IsValid())
						{
							++Given;
							bValid = SetMember(Index, Number);
						}
					}
					bValid &= Given > 0 && (!bQuat || Given == 4);
				}
				if (!bValid)
				{
					return Expects(*Shape, Json);
				}
				if (bQuat && Struct->GetName() != TEXT("Quat4f"))
				{
					FQuat& Quat = *static_cast<FQuat*>(Value);
					if (Quat.SizeSquared() < UE_SMALL_NUMBER)
					{
						return Expects(*Shape, Json);
					}
					Quat.Normalize();
				}
				return true;
			}

			bool Transform(FTransform& Value, const FJsonPtr& Json)
			{
				FTransformParams Parts;
				FString Reason;
				if (!ReadTransformParams(*Json->AsObject(), Parts, Reason) || !Parts.Any())
				{
					return Fail(FString::Printf(TEXT("'%s': %s"), *Name, Reason.IsEmpty() ? TEXT("a transform needs location, rotation or scale") : *Reason));
				}
				const FVector L = Value.GetLocation(), S = Value.GetScale3D();
				const FRotator R = Value.Rotator();
				Value.SetLocation(FVector(Parts.Location[0].Get(L.X), Parts.Location[1].Get(L.Y), Parts.Location[2].Get(L.Z)));
				if (Parts.bRotation)
				{
					Value.SetRotation(FRotator(Parts.Rotation[0].Get(R.Pitch), Parts.Rotation[1].Get(R.Yaw), Parts.Rotation[2].Get(R.Roll)).Quaternion());
				}
				Value.SetScale3D(FVector(Parts.Scale[0].Get(S.X), Parts.Scale[1].Get(S.Y), Parts.Scale[2].Get(S.Z)));
				return true;
			}

			bool Struct(const FStructProperty* Property, void* Value, const FJsonPtr& Json)
			{
				if (const TArray<FString>* Fields = FixedStructFields(Property->Struct))
				{
					return FixedStruct(Property, *Fields, Value, Json);
				}
				if (Property->Struct == TBaseStructure<FSoftObjectPath>::Get() || Property->Struct == TBaseStructure<FSoftClassPath>::Get())
				{
					return SoftPath(*static_cast<FSoftObjectPath*>(Value), Property->Struct == TBaseStructure<FSoftClassPath>::Get() ? UObject::StaticClass() : nullptr, nullptr, Json);
				}
				if (Json->Type == EJson::String)
				{
					return Import(Property, Value, Json->AsString());
				}
				if (Json->Type != EJson::Object)
				{
					return Expects(TEXT("an object"), Json);
				}
				if (Property->Struct == TBaseStructure<FTransform>::Get())
				{
					return Transform(*static_cast<FTransform*>(Value), Json);
				}
				for (const auto& Field : Json->AsObject()->Values)
				{
					const FString Key(Field.Key);
					const FProperty* Other = nullptr;
					const FProperty* Member = WriterMatch(Property->Struct, Key, Other);
					if (Member == nullptr || Other != nullptr)
					{
						return Fail(FString::Printf(TEXT("'%s' has no sub-field '%s'"), *Name, *Key));
					}
					if (!Convert(Member, Member->ContainerPtrToValuePtr<void>(Value), Field.Value))
					{
						return false;
					}
				}
				return true;
			}

			/** The object a reference names. OutText is how the caller wrote it. */
			UObject* Object(const FJsonPtr& Json, const UClass* Wanted, FString& OutText)
			{
				AActor* Actor = nullptr;
				if (Json->Type == EJson::Object)
				{
					const FJsonObject& Reference = *Json->AsObject();
					FString Component;
					if (Reference.TryGetStringField(TEXT("actor"), OutText) && Reference.TryGetStringField(TEXT("component"), Component))
					{
						Actor = World != nullptr ? ResolveActor(World, OutText, Error) : nullptr;
						OutText = Component;
						return Actor != nullptr ? ResolveComponent(*Actor, Component, 0, TEXT("agen_set_component_properties"), Error) : nullptr;
					}
					if (!Reference.TryGetStringField(TEXT("id"), OutText) && !Reference.TryGetStringField(TEXT("objectPath"), OutText))
					{
						Fail(FString::Printf(TEXT("'%s': object reference needs id, objectPath, or actor and component"), *Name));
						return nullptr;
					}
				}
				else if (Json->Type == EJson::String)
				{
					OutText = Json->AsString();
				}
				else
				{
					Expects(TEXT("an object reference"), Json);
					return nullptr;
				}
				if (OutText.StartsWith(TEXT("/")) || World == nullptr)
				{
					AActor* Found = FindObject<AActor>(nullptr, *OutText);
					if (!IsValid(Found) || Found->GetWorld() != World)
					{
						return ResolveAsset(OutText, Error);
					}
					Actor = Found;
				}
				else
				{
					Actor = ResolveActor(World, OutText, Error);
				}
				if (Actor != nullptr && Wanted->IsChildOf<UActorComponent>())
				{
					for (UActorComponent* Component : OrderedComponents(*Actor))
					{
						if (Component->IsA(Wanted))
						{
							return Component;
						}
					}
				}
				return Actor;
			}

			bool SoftPath(FSoftObjectPath& Value, const UClass* MetaClass, const UClass* Wanted, const FJsonPtr& Json)
			{
				FString Text;
				if (Json->Type == EJson::Object)
				{
					Json->AsObject()->TryGetStringField(TEXT("objectPath"), Text);
				}
				else if (Json->Type == EJson::String)
				{
					Text = Json->AsString();
				}
				if (Json->IsNull() || (Json->Type == EJson::String && (Text.IsEmpty() || Text == TEXT("None"))))
				{
					Value.Reset();
					return true;
				}
				if (Text.IsEmpty())
				{
					return Expects(MetaClass != nullptr ? TEXT("a class name or path") : TEXT("an asset path"), Json);
				}
				if (MetaClass != nullptr)
				{
					const UClass* Class = ResolveClass(Text, MetaClass == UObject::StaticClass() ? nullptr : MetaClass, Error);
					Value = Class != nullptr ? FSoftObjectPath(Class) : Value;
					return Class != nullptr;
				}
				if (Wanted != nullptr && Wanted->IsChildOf<AActor>() && World != nullptr)
				{
					const AActor* Actor = ResolveActor(World, Text, Error);
					Value = Actor != nullptr ? FSoftObjectPath(Actor) : Value;
					return Actor != nullptr;
				}
				FString Package, ObjectPath;
				if (!NormalizeAssetPath(Text, Package, ObjectPath))
				{
					return Fail(InvalidAssetPathError(Text));
				}
				const FAssetData Asset = IAssetRegistry::GetChecked().GetAssetByObjectPath(FSoftObjectPath(ObjectPath));
				const UObject* Loaded = FindObject<UObject>(nullptr, *ObjectPath);
				if (!Asset.IsValid() && Loaded == nullptr)
				{
					return Fail(FString::Printf(TEXT("no asset found at '%s'"), *Text));
				}
				if (Wanted != nullptr && !(Loaded != nullptr ? Loaded->IsA(Wanted) : Asset.IsInstanceOf(Wanted)))
				{
					return Fail(FString::Printf(TEXT("expected a %s but '%s' is a %s"), *Wanted->GetName(), *Text,
						*(Loaded != nullptr ? Loaded->GetClass()->GetName() : Asset.AssetClassPath.GetAssetName().ToString())));
				}
				Value = FSoftObjectPath(ObjectPath);
				return true;
			}

			bool Convert(const FProperty* Property, void* Value, const FJsonPtr& Json, bool bElement = false)
			{
				if (!Json.IsValid())
				{
					return Expects(TEXT("a value"), Json);
				}
				if (Json->Type == EJson::Object)
				{
					for (const auto& Field : Json->AsObject()->Values)
					{
						if (FString(Field.Key).StartsWith(TEXT("__")))
						{
							return Fail(FString::Printf(TEXT("'%s': refusing to write a truncated or opaque value"), *Name));
						}
					}
				}
				const bool bText = Json->Type == EJson::String;
				if (Property->ArrayDim > 1 && !bElement)
				{
					if (Json->Type != EJson::Array || Json->AsArray().Num() != Property->ArrayDim)
					{
						return Expects(*FString::Printf(TEXT("an array of %d elements"), Property->ArrayDim), Json);
					}
					for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
					{
						if (!Convert(Property, static_cast<uint8*>(Value) + Index * Property->GetElementSize(), Json->AsArray()[Index], true))
						{
							return false;
						}
					}
					return true;
				}
				if (const FEnumProperty* Enumeration = CastField<FEnumProperty>(Property))
				{
					return Enum(Enumeration->GetEnum(), Enumeration->GetUnderlyingProperty(), Value, Json);
				}
				if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
				{
					const UEnum* Enumeration = Numeric->GetIntPropertyEnum();
					return Enumeration != nullptr ? Enum(Enumeration, Numeric, Value, Json) : Number(Numeric, Value, Json);
				}
				if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
				{
					if (bText)
					{
						return Import(Property, Value, Json->AsString());
					}
					if (Json->Type != EJson::Boolean && Json->Type != EJson::Number)
					{
						return Expects(TEXT("true or false"), Json);
					}
					Bool->SetPropertyValue(Value, Json->Type == EJson::Boolean ? Json->AsBool() : Json->AsNumber() != 0.0);
					return true;
				}
				if (Property->IsA<FStrProperty>() || Property->IsA<FNameProperty>() || Property->IsA<FTextProperty>())
				{
					if (!bText && !Json->IsNull())
					{
						return Expects(TEXT("a string"), Json);
					}
					const FString Text = bText ? Json->AsString() : FString();
					if (const FStrProperty* String = CastField<FStrProperty>(Property))
					{
						String->SetPropertyValue(Value, Text);
					}
					else if (const FTextProperty* Localized = CastField<FTextProperty>(Property))
					{
						Localized->SetPropertyValue(Value, FText::FromString(Text));
					}
					else if (Text.Len() >= NAME_SIZE)
					{
						return Fail(FString::Printf(TEXT("'%s' expects a string of at most 1023 characters"), *Name));
					}
					else
					{
						CastFieldChecked<FNameProperty>(Property)->SetPropertyValue(Value, FName(*Text));
					}
					return true;
				}
				if (const FStructProperty* Structure = CastField<FStructProperty>(Property))
				{
					return Struct(Structure, Value, Json);
				}
				if (const FSoftClassProperty* SoftClass = CastField<FSoftClassProperty>(Property))
				{
					FSoftObjectPath Path;
					if (!SoftPath(Path, SoftClass->MetaClass != nullptr ? SoftClass->MetaClass.Get() : UObject::StaticClass(), nullptr, Json))
					{
						return false;
					}
					*static_cast<FSoftObjectPtr*>(Value) = FSoftObjectPtr(Path);
					return true;
				}
				if (const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(Property))
				{
					FSoftObjectPath Path;
					if (!SoftPath(Path, nullptr, Soft->PropertyClass, Json))
					{
						return false;
					}
					*static_cast<FSoftObjectPtr*>(Value) = FSoftObjectPtr(Path);
					return true;
				}
				if (const FClassProperty* Class = CastField<FClassProperty>(Property))
				{
					const bool bNone = Json->IsNull() || (bText && (Json->AsString().IsEmpty() || Json->AsString() == TEXT("None")));
					if (!bNone && !bText)
					{
						return Expects(TEXT("a class name or path"), Json);
					}
					UClass* Found = bNone ? nullptr : ResolveClass(Json->AsString(), Class->MetaClass, Error);
					Class->SetObjectPropertyValue(Value, Found);
					return bNone || Found != nullptr;
				}
				const FObjectPropertyBase* Reference = CastField<FObjectPropertyBase>(Property);
				const FInterfaceProperty* Interface = CastField<FInterfaceProperty>(Property);
				if (Reference != nullptr || Interface != nullptr)
				{
					UObject* Found = nullptr;
					if (!Json->IsNull() && !(bText && (Json->AsString().IsEmpty() || Json->AsString() == TEXT("None"))))
					{
						const UClass* Wanted = Reference != nullptr ? Reference->PropertyClass.Get() : Interface->InterfaceClass.Get();
						FString Text;
						Found = Object(Json, Wanted, Text);
						if (Found == nullptr)
						{
							return false;
						}
						if (Reference != nullptr ? !Found->IsA(Wanted) : !Found->GetClass()->ImplementsInterface(Wanted))
						{
							return Fail(FString::Printf(TEXT("expected a %s but '%s' is a %s"), *Wanted->GetName(), *Text, *Found->GetClass()->GetName()));
						}
					}
					if (Reference != nullptr)
					{
						Reference->SetObjectPropertyValue(Value, Found);
					}
					else
					{
						FScriptInterface& Pair = *static_cast<FScriptInterface*>(Value);
						Pair.SetObject(Found);
						Pair.SetInterface(Found != nullptr ? Found->GetInterfaceAddress(Interface->InterfaceClass) : nullptr);
					}
					return true;
				}

				const FArrayProperty* Array = CastField<FArrayProperty>(Property);
				const FSetProperty* Set = CastField<FSetProperty>(Property);
				const FMapProperty* Map = CastField<FMapProperty>(Property);
				if (Array != nullptr || Set != nullptr || Map != nullptr)
				{
					if (bText)
					{
						return Import(Property, Value, Json->AsString());
					}
					if (Json->Type != EJson::Array)
					{
						return Expects(Map != nullptr ? TEXT("an array of {key, value}") : TEXT("an array"), Json);
					}
					return Container(Array, Set, Map, Value, Json);
				}
				if (const FOptionalProperty* Optional = CastField<FOptionalProperty>(Property))
				{
					if (Json->IsNull())
					{
						Optional->MarkUnset(Value);
						return true;
					}
					return Convert(Optional->GetValueProperty(), Optional->MarkSetAndGetInitializedValuePointerToReplace(Value), Json);
				}
				return bText ? Import(Property, Value, Json->AsString()) : Fail(FString::Printf(TEXT("unsupported property type %s for '%s'"), *Property->GetCPPType(), *Name));
			}

			bool Container(const FArrayProperty* Array, const FSetProperty* Set, const FMapProperty* Map, void* Value, const FJsonPtr& Json)
			{
				const TArray<FJsonPtr>& Elements = Json->AsArray();
				if (Array != nullptr)
				{
					FScriptArrayHelper Helper(Array, Value);
					Helper.EmptyAndAddValues(Elements.Num());
					for (int32 Index = 0; Index < Elements.Num(); ++Index)
					{
						if (!Convert(Array->Inner, Helper.GetRawPtr(Index), Elements[Index]))
						{
							return false;
						}
					}
					return true;
				}
				// Elements are made outside, and only added whole.
				const FProperty* KeyProperty = Set != nullptr ? Set->ElementProp : Map->KeyProp;
				if (Set != nullptr)
				{
					FScriptSetHelper(Set, Value).EmptyElements();
				}
				else
				{
					FScriptMapHelper(Map, Value).EmptyValues();
				}
				for (const FJsonPtr& Element : Elements)
				{
					FJsonPtr KeyJson = Element, ValueJson;
					if (Map != nullptr)
					{
						KeyJson = Element.IsValid() && Element->Type == EJson::Object ? Element->AsObject()->TryGetField(TEXT("key")) : nullptr;
						ValueJson = KeyJson.IsValid() ? Element->AsObject()->TryGetField(TEXT("value")) : nullptr;
						if (!ValueJson.IsValid())
						{
							return Expects(TEXT("an array of {key, value}"), Element);
						}
					}
					void* Key = KeyProperty->AllocateAndInitializeValue();
					bool bConverted = Convert(KeyProperty, Key, KeyJson);
					if (Map != nullptr)
					{
						void* Mapped = Map->ValueProp->AllocateAndInitializeValue();
						bConverted = bConverted && Convert(Map->ValueProp, Mapped, ValueJson);
						if (bConverted)
						{
							FScriptMapHelper(Map, Value).AddPair(Key, Mapped);
						}
						Map->ValueProp->DestroyAndFreeValue(Mapped);
					}
					else if (bConverted)
					{
						FScriptSetHelper(Set, Value).AddElement(Key);
					}
					KeyProperty->DestroyAndFreeValue(Key);
					if (!bConverted)
					{
						return false;
					}
				}
				return true;
			}
		};
	}

	void FWriteReport::Write(FJsonObject& Data) const
	{
		Data.SetNumberField(TEXT("appliedCount"), Applied.Num());
		Data.SetArrayField(TEXT("applied"), JsonStrings(Applied));
		Data.SetObjectField(TEXT("values"), Values);
		TArray<TSharedPtr<FJsonValue>> Items;
		for (const TPair<FString, FString>& Entry : Failed)
		{
			const TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
			Item->SetStringField(TEXT("property"), Entry.Key);
			Item->SetStringField(TEXT("error"), Entry.Value);
			Items.Add(MakeShared<FJsonValueObject>(Item));
		}
		Data.SetArrayField(TEXT("failed"), MoveTemp(Items));
	}

	const FProperty* FindWritableProperty(UObject* Object, const FString& Key, FString& OutError)
	{
		const FProperty* Other = nullptr;
		const FProperty* Property = WriterMatch(Object->GetClass(), Key, Other);
		if (Property == nullptr)
		{
			TArray<FString> Names;
			for (TFieldIterator<FProperty> It(Object->GetClass()); It && Names.Num() <= 30; ++It)
			{
				if (IsListedProperty(*It))
				{
					Names.Add(It->GetAuthoredName());
				}
			}
			const bool bMore = Names.Num() > 30;
			Names.SetNum(FMath::Min(Names.Num(), 30));
			OutError = FString::Printf(TEXT("no editable property '%s' on %s. Valid names: %s%s"), *Key, *Object->GetClass()->GetName(), *FString::Join(Names, TEXT(", ")), bMore ? TEXT(", ...") : TEXT(""));
			return nullptr;
		}
		const FString Name = Property->GetAuthoredName();
		if (Other != nullptr)
		{
			OutError = FString::Printf(TEXT("'%s' matches more than one property (%s, %s). Use the exact name."), *Key, *Name, *Other->GetAuthoredName());
		}
		else if (Property->HasAnyPropertyFlags(CPF_InstancedReference | CPF_ContainsInstancedReference) || Property->IsA<FFieldPathProperty>())
		{
			OutError = FString::Printf(TEXT("unsupported property type %s for '%s'"), *Property->GetCPPType(), *Name);
		}
		else if (Property->HasAnyPropertyFlags(CPF_EditConst) || (!Property->HasAnyPropertyFlags(CPF_Edit) && Property->HasAnyPropertyFlags(CPF_BlueprintReadOnly)))
		{
			OutError = FString::Printf(TEXT("'%s' is read-only"), *Name);
		}
		else if (Property->HasAnyPropertyFlags(CPF_DisableEditOnInstance) && !Object->IsTemplate() && Object->GetTypedOuter<ULevel>() != nullptr)
		{
			OutError = FString::Printf(TEXT("'%s' can only be edited in the class defaults, not on a placed instance"), *Name);
		}
		else if (!Object->CanEditChange(Property))
		{
			OutError = FString::Printf(TEXT("'%s' cannot be edited right now (its edit condition is not met)"), *Name);
		}
		else
		{
			return Property;
		}
		return nullptr;
	}

	UObject* WriteProperties(UObject* Object, const FJsonObject& Properties, FAgenEditScope& Scope, FWriteReport& Out)
	{
		const UActorComponent* AsComponent = Cast<UActorComponent>(Object);
		const TWeakObjectPtr<AActor> Owner = AsComponent != nullptr ? AsComponent->GetOwner() : nullptr;
		const FString ComponentName = Object->GetName();
		const auto FindAgain = [&]() -> UObject*
		{
			if (IsValid(Object) || !Owner.IsValid())
			{
				return IsValid(Object) ? Object : nullptr;
			}
			for (UActorComponent* Component : Owner->GetComponents())
			{
				if (IsValid(Component) && Component->GetName() == ComponentName)
				{
					return Component;
				}
			}
			return nullptr;
		};

		TArray<TPair<FString, const FProperty*>> Done;
		for (const auto& Field : Properties.Values)
		{
			const FString Key(Field.Key);
			Object = FindAgain();
			if (Object == nullptr)
			{
				Out.Failed.Emplace(Key, FString::Printf(TEXT("'%s' was re-created by the actor's construction script and no longer exists; '%s' was not set"), *ComponentName, *Key));
				continue;
			}
			FConverter Converter;
			const FProperty* Property = FindWritableProperty(Object, Key, Converter.Error);
			if (Property == nullptr)
			{
				Out.Failed.Emplace(Key, Converter.Error);
				continue;
			}
			Converter.Owner = Object;
			Converter.World = Object->GetWorld();
			Converter.Name = Property->GetAuthoredName();

			const void* Current = Property->ContainerPtrToValuePtr<void>(Object);
			void* Scratch = Property->AllocateAndInitializeValue();
			Property->CopyCompleteValue(Scratch, Current);
			if (!Converter.Convert(Property, Scratch, Field.Value))
			{
				Out.Failed.Emplace(Key, Converter.Error);
			}
			else
			{
				bool bSame = true;
				for (int32 Index = 0; Index < Property->ArrayDim; ++Index)
				{
					const int32 Offset = Index * Property->GetElementSize();
					bSame &= Property->Identical(static_cast<const uint8*>(Current) + Offset, static_cast<const uint8*>(Scratch) + Offset, PPF_None);
				}
				if (!bSame)
				{
					FProperty* Changed = const_cast<FProperty*>(Property);
					Scope.Touch(Object);
					Object->PreEditChange(Changed);
					Property->SetValue_InContainer(Object, Scratch);
					FPropertyChangedEvent Event(Changed, EPropertyChangeType::ValueSet);
					Object->PostEditChangeProperty(Event);
				}
				Out.Applied.Add(Key);
				Done.Emplace(Key, Property);
			}
			Property->DestroyAndFreeValue(Scratch);
		}
		Object = FindAgain();
		if (Object != nullptr)
		{
			for (const TPair<FString, const FProperty*>& Entry : Done)
			{
				Out.Values->SetField(Entry.Key, ReadProperty(Object, Entry.Value, 2));
			}
		}
		return Object;
	}

	FAgenResult Ops::SetComponentProperties(const FJsonObject& Params)
	{
		check(IsInGameThread());
		static const FString Tool = TEXT("agen_set_component_properties");
		FString Error, Target, ComponentType;
		TArray<FString> Targets;
		const TSharedPtr<FJsonValue> Properties = Params.TryGetField(TEXT("properties"));
		if (Properties.IsValid() && !Properties->IsNull() && Properties->Type != EJson::Object)
		{
			return Fail(TEXT("properties must be an object"));
		}
		if (!Properties.IsValid() || Properties->IsNull() || Properties->AsObject()->Values.IsEmpty())
		{
			return Fail(Tool + TEXT(" requires properties: {name: value, ...}"));
		}
		if (!ReadStringParam(Params, TEXT("componentType"), ComponentType, Error) || !ReadStringParam(Params, TEXT("target"), Target, Error) || !ReadStringsParam(Params, TEXT("targets"), Targets, Error))
		{
			return Fail(Error);
		}
		if (ComponentType.IsEmpty())
		{
			return Fail(Tool + TEXT(" requires componentType"));
		}
		const int32 Index = ReadIntParam(Params, TEXT("componentIndex"), 0, 0, MAX_int32);
		const bool bBatch = !Targets.IsEmpty();
		if (!bBatch || !Target.IsEmpty())
		{
			Targets.Insert(Target, 0);
		}
		if (Targets.Num() > 500)
		{
			return Fail(FString::Printf(TEXT("%s accepts at most 500 targets per call (got %d)"), *Tool, Targets.Num()));
		}
		UWorld* World = RequireEditWorld(Tool, Error);
		if (World == nullptr)
		{
			return Fail(Error);
		}

		struct FItem
		{
			AActor* Actor = nullptr;
			UObject* Object = nullptr;
			FString Error;
		};
		TArray<FItem> Items;
		for (const FString& Ref : Targets)
		{
			FItem& Item = Items.AddDefaulted_GetRef();
			Item.Actor = ResolveActor(World, Ref, Item.Error);
			if (Item.Actor == nullptr)
			{
				continue;
			}
			if (Items.ContainsByPredicate([&Item](const FItem& Other) { return &Other != &Item && Other.Actor == Item.Actor; }))
			{
				Item.Error = TEXT("duplicate of an earlier target");
				continue;
			}
			Item.Error = LockedLevelError(*Item.Actor);
			if (Item.Error.IsEmpty())
			{
				Item.Object = ComponentType.Equals(TEXT("Actor"), ESearchCase::IgnoreCase) ? static_cast<UObject*>(Item.Actor) : ResolveComponent(*Item.Actor, ComponentType, Index, Tool, Item.Error);
			}
		}
		if (!bBatch && Items[0].Object == nullptr)
		{
			return Fail(Items[0].Error);
		}

		FAgenEditScope Scope(TEXT("AgenUnLink set properties"));
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		TArray<TSharedPtr<FJsonValue>> Results;
		int32 Applied = 0;
		for (int32 ItemIndex = 0; ItemIndex < Items.Num(); ++ItemIndex)
		{
			FItem& Item = Items[ItemIndex];
			const TSharedRef<FJsonObject> Result = bBatch ? MakeShared<FJsonObject>() : Data;
			if (bBatch)
			{
				Result->SetStringField(TEXT("target"), Targets[ItemIndex]);
				Result->SetBoolField(TEXT("ok"), Item.Object != nullptr);
				Results.Add(MakeShared<FJsonValueObject>(Result));
			}
			if (Item.Object == nullptr)
			{
				Result->SetStringField(TEXT("error"), Item.Error);
				continue;
			}
			const bool bActor = Item.Object == Item.Actor;
			const FString Name = Item.Object->GetName(), Class = Item.Object->GetClass()->GetName();
			FWriteReport Report;
			WriteProperties(Item.Object, *Properties->AsObject(), Scope, Report);
			Applied += Report.Applied.Num();
			Result->SetStringField(TEXT("id"), ActorId(*Item.Actor));
			Result->SetField(TEXT("component"), JsonTextOrNull(bActor ? FString() : Name));
			Result->SetStringField(TEXT("class"), Class);
			Report.Write(*Result);
		}
		if (bBatch)
		{
			Data->SetNumberField(TEXT("targetCount"), Targets.Num());
			Data->SetNumberField(TEXT("appliedCount"), Applied);
			Data->SetArrayField(TEXT("results"), MoveTemp(Results));
		}
		Scope.Finish(*Data);
		return Ok(Data);
	}
}
