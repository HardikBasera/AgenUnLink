#include "Ops/OpsCommon.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Bridge/CompileWatcher.h"
#include "Bridge/GameThreadQueue.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Texture.h"
#include "GameFramework/Actor.h"
#include "ILiveCodingModule.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/PackageName.h"
#include "Modules/ModuleManager.h"
#include "ObjectTools.h"
#include "Ops/ObjectResolver.h"
#include "Subsystems/EditorAssetSubsystem.h"
#include "UObject/ReferencerFinder.h"

namespace AgenUnLink::Ops
{
	namespace
	{
		const FString AssetOpsTool = TEXT("agen_manage_asset");

		/** The asset string of a place that may be written to. */
		bool AssetOpsPlace(const FString& Text, FString& OutPackage, FString& OutError)
		{
			FString ObjectPath;
			if (!NormalizeAssetPath(Text, OutPackage, ObjectPath))
			{
				OutError = InvalidAssetPathError(Text);
				return false;
			}
			if (!IsProjectPath(OutPackage))
			{
				OutError = FString::Printf(TEXT("refusing to change '%s': only project content (under /Game/ or a project plugin) can be modified"), *OutPackage);
				return false;
			}
			return true;
		}

		bool AssetOpsFree(const FString& Package, FString& OutError)
		{
			const UPackage* Loaded = FindPackage(nullptr, *Package);
			if (FPackageName::DoesPackageExist(Package) || (Loaded != nullptr && Loaded->FindAssetInPackage() != nullptr))
			{
				OutError = FString::Printf(TEXT("an asset already exists at '%s'"), *Package);
				return false;
			}
			return true;
		}

		/** A number as grey, [r,g,b(,a)], {r,g,b,a} or #RRGGBB. */
		bool AssetOpsColor(const TSharedPtr<FJsonValue>& Json, FLinearColor& Out)
		{
			if (Json->Type == EJson::String && Json->AsString().StartsWith(TEXT("#")) && (Json->AsString().Len() == 7 || Json->AsString().Len() == 9))
			{
				Out = FLinearColor(FColor::FromHex(Json->AsString()));
				return true;
			}
			TArray<TSharedPtr<FJsonValue>> Parts;
			if (Json->Type == EJson::Array)
			{
				Parts = Json->AsArray();
			}
			else if (Json->Type == EJson::Object)
			{
				for (const TCHAR* Key : { TEXT("r"), TEXT("g"), TEXT("b"), TEXT("a") })
				{
					if (const TSharedPtr<FJsonValue> Part = Json->AsObject()->TryGetField(Key))
					{
						Parts.Add(Part);
					}
				}
			}
			if (Parts.Num() < 3 || Parts.Num() > 4 || Parts.ContainsByPredicate([](const TSharedPtr<FJsonValue>& Part) { return !Part.IsValid() || Part->Type != EJson::Number; }))
			{
				return false;
			}
			Out = FLinearColor(Parts[0]->AsNumber(), Parts[1]->AsNumber(), Parts[2]->AsNumber(), Parts.Num() == 4 ? Parts[3]->AsNumber() : 1.0);
			return true;
		}

		struct FMaterialValue
		{
			FName Name;
			TOptional<float> Number;
			TOptional<FLinearColor> Color;
			UTexture* Texture = nullptr;
		};

