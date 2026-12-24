#include "Ops/OpsCommon.h"
#include "Chat/ChatUndo.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "LevelUtils.h"
#include "Misc/PackageName.h"
#include "Ops/ObjectResolver.h"
#include "ScopedTransaction.h"

namespace AgenUnLink
{
	namespace
	{
		double OpsRound6(double Value)
		{
			return FMath::RoundToDouble(Value * 1e6) / 1e6 + 0.0;
		}

		TSharedRef<FJsonValue> OpsVector(const FVector& V)
		{
			const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetNumberField(TEXT("x"), OpsRound6(V.X));
			Object->SetNumberField(TEXT("y"), OpsRound6(V.Y));
			Object->SetNumberField(TEXT("z"), OpsRound6(V.Z));
			return MakeShared<FJsonValueObject>(Object);
		}

		TSharedRef<FJsonValue> OpsRotator(const FRotator& R)
		{
			const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
			Object->SetNumberField(TEXT("pitch"), OpsRound6(R.Pitch));
			Object->SetNumberField(TEXT("yaw"), OpsRound6(R.Yaw));
			Object->SetNumberField(TEXT("roll"), OpsRound6(R.Roll));
			return MakeShared<FJsonValueObject>(Object);
		}
	}

	void RegisterOps()
	{
		FAgenCommandRegistry& Registry = FAgenCommandRegistry::Get();
		Registry.Register(TEXT("get_project_info"), &Ops::GetProjectInfo);
		Registry.Register(TEXT("read_console"), &Ops::ReadOutputLog);
		Registry.Register(TEXT("get_compile_errors"), &Ops::GetCompileErrors);
		Registry.Register(TEXT("get_level_hierarchy"), &Ops::GetLevelHierarchy);
		Registry.Register(TEXT("get_selection"), &Ops::GetSelection);
		Registry.Register(TEXT("find_assets"), &Ops::FindAssets);
		Registry.Register(TEXT("find_actors"), &Ops::FindActors);
		Registry.Register(TEXT("get_actor"), &Ops::GetActor);
		Registry.Register(TEXT("create_actor"), &Ops::CreateActor);
		Registry.Register(TEXT("modify_actor"), &Ops::ModifyActor);
		Registry.Register(TEXT("delete_actors"), &Ops::DeleteActors);
		Registry.Register(TEXT("manage_component"), &Ops::ManageComponent);
		Registry.Register(TEXT("set_component_properties"), &Ops::SetComponentProperties);
		Registry.Register(TEXT("manage_level"), &Ops::ManageLevel);
		Registry.Register(TEXT("manage_asset"), &Ops::ManageAsset);
		Registry.Register(TEXT("refresh_assets"), &Ops::RefreshAssets);
		Registry.Register(TEXT("execute_console_command"), &Ops::ExecuteConsoleCommand);
		Registry.Register(TEXT("playmode"), &Ops::PlayMode);
		Registry.Register(TEXT("set_selection"), &Ops::SetSelection);
		Registry.Register(TEXT("capture_screenshot"), &Ops::CaptureScreenshot);
		Registry.Register(TEXT("run_tests"), &Ops::RunTests);
		Registry.Register(TEXT("execute_code"), &Ops::ExecuteCode, ExecuteCodeBudgetMs);
		Registry.Register(TEXT("audit_level"), &Ops::AuditLevel);
		Registry.Register(TEXT("audit_assets"), &Ops::AuditAssets);
		Registry.Register(TEXT("apply_fixes"), &Ops::ApplyFixes, ApplyFixesBudgetMs);
		Registry.Register(TEXT("perf_start"), &Ops::PerfStart);
		Registry.Register(TEXT("perf_status"), &Ops::PerfStatus);
		Registry.Register(TEXT("perf_report"), &Ops::PerfReport);
		Registry.Register(TEXT("graph_build"), &Ops::GraphBuild);
		Registry.Register(TEXT("graph_status"), &Ops::GraphStatus);
		Registry.Register(TEXT("graph_query"), &Ops::GraphQuery);
		Registry.Register(TEXT("graph_systems"), &Ops::GraphSystems);
		Registry.Register(TEXT("graph_name_systems"), &Ops::GraphNameSystems);
	}

	UWorld* EditorWorld()
	{
		return GEditor != nullptr ? GEditor->GetEditorWorldContext().World() : nullptr;
	}

	UWorld* ReadWorld(FString& OutKind)
	{
		UWorld* Playing = GEditor != nullptr ? GEditor->PlayWorld.Get() : nullptr;
		OutKind = Playing != nullptr ? TEXT("pie") : TEXT("editor");
		return Playing != nullptr ? Playing : EditorWorld();
	}

