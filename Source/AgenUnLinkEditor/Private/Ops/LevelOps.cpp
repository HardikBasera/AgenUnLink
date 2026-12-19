#include "Ops/OpsCommon.h"
#include "EditorLevelUtils.h"
#include "Engine/Level.h"
#include "Engine/LevelStreamingDynamic.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Misc/PackageName.h"
#include "Ops/ObjectResolver.h"

namespace AgenUnLink::Ops
{
	namespace
	{
		/** The packages of every loaded level, with those of actors that are saved in files of their own. */
		TArray<UPackage*> LevelOpsPackages(const UWorld& World)
		{
			TArray<UPackage*> Packages;
			for (const ULevel* Level : World.GetLevels())
			{
				if (Level != nullptr)
				{
					Packages.AddUnique(Level->GetOutermost());
					for (UPackage* External : Level->GetLoadedExternalObjectPackages())
					{
						Packages.AddUnique(External);
					}
				}
			}
			return Packages;
		}

		FString LevelOpsSave(UWorld& World, const FString& Package)
		{
			// No dialog may open: nobody is there to answer it.
			TGuardValue<bool> Quiet(GIsRunningUnattendedScript, true);
			if (!Package.IsEmpty() && Package != World.GetOutermost()->GetName())
			{
				return UEditorLoadingAndSavingUtils::SaveMap(&World, Package) ? FString() : FString::Printf(TEXT("could not save the level as '%s' - see agen_read_console"), *Package);
			}
			TArray<UPackage*> Packages = LevelOpsPackages(World);
			Packages.RemoveAll([](const UPackage* Candidate) { return FPackageName::IsTempPackage(Candidate->GetName()); });
			for (const UPackage* Candidate : Packages)
			{
				if (!IsProjectPath(Candidate->GetName()) && (Candidate->IsDirty() || Candidate == World.GetOutermost()))
				{
					return FString::Printf(TEXT("refusing to change '%s': only project content (under /Game/ or a project plugin) can be modified"), *Candidate->GetName());
				}
			}
			return UEditorLoadingAndSavingUtils::SavePackages(Packages, true) ? FString() : FString(TEXT("could not save the level - its file may be read-only or checked in; see agen_read_console"));
		}
	}

	FAgenResult ManageLevel(const FJsonObject& Params)
	{
		check(IsInGameThread());
		static const FString Tool = TEXT("agen_manage_level");
		FString Error, Action, Path;
		bool bAdditive = false, bForce = false;
		if (!ReadStringParam(Params, TEXT("action"), Action, Error) || !ReadStringParam(Params, TEXT("path"), Path, Error)
			|| !ReadBoolParam(Params, TEXT("additive"), false, bAdditive, Error) || !ReadBoolParam(Params, TEXT("force"), false, bForce, Error))
		{
			return Fail(Error);
		}
		if (Action != TEXT("save") && Action != TEXT("open") && Action != TEXT("create"))
		{
			return Fail(Tool + TEXT(" action must be save, open, or create"));
		}
		if (Action == TEXT("open") && Path.IsEmpty())
		{
			return Fail(Tool + TEXT(" open requires path"));
		}
		FString Package, ObjectPath, Filename;
		if (!Path.IsEmpty() && !NormalizeAssetPath(Path, Package, ObjectPath))
		{
			return Fail(InvalidAssetPathError(Path));
		}
		if (IsPlayingOrStarting())
		{
			return Fail(PlayingError(Tool));
		}
		UWorld* World = EditorWorld();
		const bool bExists = !Package.IsEmpty() && FPackageName::DoesPackageExist(Package, &Filename);
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("action"), Action);

		if (Action != TEXT("open") && !Package.IsEmpty())
		{
			if (!IsProjectPath(Package))
			{
				return Fail(FString::Printf(TEXT("refusing to change '%s': only project content (under /Game/ or a project plugin) can be modified"), *Package));
			}
			if (bExists && (Action == TEXT("create") || World == nullptr || World->GetOutermost()->GetName() != Package))
			{
				return Fail(FString::Printf(TEXT("an asset already exists at '%s'"), *Package));
			}
		}
		if (Action == TEXT("save"))
		{
			if (World == nullptr)
			{
				return Fail(NoLevelError());
			}
			if (Package.IsEmpty() && FPackageName::IsTempPackage(World->GetOutermost()->GetName()))
			{
				return Fail(TEXT("this level was never saved - pass a path such as '/Game/Maps/MyLevel'"));
			}
			Error = LevelOpsSave(*World, Package);
			if (!Error.IsEmpty())
			{
				return Fail(Error);
			}
			Data->SetStringField(TEXT("path"), World->GetOutermost()->GetName());
			Data->SetBoolField(TEXT("ok"), true);
			return Ok(Data);
		}
		if (Action == TEXT("open") && (!bExists || !Filename.EndsWith(FPackageName::GetMapPackageExtension())))
		{
			return Fail(FString::Printf(TEXT("no level found at '%s'"), *Path));
		}

		const bool bAdd = Action == TEXT("open") && bAdditive;
		if (bAdd && World == nullptr)
		{
			return Fail(NoLevelError());
		}
		if (!bAdd && !bForce && World != nullptr)
		{
			TArray<FString> Dirty;
			for (const UPackage* Loaded : LevelOpsPackages(*World))
			{
				if (Loaded->IsDirty())
				{
					Dirty.Add(FPackageName::GetShortName(Loaded->GetName()));
				}
			}
			if (!Dirty.IsEmpty())
			{
				return Fail(FString::Printf(TEXT("the open level has unsaved changes (%s%s) - save it with {action:'save'}, or pass {force:true} to throw them away"),
					*FString::Join(TArray<FString>(Dirty.GetData(), FMath::Min(Dirty.Num(), 5)), TEXT(", ")), Dirty.Num() > 5 ? TEXT(", ...") : TEXT("")));
			}
		}

		TGuardValue<bool> Quiet(GIsRunningUnattendedScript, true);
		if (bAdd)
		{
			if (UEditorLevelUtils::AddLevelToWorld(World, *Package, ULevelStreamingDynamic::StaticClass()) == nullptr)
			{
				return Fail(FString::Printf(TEXT("could not add '%s' to the open level"), *Package));
			}
		}
		else
		{
			World = Action == TEXT("open") ? UEditorLoadingAndSavingUtils::LoadMap(Filename) : UEditorLoadingAndSavingUtils::NewBlankMap(false);
			if (World == nullptr)
			{
				return Fail(FString::Printf(TEXT("could not %s the level - see agen_read_console"), *Action));
			}
		}
		FString Note;
		if (Action == TEXT("create"))
		{
			if (Package.IsEmpty())
			{
				Note = TEXT("The new level is not saved. Use {action:'save', path:'/Game/...'} to keep it.");
			}
			else
			{
				Error = LevelOpsSave(*World, Package);
				if (!Error.IsEmpty())
				{
					return Fail(Error);
				}
			}
		}
		const FString Name = bAdd ? Package : World->GetOutermost()->GetName();
		Data->SetStringField(TEXT("name"), FPackageName::GetShortName(Name));
		Data->SetField(TEXT("path"), JsonTextOrNull(FPackageName::IsTempPackage(Name) ? FString() : Name));
		if (Action == TEXT("open"))
		{
			Data->SetBoolField(TEXT("additive"), bAdditive);
		}
		Data->SetField(TEXT("note"), bAdd ? DirtyNote(true, false) : JsonTextOrNull(Note));
		return Ok(Data);
	}
}