		/** Matches Values against the parameters Parent has, or against those a new material gets. */
		bool AssetOpsMaterialValues(const UMaterialInterface* Parent, const FJsonObject* Values, TArray<FMaterialValue>& Out, FString& OutError)
		{
			TArray<FName> Numbers = { TEXT("Metallic"), TEXT("Specular"), TEXT("Roughness") }, Colors = { TEXT("BaseColor"), TEXT("EmissiveColor") }, Textures;
			if (Parent != nullptr)
			{
				const auto Names = [](const TArray<FMaterialParameterInfo>& Infos) { TArray<FName> Result; for (const FMaterialParameterInfo& Info : Infos) { Result.Add(Info.Name); } return Result; };
				TArray<FMaterialParameterInfo> Infos;
				TArray<FGuid> Ids;
				Parent->GetAllScalarParameterInfo(Infos, Ids);
				Numbers = Names(Infos);
				Parent->GetAllVectorParameterInfo(Infos, Ids);
				Colors = Names(Infos);
				Parent->GetAllTextureParameterInfo(Infos, Ids);
				Textures = Names(Infos);
			}
			if (Values == nullptr)
			{
				return true;
			}
			for (const auto& Field : Values->Values)
			{
				const FString Key(Field.Key);
				FMaterialValue& Value = Out.AddDefaulted_GetRef();
				Value.Name = *Key;
				const TCHAR* Wanted = nullptr;
				if (Numbers.Contains(Value.Name))
				{
					if (Field.Value->Type == EJson::Number) { Value.Number = float(Field.Value->AsNumber()); }
					else { Wanted = TEXT("a number"); }
				}
				else if (Colors.Contains(Value.Name))
				{
					FLinearColor Color;
					if (AssetOpsColor(Field.Value, Color)) { Value.Color = Color; }
					else { Wanted = TEXT("a colour: [r,g,b], {r,g,b} or '#RRGGBB'"); }
				}
				else if (Textures.Contains(Value.Name))
				{
					if (Field.Value->Type != EJson::String) { Wanted = TEXT("the path of a texture"); }
					else
					{
						UObject* Asset = ResolveAsset(Field.Value->AsString(), OutError);
						Value.Texture = Cast<UTexture>(Asset);
						if (Asset == nullptr) { return false; }
						if (Value.Texture == nullptr) { Wanted = TEXT("the path of a texture"); }
					}
				}
				else
				{
					TArray<FString> Known;
					for (const TArray<FName>* Group : { &Numbers, &Colors, &Textures })
					{
						for (const FName& Name : *Group) { Known.Add(Name.ToString()); }
					}
					OutError = FString::Printf(TEXT("'%s' has no parameter '%s'. Parameters: %s"), Parent != nullptr ? *Parent->GetName() : TEXT("a new material"), *Key, Known.IsEmpty() ? TEXT("none") : *FString::Join(Known, TEXT(", ")));
					return false;
				}
				if (Wanted != nullptr)
				{
					OutError = FString::Printf(TEXT("'%s' expects %s"), *Key, Wanted);
					return false;
				}
			}
			return true;
		}