	bool IsPlayingOrStarting()
	{
		return GEditor != nullptr && GEditor->IsPlaySessionInProgress();
	}

	FString NoLevelError()
	{
		return TEXT("no level is open in the editor - open or create one with agen_manage_level, then retry");
	}

	FString PlayingError(const FString& Tool)
	{
		return Tool + TEXT(" is not available while Play-In-Editor is running or starting - stop it first with agen_playmode {action:'stop'}");
	}

	UWorld* RequireEditWorld(const FString& Tool, FString& OutError)
	{
		UWorld* World = EditorWorld();
		if (IsPlayingOrStarting())
		{
			OutError = PlayingError(Tool);
			return nullptr;
		}
		if (World == nullptr)
		{
			OutError = NoLevelError();
		}
		return World;
	}

	FString LockedLevelError(const AActor& Actor)
	{
		if (!FLevelUtils::IsLevelLocked(const_cast<AActor*>(&Actor)))
		{
			return FString();
		}
		return FString::Printf(TEXT("'%s' is in a locked level ('%s') - unlock the level first"), *ActorName(Actor), *ActorLevelName(Actor));
	}

	FAgenEditScope::FAgenEditScope(const TCHAR* Label)
		: Transaction(MakeUnique<FScopedTransaction>(FText::FromString(Label)))
	{
		FChatUndo::Get().NoteToolTransaction();
	}

	FAgenEditScope::~FAgenEditScope()
	{
		if (!bLevelDirty && !bAssetDirty)
		{
			Transaction->Cancel();
		}
	}

	void FAgenEditScope::Touch(UObject* Object)
	{
		if (Object != nullptr && !Touched.Contains(Object))
		{
			Touched.Add(Object);
			Object->Modify();
			(Object->IsA<ULevel>() || Object->GetTypedOuter<ULevel>() != nullptr ? bLevelDirty : bAssetDirty) = true;
		}
	}

	void FAgenEditScope::Cancel()
	{
		Transaction->Cancel();
		bLevelDirty = bAssetDirty = false;
	}

	TSharedRef<FJsonValue> DirtyNote(bool bLevelDirty, bool bAssetsDirty)
	{
		FString Note = bLevelDirty ? TEXT("Level not saved - review (Ctrl+Z reverts), then save if wanted.") : TEXT("");
		if (bAssetsDirty)
		{
			Note += FString(Note.IsEmpty() ? TEXT("") : TEXT(" ")) + TEXT("Asset changes are not saved - the user must save them (File > Save All) to keep them.");
		}
		return JsonTextOrNull(Note);
	}

	void FAgenEditScope::Finish(FJsonObject& Data) const
	{
		Data.SetBoolField(TEXT("levelDirty"), bLevelDirty);
		Data.SetField(TEXT("note"), DirtyNote(bLevelDirty, bAssetDirty));
	}

	namespace
	{
		bool OpsReadTriple(const FJsonObject& Params, const TCHAR* Key, const TCHAR* const (&Names)[3], TOptional<double> (&Out)[3], bool& bOut, FString& OutError)
		{
			const TSharedPtr<FJsonValue> Value = Params.TryGetField(Key);
			if (!Value.IsValid() || Value->IsNull())
			{
				return true;
			}
			int32 Count = 0;
			const auto Take = [&](int32 Index, const TSharedPtr<FJsonValue>& Number)
			{
				if (Number.IsValid() && Number->Type == EJson::Number && FMath::IsFinite(Number->AsNumber()))
				{
					Out[Index] = Number->AsNumber();
					++Count;
					return true;
				}
				return false;
			};
			bool bValid = false;
			if (Value->Type == EJson::Array && Value->AsArray().Num() == 3)
			{
				bValid = Take(0, Value->AsArray()[0]) && Take(1, Value->AsArray()[1]) && Take(2, Value->AsArray()[2]);
			}
			else if (Value->Type == EJson::Object)
			{
				bValid = true;
				for (int32 Index = 0; Index < 3; ++Index)
				{
					const TSharedPtr<FJsonValue> Number = Value->AsObject()->TryGetField(Names[Index]);
					bValid &= !Number.IsValid() || Take(Index, Number);
				}
				bValid &= Count > 0;
			}
			if (!bValid)
			{
				OutError = FString::Printf(TEXT("%s must be [%s,%s,%s] or {%s,%s,%s} with finite numbers"), Key, Names[0], Names[1], Names[2], Names[0], Names[1], Names[2]);
			}
			bOut = bValid;
			return bValid;
		}
	}