		UObject* AssetOpsCreateMaterial(const FString& Package, UMaterialInterface* Parent, const TArray<FMaterialValue>& Values)
		{
			UPackage* Outer = CreatePackage(*Package);
			const FName Name = *FPackageName::GetShortName(Package);
			const EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
			if (Parent != nullptr)
			{
				UMaterialInstanceConstant* Instance = NewObject<UMaterialInstanceConstant>(Outer, Name, Flags);
				Instance->SetParentEditorOnly(Parent);
				for (const FMaterialValue& Value : Values)
				{
					if (Value.Number.IsSet()) { Instance->SetScalarParameterValueEditorOnly(FMaterialParameterInfo(Value.Name), Value.Number.GetValue()); }
					else if (Value.Color.IsSet()) { Instance->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(Value.Name), Value.Color.GetValue()); }
					else { Instance->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(Value.Name), Value.Texture); }
				}
				Instance->PostEditChange();
				return Instance;
			}
			UMaterial* Material = NewObject<UMaterial>(Outer, Name, Flags);
			const auto Find = [&Values](const TCHAR* Key) { return Values.FindByPredicate([Key](const FMaterialValue& Value) { return Value.Name == Key; }); };
			int32 Y = 0;
			const auto AddColor = [&](const TCHAR* Key, const FLinearColor& Default, EMaterialProperty Property)
			{
				UMaterialExpressionVectorParameter* Node = Cast<UMaterialExpressionVectorParameter>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionVectorParameter::StaticClass(), -400, Y));
				Node->ParameterName = Key;
				Node->DefaultValue = Find(Key) != nullptr ? Find(Key)->Color.GetValue() : Default;
				UMaterialEditingLibrary::ConnectMaterialProperty(Node, FString(), Property);
				Y += 220;
			};
			const auto AddNumber = [&](const TCHAR* Key, float Default, EMaterialProperty Property)
			{
				UMaterialExpressionScalarParameter* Node = Cast<UMaterialExpressionScalarParameter>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionScalarParameter::StaticClass(), -400, Y));
				Node->ParameterName = Key;
				Node->DefaultValue = Find(Key) != nullptr ? Find(Key)->Number.GetValue() : Default;
				UMaterialEditingLibrary::ConnectMaterialProperty(Node, FString(), Property);
				Y += 100;
			};
			AddColor(TEXT("BaseColor"), FLinearColor(0.5f, 0.5f, 0.5f), MP_BaseColor);
			AddNumber(TEXT("Metallic"), 0.0f, MP_Metallic);
			AddNumber(TEXT("Specular"), 0.5f, MP_Specular);
			AddNumber(TEXT("Roughness"), 0.5f, MP_Roughness);
			AddColor(TEXT("EmissiveColor"), FLinearColor::Black, MP_EmissiveColor);
			UMaterialEditingLibrary::RecompileMaterial(Material);
			return Material;
		}

		/** The packages that use Asset: those on disk, and those only in memory. */
		TArray<FString> AssetOpsReferencers(UObject* Asset, const FString& Package)
		{
			TSet<FString> Found;
			TArray<FName> OnDisk;
			IAssetRegistry::GetChecked().GetReferencers(*Package, OnDisk);
			for (const FName& Name : OnDisk)
			{
				Found.Add(Name.ToString());
			}
			TArray<UObject*> Referencees = { Asset };
			if (const UBlueprint* Blueprint = Cast<UBlueprint>(Asset))
			{
				Referencees.Add(Blueprint->GeneratedClass);
			}
			for (const UObject* User : FReferencerFinder::GetAllReferencers(Referencees, nullptr, EReferencerFinderFlags::SkipInnerReferences))
			{
				const UPackage* Owner = User->GetOutermost();
				if (Owner != GetTransientPackage() && !FPackageName::IsScriptPackage(Owner->GetName()) && (User->IsAsset() || User->GetTypedOuter<UWorld>() != nullptr || User->GetTypedOuter<UBlueprint>() != nullptr))
				{
					Found.Add(Owner->GetName());
				}
			}
			Found.Remove(Package);
			TArray<FString> Result = Found.Array();
			Result.Sort();
			return Result;
		}
	}

	FAgenResult ManageAsset(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error, Action, Path, Destination, Target, ParentText;
		if (!ReadStringParam(Params, TEXT("action"), Action, Error) || !ReadStringParam(Params, TEXT("path"), Path, Error) || !ReadStringParam(Params, TEXT("destination"), Destination, Error)
			|| !ReadStringParam(Params, TEXT("target"), Target, Error) || !ReadStringParam(Params, TEXT("parent"), ParentText, Error))
		{
			return Fail(Error);
		}
		const bool bMove = Action == TEXT("move"), bCopy = Action == TEXT("copy"), bDelete = Action == TEXT("delete"), bBlueprint = Action == TEXT("create_blueprint"), bMaterial = Action == TEXT("create_material");
		if (!bMove && !bCopy && !bDelete && !bBlueprint && !bMaterial)
		{
			return Fail(AssetOpsTool + TEXT(" action must be move, copy, delete, create_blueprint, or create_material"));
		}
		if (Path.IsEmpty())
		{
			return Fail(FString::Printf(TEXT("%s %s requires path"), *AssetOpsTool, *Action));
		}
		if ((bMove || bCopy) && Destination.IsEmpty())
		{
			return Fail(FString::Printf(TEXT("%s %s requires destination"), *AssetOpsTool, *Action));
		}
		const TSharedPtr<FJsonValue> Properties = Params.TryGetField(TEXT("properties"));
		if (Properties.IsValid() && !Properties->IsNull() && Properties->Type != EJson::Object)
		{
			return Fail(TEXT("properties must be an object"));
		}
		if (IsPlayingOrStarting())
		{
			return Fail(PlayingError(AssetOpsTool));
		}

		// A copy may be taken of anything; everything else changes the place Path names.
		FString Package, ObjectPath, To;
		if (bCopy ? !NormalizeAssetPath(Path, Package, ObjectPath) : !AssetOpsPlace(Path, Package, Error))
		{
			return Fail(bCopy ? InvalidAssetPathError(Path) : Error);
		}
		UObject* Asset = nullptr;
		if (bMove || bCopy || bDelete)
		{
			Asset = ResolveAsset(Path, Error);
			if (Asset == nullptr || ((bMove || bCopy) && (!AssetOpsPlace(Destination, To, Error) || !AssetOpsFree(To, Error))))
			{
				return Fail(Error);
			}
		}
		else if (!AssetOpsFree(Package, Error))
		{
			return Fail(Error);
		}

		TGuardValue<bool> Quiet(GIsRunningUnattendedScript, true);
		UEditorAssetSubsystem* Assets = GEditor->GetEditorSubsystem<UEditorAssetSubsystem>();
		FString Result, ResultPath = Package;
		UObject* Changed = nullptr;
		if (bMove)
		{
			if (!Assets->RenameAsset(Package, To))
			{
				return Fail(FString::Printf(TEXT("could not move '%s' - see agen_read_console"), *Package));
			}
			Changed = Asset;
			ResultPath = To;
			Result = FString::Printf(TEXT("moved '%s' to '%s'"), *Package, *To);
		}
		else if (bCopy)
		{
			Changed = Assets->DuplicateAsset(Package, To);
			if (Changed == nullptr)
			{
				return Fail(FString::Printf(TEXT("could not copy '%s' - see agen_read_console"), *Package));
			}
			ResultPath = To;
			Result = FString::Printf(TEXT("copied '%s' to '%s'"), *Package, *To);
		}
		else if (bDelete)
		{
			const TArray<FString> Users = AssetOpsReferencers(Asset, Package);
			if (!Users.IsEmpty())
			{
				return Fail(FString::Printf(TEXT("'%s' is still used by %d package(s): %s%s"), *Package, Users.Num(), *FString::Join(TArray<FString>(Users.GetData(), FMath::Min(Users.Num(), 10)), TEXT(", ")), Users.Num() > 10 ? TEXT(", ...") : TEXT("")));
			}
			const FString ClassName = Asset->GetClass()->GetName();
			if (!Assets->DeleteAsset(Package))
			{
				return Fail(FString::Printf(TEXT("could not delete '%s' - see agen_read_console"), *Package));
			}
			Result = FString::Printf(TEXT("deleted the %s and its file"), *ClassName);
		}
		else if (bBlueprint)
		{
			if (!Target.IsEmpty())
			{
				UWorld* World = EditorWorld();
				AActor* Actor = World != nullptr ? ResolveActor(World, Target, Error) : nullptr;
				if (Actor == nullptr)
				{
					return Fail(World != nullptr ? Error : NoLevelError());
				}
				FKismetEditorUtilities::FCreateBlueprintFromActorParams Options;
				Options.bReplaceActor = false;
				Options.bOpenBlueprint = false;
				Changed = FKismetEditorUtilities::CreateBlueprintFromActor(Package, Actor, Options);
				Result = FString::Printf(TEXT("created a Blueprint from '%s'"), *ActorName(*Actor));
			}
			else
			{
				UClass* Parent = ResolveClass(ParentText.IsEmpty() ? FString(TEXT("/Script/Engine.Actor")) : ParentText, nullptr, Error);
				if (Parent == nullptr)
				{
					return Fail(Error);
				}
				if (!FKismetEditorUtilities::CanCreateBlueprintOfClass(Parent))
				{
					return Fail(FString::Printf(TEXT("a Blueprint cannot derive from '%s'"), *Parent->GetPathName()));
				}
				Changed = FKismetEditorUtilities::CreateBlueprint(Parent, CreatePackage(*Package), *FPackageName::GetShortName(Package), BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
				Result = FString::Printf(TEXT("created a Blueprint derived from %s"), *Parent->GetName());
			}
			if (Changed == nullptr)
			{
				return Fail(FString::Printf(TEXT("could not create the Blueprint '%s' - see agen_read_console"), *Package));
			}
		}
		else
		{
			UMaterialInterface* Parent = nullptr;
			if (!ParentText.IsEmpty())
			{
				UObject* Found = ResolveAsset(ParentText, Error);
				Parent = Cast<UMaterialInterface>(Found);
				if (Parent == nullptr)
				{
					return Fail(Found == nullptr ? Error : FString::Printf(TEXT("expected a MaterialInterface but '%s' is a %s"), *ParentText, *Found->GetClass()->GetName()));
				}
			}
			TArray<FMaterialValue> Values;
			if (!AssetOpsMaterialValues(Parent, Properties.IsValid() && !Properties->IsNull() ? Properties->AsObject().Get() : nullptr, Values, Error))
			{
				return Fail(Error);
			}
			Changed = AssetOpsCreateMaterial(Package, Parent, Values);
			Result = Parent != nullptr ? FString::Printf(TEXT("created a material instance of '%s'"), *Parent->GetName()) : FString(TEXT("created a material with the parameters BaseColor, Metallic, Specular, Roughness and EmissiveColor"));
		}
		if (bBlueprint || bMaterial)
		{
			IAssetRegistry::GetChecked().AssetCreated(Changed);
			Changed->MarkPackageDirty();
		}

		const bool bDirty = Changed != nullptr && Changed->GetOutermost()->IsDirty();
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("action"), Action);
		Data->SetStringField(TEXT("path"), ResultPath);
		Data->SetBoolField(TEXT("ok"), true);
		Data->SetBoolField(TEXT("permanent"), true);
		Data->SetStringField(TEXT("result"), Result);
		Data->SetBoolField(TEXT("assetsDirty"), bDirty);
		Data->SetField(TEXT("note"), DirtyNote(false, bDirty));
		return Ok(Data);
	}

	FAgenResult RefreshAssets(const FJsonObject& Params)
	{
		check(IsInGameThread());
		const bool bCompiling = FAgenCompileWatcher::IsCompiling();
		ILiveCodingModule* LiveCoding = FModuleManager::GetModulePtr<ILiveCodingModule>(LIVE_CODING_MODULE_NAME);
		const bool bCode = FPaths::DirectoryExists(FPaths::GameSourceDir());
		const bool bCanCompile = bCode && LiveCoding != nullptr && (LiveCoding->IsEnabledForSession() || LiveCoding->CanEnableForSession());
		FAgenGameThreadQueue::Get().RunAfter(0.25f, [bCanCompile]
		{
			IAssetRegistry::GetChecked().ScanPathsSynchronous({ TEXT("/Game") }, true);
			ILiveCodingModule* Module = FModuleManager::GetModulePtr<ILiveCodingModule>(LIVE_CODING_MODULE_NAME);
			if (bCanCompile && Module != nullptr && !Module->IsCompiling())
			{
				FAgenCompileWatcher::Get().CompileStarted();
				Module->EnableForSession(true);
				Module->Compile(ELiveCodingCompileFlags::None, nullptr);
			}
		});
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("status"), TEXT("refresh scheduled"));
		Data->SetBoolField(TEXT("scheduled"), true);
		Data->SetBoolField(TEXT("isCompiling"), bCompiling);
		Data->SetStringField(TEXT("note"), bCanCompile
			? TEXT("Content is rescanned and C++ is compiled with Live Coding in a moment. Poll agen_get_compile_errors until isCompiling is false. New classes and changed headers need an editor restart and a full build.")
			: bCode ? TEXT("Content is rescanned. C++ was NOT compiled because Live Coding is off: build the project outside the editor, with the editor closed.") : TEXT("Content is rescanned. The project has no C++ code."));
		return Ok(Data);
	}
}