	bool ReadTransformParams(const FJsonObject& Params, FTransformParams& Out, FString& OutError)
	{
		static const TCHAR* const Axes[3] = { TEXT("x"), TEXT("y"), TEXT("z") };
		static const TCHAR* const Angles[3] = { TEXT("pitch"), TEXT("yaw"), TEXT("roll") };
		return OpsReadTriple(Params, TEXT("location"), Axes, Out.Location, Out.bLocation, OutError)
			&& OpsReadTriple(Params, TEXT("rotation"), Angles, Out.Rotation, Out.bRotation, OutError)
			&& OpsReadTriple(Params, TEXT("scale"), Axes, Out.Scale, Out.bScale, OutError)
			&& ReadBoolParam(Params, TEXT("worldSpace"), false, Out.bWorldSpace, OutError);
	}

	void ApplyTransform(AActor& Actor, const FTransformParams& Transform, FAgenEditScope& Scope)
	{
		USceneComponent* Root = Actor.GetRootComponent();
		const bool bWorld = Transform.bWorldSpace;
		const FVector OldLocation = bWorld ? Actor.GetActorLocation() : Root->GetRelativeLocation();
		const FRotator OldRotation = bWorld ? Actor.GetActorRotation() : Root->GetRelativeRotation();
		const FVector OldScale = Root->GetRelativeScale3D();
		const FVector Location(Transform.Location[0].Get(OldLocation.X), Transform.Location[1].Get(OldLocation.Y), Transform.Location[2].Get(OldLocation.Z));
		const FRotator Rotation(Transform.Rotation[0].Get(OldRotation.Pitch), Transform.Rotation[1].Get(OldRotation.Yaw), Transform.Rotation[2].Get(OldRotation.Roll));
		const FVector Scale(Transform.Scale[0].Get(OldScale.X), Transform.Scale[1].Get(OldScale.Y), Transform.Scale[2].Get(OldScale.Z));
		const bool bMove = Transform.bLocation && Location != OldLocation;
		const bool bTurn = Transform.bRotation && Rotation != OldRotation;
		const bool bScale = Transform.bScale && Scale != OldScale;
		if (!bMove && !bTurn && !bScale)
		{
			return;
		}
		Scope.Touch(&Actor);
		Scope.Touch(Root);
		if (bMove)
		{
			bWorld ? (void)Actor.SetActorLocation(Location) : Actor.SetActorRelativeLocation(Location);
		}
		if (bTurn)
		{
			bWorld ? (void)Actor.SetActorRotation(Rotation) : Actor.SetActorRelativeRotation(Rotation);
		}
		if (bScale)
		{
			Actor.SetActorRelativeScale3D(Scale);
		}
		Actor.PostEditMove(true);
	}

	bool ReadStringParam(const FJsonObject& Params, const TCHAR* Key, FString& Out, FString& OutError)
	{
		Out.Reset();
		const TSharedPtr<FJsonValue> Value = Params.TryGetField(Key);
		if (!Value.IsValid() || Value->IsNull())
		{
			return true;
		}
		if (Value->Type != EJson::String)
		{
			OutError = FString(Key) + TEXT(" must be a string");
			return false;
		}
		Out = Value->AsString();
		return true;
	}

	bool ReadBoolParam(const FJsonObject& Params, const TCHAR* Key, bool bDefault, bool& bOut, FString& OutError)
	{
		bOut = bDefault;
		const TSharedPtr<FJsonValue> Value = Params.TryGetField(Key);
		if (!Value.IsValid() || Value->IsNull())
		{
			return true;
		}
		if (Value->Type != EJson::Boolean)
		{
			OutError = FString(Key) + TEXT(" must be true or false");
			return false;
		}
		bOut = Value->AsBool();
		return true;
	}

	bool ReadStringsParam(const FJsonObject& Params, const TCHAR* Key, TArray<FString>& Out, FString& OutError)
	{
		Out.Reset();
		const TSharedPtr<FJsonValue> Value = Params.TryGetField(Key);
		if (!Value.IsValid() || Value->IsNull())
		{
			return true;
		}
		bool bValid = Value->Type == EJson::Array;
		if (bValid)
		{
			for (const TSharedPtr<FJsonValue>& Element : Value->AsArray())
			{
				bValid &= Element.IsValid() && Element->Type == EJson::String;
				Out.Add(bValid ? Element->AsString() : FString());
			}
		}
		if (!bValid)
		{
			OutError = FString(Key) + TEXT(" must be an array of strings");
		}
		return bValid;
	}

	int32 ReadIntParam(const FJsonObject& Params, const TCHAR* Key, int32 Default, int32 Min, int32 Max)
	{
		const TSharedPtr<FJsonValue> Value = Params.TryGetField(Key);
		if (!Value.IsValid() || Value->Type != EJson::Number || !FMath::IsFinite(Value->AsNumber()) || FMath::TruncToDouble(Value->AsNumber()) < Min)
		{
			return Default;
		}
		return int32(FMath::Min(FMath::TruncToDouble(Value->AsNumber()), double(Max)));
	}

	TArray<TSharedPtr<FJsonValue>> JsonStrings(const TArray<FString>& Strings)
	{
		TArray<TSharedPtr<FJsonValue>> Values;
		for (const FString& String : Strings)
		{
			Values.Add(MakeShared<FJsonValueString>(String));
		}
		return Values;
	}

	TSharedRef<FJsonValue> JsonTextOrNull(const FString& Text)
	{
		if (Text.IsEmpty())
		{
			return MakeShared<FJsonValueNull>();
		}
		return MakeShared<FJsonValueString>(Text);
	}

	TSharedRef<FJsonObject> ActorIdentity(const AActor& Actor)
	{
		const TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
		Object->SetStringField(TEXT("id"), ActorId(Actor));
		Object->SetStringField(TEXT("name"), ActorName(Actor));
		Object->SetStringField(TEXT("path"), ActorPath(Actor));
		Object->SetStringField(TEXT("class"), Actor.GetClass()->GetName());
		return Object;
	}

	FString ActorLevelName(const AActor& Actor)
	{
		const ULevel* Level = Actor.GetLevel();
		return Level != nullptr ? FPackageName::GetShortName(UWorld::RemovePIEPrefix(Level->GetOutermost()->GetName())) : FString();
	}

	bool IsActorHidden(const AActor& Actor)
	{
		return Actor.IsHidden() || Actor.IsHiddenEd();
	}

	TSharedRef<FJsonObject> ActorSummary(const AActor& Actor)
	{
		const TSharedRef<FJsonObject> Object = ActorIdentity(Actor);
		Object->SetStringField(TEXT("classPath"), Actor.GetClass()->GetPathName());
		Object->SetStringField(TEXT("level"), ActorLevelName(Actor));
		Object->SetBoolField(TEXT("hidden"), IsActorHidden(Actor));
		TArray<FString> Tags;
		for (const FName& Tag : Actor.Tags)
		{
			Tags.Add(Tag.ToString());
		}
		Object->SetArrayField(TEXT("tags"), JsonStrings(Tags));
		const FName Folder = Actor.GetFolderPath();
		Object->SetStringField(TEXT("folder"), Folder.IsNone() ? FString() : Folder.ToString());
		const USceneComponent* Root = Actor.GetRootComponent();
		Object->SetField(TEXT("mobility"), JsonTextOrNull(Root != nullptr ? StaticEnum<EComponentMobility::Type>()->GetNameStringByValue(Root->Mobility) : FString()));
		const AActor* Parent = Actor.GetAttachParentActor();
		Object->SetField(TEXT("parent"), JsonTextOrNull(Parent != nullptr ? ActorId(*Parent) : FString()));
		TArray<AActor*> Children;
		Actor.GetAttachedActors(Children, true, false);
		Object->SetNumberField(TEXT("childCount"), Children.FilterByPredicate([](const AActor* Child) { return IsListedActor(Child); }).Num());

		const TSharedRef<FJsonValue> Null = MakeShared<FJsonValueNull>();
		Object->SetField(TEXT("location"), Root != nullptr ? OpsVector(Root->GetRelativeLocation()) : Null);
		Object->SetField(TEXT("rotation"), Root != nullptr ? OpsRotator(Root->GetRelativeRotation()) : Null);
		Object->SetField(TEXT("scale"), Root != nullptr ? OpsVector(Root->GetRelativeScale3D()) : Null);
		Object->SetField(TEXT("worldLocation"), Root != nullptr ? OpsVector(Actor.GetActorLocation()) : Null);
		Object->SetField(TEXT("worldRotation"), Root != nullptr ? OpsRotator(Actor.GetActorRotation()) : Null);
		Object->SetField(TEXT("worldScale"), Root != nullptr ? OpsVector(Actor.GetActorScale3D()) : Null);
		return Object;
	}
}
