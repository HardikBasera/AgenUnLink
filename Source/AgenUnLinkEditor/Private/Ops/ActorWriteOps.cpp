#include "Ops/OpsCommon.h"
#include "ActorEditorUtils.h"
#include "ActorFactories/ActorFactoryBasicShape.h"
#include "ActorFactories/ActorFactoryEmptyActor.h"
#include "AssetRegistry/AssetData.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Editor/UnrealEdEngine.h"
#include "Engine/Brush.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "LevelUtils.h"
#include "Ops/ObjectResolver.h"
#include "Ops/PropertyWriter.h"
#include "Subsystems/EditorActorSubsystem.h"
#include "UnrealEdGlobals.h"

namespace AgenUnLink::Ops
{
	namespace
	{
		FString ActorWriteMobilityName(EComponentMobility::Type Mobility)
		{
			return StaticEnum<EComponentMobility::Type>()->GetNameStringByValue(Mobility);
		}

		FString ActorWriteReason(const FText& Text)
		{
			FString Reason = Text.ToString().Replace(TEXT("\""), TEXT("'")).Replace(TEXT("\n"), TEXT(" ")).TrimStartAndEnd();
			Reason.RemoveFromEnd(TEXT("."));
			return Reason;
		}

		bool ActorWriteCheckName(const FString& Name, FString& OutError)
		{
			FText Reason;
			if (Name.Len() < NAME_SIZE && FActorEditorUtils::ValidateActorName(FText::FromString(Name), Reason))
			{
				return true;
			}
			OutError = TEXT("name must be 1 to 1023 characters after trimming and must not be 'None'");
			return false;
		}

		FString ActorWriteNoRoot(const AActor& Actor)
		{
			return FString::Printf(TEXT("'%s' has no root component, so it has no transform"), *ActorName(Actor));
		}

		/**
		 * Empty, or why Child cannot be attached to Parent. ChildMobility is what the child will have by then. The engine's
		 * own check has the last word, unless the child's mobility is still going to change.
		 */
		FString ActorWriteAttachProblem(const AActor& Child, const AActor& Parent, EComponentMobility::Type ChildMobility)
		{
			const USceneComponent* ParentRoot = Parent.GetDefaultAttachComponent();
			if (&Child == &Parent)
			{
				return TEXT("an actor cannot be attached to itself");
			}
			if (Child.GetRootComponent() == nullptr || ParentRoot == nullptr)
			{
				return FString::Printf(TEXT("'%s' has no root component"), *ActorName(ParentRoot == nullptr ? Parent : Child));
			}
			if (Parent.IsAttachedTo(&Child))
			{
				return FString::Printf(TEXT("'%s' is the parent of '%s'"), *ActorName(Child), *ActorName(Parent));
			}
			if (Child.GetLevel() != Parent.GetLevel())
			{
				return TEXT("the two actors are in different levels");
			}
			if (ChildMobility == EComponentMobility::Static && ParentRoot->Mobility != EComponentMobility::Static)
			{
				const FString Word = ActorWriteMobilityName(ParentRoot->Mobility);
				return FString::Printf(TEXT("a Static actor cannot be attached to a %s one - pass {mobility:'%s'} in the same call, or make the parent Static first"), *Word, *Word);
			}
			FText Reason;
			if (ChildMobility == Child.GetRootComponent()->Mobility && !GEditor->CanParentActors(&Parent, &Child, &Reason))
			{
				return Reason.IsEmpty() ? FString(TEXT("the editor does not allow this attachment")) : ActorWriteReason(Reason);
			}
			return FString();
		}

		void ActorWriteTouchTree(AActor& Actor, FAgenEditScope& Scope)
		{
			TArray<AActor*> Children;
			Actor.GetAttachedActors(Children, true, true);
			for (AActor* Child : Children)
			{
				Scope.Touch(Child);
				Scope.Touch(Child->GetRootComponent());
			}
		}

		/** The engine makes attached actors at least as mobile as their parent. */
		bool ActorWriteSetMobility(AActor& Actor, EComponentMobility::Type Mobility, FAgenEditScope& Scope, FString& OutError)
		{
			ActorWriteTouchTree(Actor, Scope);
			const TSharedRef<FJsonObject> Values = MakeShared<FJsonObject>();
			Values->SetStringField(TEXT("Mobility"), ActorWriteMobilityName(Mobility));
			FWriteReport Report;
			WriteProperties(Actor.GetRootComponent(), *Values, Scope, Report);
			OutError = Report.Failed.IsEmpty() ? FString() : Report.Failed[0].Value;
			return Report.Failed.IsEmpty();
		}

		bool ActorWriteAttach(AActor& Child, AActor& Parent, FAgenEditScope& Scope)
		{
			Scope.Touch(&Child);
			Scope.Touch(Child.GetRootComponent());
			Scope.Touch(Parent.GetRootComponent());
			if (!Child.AttachToActor(&Parent, FAttachmentTransformRules::KeepWorldTransform))
			{
				return false;
			}
			const AActor* Top = &Parent;
			while (Top->GetAttachParentActor() != nullptr)
			{
				Top = Top->GetAttachParentActor();
			}
			Child.SetFolderPath_Recursively(Top->GetFolderPath());
			return true;
		}

		TMap<AActor*, EComponentMobility::Type> ActorWriteTreeMobility(AActor& Actor)
		{
			AActor* Top = &Actor;
			while (Top->GetAttachParentActor() != nullptr)
			{
				Top = Top->GetAttachParentActor();
			}
			TArray<AActor*> Tree;
			Top->GetAttachedActors(Tree, true, true);
			Tree.Add(Top);
			TMap<AActor*, EComponentMobility::Type> Result;
			for (AActor* Member : Tree)
			{
				if (Member != &Actor && Member->GetRootComponent() != nullptr)
				{
					Result.Add(Member, Member->GetRootComponent()->Mobility);
				}
			}
			return Result;
		}
	}

	FAgenResult CreateActor(const FJsonObject& Params)
	{
		check(IsInGameThread());
		static const FString Tool = TEXT("agen_create_actor");
		FString Error, Name, Shape, ClassText, CopyFrom, ParentRef;
		FTransformParams Transform;
		if (!ReadStringParam(Params, TEXT("name"), Name, Error) || !ReadStringParam(Params, TEXT("shape"), Shape, Error) || !ReadStringParam(Params, TEXT("class"), ClassText, Error)
			|| !ReadStringParam(Params, TEXT("copyFrom"), CopyFrom, Error) || !ReadStringParam(Params, TEXT("parent"), ParentRef, Error) || !ReadTransformParams(Params, Transform, Error)
			|| (!Name.IsEmpty() && !ActorWriteCheckName(Name, Error)))
		{
			return Fail(Error);
		}
		static const TMap<FString, FSoftObjectPath> Shapes = {
			{ TEXT("cube"), UActorFactoryBasicShape::BasicCube }, { TEXT("sphere"), UActorFactoryBasicShape::BasicSphere }, { TEXT("cylinder"), UActorFactoryBasicShape::BasicCylinder },
			{ TEXT("cone"), UActorFactoryBasicShape::BasicCone }, { TEXT("plane"), UActorFactoryBasicShape::BasicPlane } };
		if (!Shape.IsEmpty() && !Shapes.Contains(Shape))
		{
			return Fail(TEXT("shape must be cube, sphere, cylinder, cone, or plane"));
		}
		UWorld* World = RequireEditWorld(Tool, Error);
		if (World == nullptr)
		{
			return Fail(Error);
		}
		if (FLevelUtils::IsLevelLocked(World->GetCurrentLevel()))
		{
			return Fail(FString::Printf(TEXT("the current level '%s' is locked - unlock it first"), *FPackageName::GetShortName(World->GetCurrentLevel()->GetOutermost()->GetName())));
		}

		UClass* Class = nullptr;
		AActor* Source = nullptr;
		if (!ClassText.IsEmpty())
		{
			Class = ResolveClass(ClassText, AActor::StaticClass(), Error);
			if (Class == nullptr || !CheckInstantiable(Class, Error))
			{
				return Fail(Error);
			}
			if (Class->HasAnyClassFlags(CLASS_NotPlaceable))
			{
				return Fail(FString::Printf(TEXT("'%s' cannot be placed in a level (its class is marked NotPlaceable)"), *Class->GetPathName()));
			}
		}
		else if (!CopyFrom.IsEmpty())
		{
			Source = ResolveActor(World, CopyFrom, Error);
			if (Source == nullptr)
			{
				return Fail(Error);
			}
			const bool bSettings = Source->IsA<AWorldSettings>();
			if (bSettings || FActorEditorUtils::IsABuilderBrush(Source))
			{
				return Fail(FString::Printf(TEXT("cannot copy '%s': it is %s"), *ActorName(*Source), bSettings ? TEXT("the level's WorldSettings actor") : TEXT("the builder brush")));
			}
			if (Transform.Any() && Source->GetRootComponent() == nullptr)
			{
				return Fail(ActorWriteNoRoot(*Source));
			}
		}
		AActor* Parent = nullptr;
		if (!ParentRef.IsEmpty())
		{
			Parent = ResolveActor(World, ParentRef, Error);
			if (Parent == nullptr)
			{
				return Fail(Error);
			}
			if (Parent->GetLevel() != World->GetCurrentLevel())
			{
				return Fail(FString::Printf(TEXT("cannot attach the new actor to '%s': the two actors are in different levels"), *ActorName(*Parent)));
			}
		}

		FAgenEditScope Scope(TEXT("AgenUnLink create actor"));
		UEditorActorSubsystem* Subsystem = GEditor->GetEditorSubsystem<UEditorActorSubsystem>();
		const FTransform Origin = FTransform::Identity;
		AActor* Actor = nullptr;
		FString Result;
		if (Class != nullptr && Class != AActor::StaticClass())
		{
			Actor = Subsystem->SpawnActorFromClass(Class, FVector::ZeroVector);
			Result = TEXT("created ") + Class->GetName();
		}
		else if (Source != nullptr)
		{
			Actor = Subsystem->DuplicateActor(Source, World);
			Result = TEXT("created copy");
		}
		else if (Class == nullptr && !Shape.IsEmpty())
		{
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Shapes[Shape].ToString());
			Actor = Mesh != nullptr ? GEditor->UseActorFactory(GEditor->FindActorFactoryByClass(UActorFactoryBasicShape::StaticClass()), FAssetData(Mesh), &Origin) : nullptr;
			Result = TEXT("created ") + Shape;
		}
		else
		{
			Actor = GEditor->UseActorFactory(GEditor->FindActorFactoryByClass(UActorFactoryEmptyActor::StaticClass()), FAssetData(AActor::StaticClass()), &Origin);
			if (Actor != nullptr && Actor->GetRootComponent() != nullptr)
			{
				// Static, so that actors of any mobility can be attached under it.
				Actor->GetRootComponent()->SetMobility(EComponentMobility::Static);
			}
			Result = TEXT("created empty");
		}
		if (Actor == nullptr)
		{
			Scope.Cancel();
			return Fail(Source != nullptr ? FString::Printf(TEXT("cannot copy '%s': the engine returned no actor"), *ActorName(*Source)) : FString(TEXT("could not create the actor: the engine returned none")));
		}
		Scope.LevelChanged();
		const auto Withdraw = [&](const FString& Message)
		{
			World->EditorDestroyActor(Actor, false);
			Scope.Cancel();
			return Fail(Message);
		};

		if (Transform.Any() && Actor->GetRootComponent() == nullptr)
		{
			return Withdraw(ActorWriteNoRoot(*Actor));
		}
		if (Parent != nullptr)
		{
			const USceneComponent* Root = Actor->GetRootComponent();
			const USceneComponent* ParentRoot = Parent->GetDefaultAttachComponent();
			if (Root != nullptr && ParentRoot != nullptr && Root->Mobility < ParentRoot->Mobility)
			{
				if (ActorWriteSetMobility(*Actor, ParentRoot->Mobility, Scope, Error))
				{
					Result += FString::Printf(TEXT(" (mobility raised to %s to match the parent)"), *ActorWriteMobilityName(ParentRoot->Mobility));
				}
			}
			FString Problem = ActorWriteAttachProblem(*Actor, *Parent, Root != nullptr ? Root->Mobility.GetValue() : EComponentMobility::Movable);
			if (Problem.IsEmpty() && !ActorWriteAttach(*Actor, *Parent, Scope))
			{
				Problem = TEXT("the engine refused the attachment");
			}
			if (!Problem.IsEmpty())
			{
				return Withdraw(FString::Printf(TEXT("cannot attach the new actor to '%s': %s"), *ActorName(*Parent), *Problem));
			}
		}
		if (!Name.IsEmpty())
		{
			FActorLabelUtilities::SetActorLabelUnique(Actor, Name);
		}
		if (Transform.Any())
		{
			ApplyTransform(*Actor, Transform, Scope);
		}
		GEditor->SelectNone(false, true, false);
		GEditor->SelectActor(Actor, true, true, true);

		const TSharedRef<FJsonObject> Data = ActorSummary(*Actor);
		Data->SetStringField(TEXT("result"), Result);
		Scope.Finish(*Data);
		return Ok(Data);
	}

	FAgenResult ModifyActor(const FJsonObject& Params)
	{
		check(IsInGameThread());
		static const FString Tool = TEXT("agen_modify_actor");
		const auto Given = [&Params](const TCHAR* Key) { const TSharedPtr<FJsonValue> Value = Params.TryGetField(Key); return Value.IsValid() && !Value->IsNull(); };
		FString Error, Target, Name, ParentRef, Folder, MobilityText;
		TArray<FString> TagTexts;
		bool bHidden = false;
		FTransformParams Transform;
		if (!ReadStringParam(Params, TEXT("target"), Target, Error) || !ReadStringParam(Params, TEXT("name"), Name, Error) || !ReadStringParam(Params, TEXT("parent"), ParentRef, Error)
			|| !ReadBoolParam(Params, TEXT("hidden"), false, bHidden, Error) || !ReadStringsParam(Params, TEXT("tags"), TagTexts, Error) || !ReadStringParam(Params, TEXT("folder"), Folder, Error)
			|| !ReadStringParam(Params, TEXT("mobility"), MobilityText, Error) || !ReadTransformParams(Params, Transform, Error))
		{
			return Fail(Error);
		}
		const bool bName = !Name.IsEmpty(), bParent = Given(TEXT("parent")), bHide = Given(TEXT("hidden")), bTags = Given(TEXT("tags")), bFolder = Given(TEXT("folder")), bMobility = !MobilityText.IsEmpty();
		if (!Target.IsEmpty() && !bName && !bParent && !bHide && !bTags && !bFolder && !bMobility && !Transform.Any())
		{
			return Fail(TEXT("nothing to change - pass at least one of name, parent, hidden, tags, folder, mobility, location, rotation, scale"));
		}
		if (bName && !ActorWriteCheckName(Name, Error))
		{
			return Fail(Error);
		}
		TArray<FName> Tags;
		for (const FString& Tag : TagTexts)
		{
			if (Tag.IsEmpty() || Tag.Len() >= NAME_SIZE)
			{
				return Fail(TEXT("each tag must be 1 to 1023 characters"));
			}
			Tags.AddUnique(*Tag);
		}
		while (Folder.RemoveFromStart(TEXT("/")) || Folder.RemoveFromEnd(TEXT("/")))
		{
		}
		if (Folder.Len() >= NAME_SIZE)
		{
			return Fail(TEXT("folder must be shorter than 1024 characters"));
		}
		EComponentMobility::Type Mobility = EComponentMobility::Static;
		if (bMobility)
		{
			const TOptional<EComponentMobility::Type> Word = MobilityText.Equals(TEXT("Static"), ESearchCase::IgnoreCase) ? EComponentMobility::Static
				: MobilityText.Equals(TEXT("Stationary"), ESearchCase::IgnoreCase) ? EComponentMobility::Stationary
				: MobilityText.Equals(TEXT("Movable"), ESearchCase::IgnoreCase) ? TOptional<EComponentMobility::Type>(EComponentMobility::Movable) : TOptional<EComponentMobility::Type>();
			if (!Word.IsSet())
			{
				return Fail(TEXT("mobility must be Static, Stationary, or Movable"));
			}
			Mobility = Word.GetValue();
		}

		UWorld* World = RequireEditWorld(Tool, Error);
		AActor* Actor = World != nullptr ? ResolveActor(World, Target, Error) : nullptr;
		if (Actor == nullptr)
		{
			return Fail(Error);
		}
		AActor* Parent = nullptr;
		if (!ParentRef.IsEmpty())
		{
			Parent = ResolveActor(World, ParentRef, Error);
			if (Parent == nullptr)
			{
				return Fail(Error);
			}
		}
		Error = LockedLevelError(*Actor);
		if (!Error.IsEmpty())
		{
			return Fail(Error);
		}
		const FString Label = ActorName(*Actor);
		USceneComponent* Root = Actor->GetRootComponent();
		if (Transform.Any() && Root == nullptr)
		{
			return Fail(ActorWriteNoRoot(*Actor));
		}
		if (bName && !Actor->IsActorLabelEditable())
		{
			return Fail(FString::Printf(TEXT("the label of '%s' cannot be changed"), *Label));
		}
		if (bMobility)
		{
			if (Root == nullptr)
			{
				return Fail(FString::Printf(TEXT("cannot set mobility of '%s': it has no root component"), *Label));
			}
			if (Root->Mobility != Mobility && FindWritableProperty(Root, TEXT("Mobility"), Error) == nullptr)
			{
				return Fail(FString::Printf(TEXT("cannot set mobility of '%s': %s"), *Label, *Error));
			}
			const AActor* Above = bParent ? Parent : Actor->GetAttachParentActor();
			const USceneComponent* AboveRoot = Above != nullptr ? Above->GetRootComponent() : nullptr;
			if (Mobility < Root->Mobility && AboveRoot != nullptr && Mobility < AboveRoot->Mobility)
			{
				return Fail(FString::Printf(TEXT("cannot set '%s' to %s: its attach parent '%s' is %s, and an actor cannot be less mobile than its parent - detach it with {parent:''} or change the parent first"),
					*Label, *ActorWriteMobilityName(Mobility), *ActorName(*Above), *ActorWriteMobilityName(AboveRoot->Mobility)));
			}
		}
		if (Parent != nullptr && Parent != Actor->GetAttachParentActor())
		{
			const FString Problem = ActorWriteAttachProblem(*Actor, *Parent, bMobility ? Mobility : Root != nullptr ? Root->Mobility.GetValue() : EComponentMobility::Movable);
			if (!Problem.IsEmpty())
			{
				return Fail(FString::Printf(TEXT("cannot attach '%s' to '%s': %s"), *Label, *ActorName(*Parent), *Problem));
			}
		}

		FAgenEditScope Scope(TEXT("AgenUnLink modify actor"));
		bool bAttached = true;
		int32 OthersChanged = 0;
		const auto SetMobility = [&]
		{
			const TMap<AActor*, EComponentMobility::Type> Before = ActorWriteTreeMobility(*Actor);
			ActorWriteSetMobility(*Actor, Mobility, Scope, Error);
			for (const TPair<AActor*, EComponentMobility::Type>& Member : Before)
			{
				OthersChanged += Member.Key->GetRootComponent()->Mobility != Member.Value ? 1 : 0;
			}
		};
		if (bMobility && Mobility > Root->Mobility)
		{
			SetMobility();
		}
		if (bParent && Parent != Actor->GetAttachParentActor())
		{
			if (Parent != nullptr)
			{
				bAttached = ActorWriteAttach(*Actor, *Parent, Scope);
			}
			else
			{
				Scope.Touch(Actor);
				Scope.Touch(Root);
				Scope.Touch(Actor->GetAttachParentActor()->GetRootComponent());
				Actor->DetachFromActor(FDetachmentTransformRules::KeepWorldTransform);
			}
		}
		if (bMobility && Mobility < Root->Mobility)
		{
			SetMobility();
		}
		if (bName && !Name.Equals(Label, ESearchCase::CaseSensitive))
		{
			Scope.Touch(Actor);
			FActorLabelUtilities::SetActorLabelUnique(Actor, Name);
		}
		if (bHide && (Actor->IsHidden() != bHidden || Actor->IsTemporarilyHiddenInEditor() != bHidden))
		{
			Scope.Touch(Actor);
			Scope.Touch(Root);
			Actor->SetActorHiddenInGame(bHidden);
			Actor->SetIsTemporarilyHiddenInEditor(bHidden);
		}
		if (bTags && Actor->Tags != Tags)
		{
			FProperty* Property = AActor::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(AActor, Tags));
			Scope.Touch(Actor);
			Actor->PreEditChange(Property);
			Actor->Tags = Tags;
			FPropertyChangedEvent Event(Property, EPropertyChangeType::ValueSet);
			Actor->PostEditChangeProperty(Event);
		}
		const FName FolderName = Folder.IsEmpty() ? NAME_None : FName(*Folder);
		if (bFolder && Actor->GetFolderPath() != FolderName)
		{
			Scope.Touch(Actor);
			ActorWriteTouchTree(*Actor, Scope);
			Actor->SetFolderPath_Recursively(FolderName);
		}
		if (Transform.Any())
		{
			ApplyTransform(*Actor, Transform, Scope);
		}

		TArray<FString> Applied;
		const TPair<const TCHAR*, bool> Keys[] = { { TEXT("name"), bName }, { TEXT("parent"), bParent && bAttached }, { TEXT("hidden"), bHide }, { TEXT("tags"), bTags }, { TEXT("folder"), bFolder },
			{ TEXT("mobility"), bMobility }, { TEXT("transform"), Transform.Any() } };
		for (const TPair<const TCHAR*, bool>& Key : Keys)
		{
			if (Key.Value)
			{
				Applied.Add(Key.Key);
			}
		}
		const TSharedRef<FJsonObject> Data = ActorSummary(*Actor);
		Data->SetStringField(TEXT("result"), TEXT("modified: ") + FString::Join(Applied, TEXT(", "))
			+ (OthersChanged > 0 ? FString::Printf(TEXT(" (mobility also changed on %d attached actors)"), OthersChanged) : FString()));
		Scope.Finish(*Data);
		return Ok(Data);
	}

	FAgenResult DeleteActors(const FJsonObject& Params)
	{
		check(IsInGameThread());
		static const FString Tool = TEXT("agen_delete_actors");
		FString Error;
		TArray<FString> Targets;
		if (!ReadStringsParam(Params, TEXT("targets"), Targets, Error))
		{
			return Fail(Error);
		}
		if (Targets.IsEmpty())
		{
			return Fail(Tool + TEXT(" requires targets: [ref, ...]"));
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
			TWeakObjectPtr<AActor> Alive;
			FString Error, Id, Path, Label;
			int32 Children = 0;
		};
		TArray<FItem> Items;
		TArray<AActor*> Doomed;
		for (const FString& Ref : Targets)
		{
			FItem& Item = Items.AddDefaulted_GetRef();
			AActor* Actor = ResolveActor(World, Ref, Item.Error);
			if (Actor == nullptr)
			{
				continue;
			}
			if (Items.ContainsByPredicate([Actor](const FItem& Other) { return Other.Actor == Actor; }))
			{
				Item.Error = TEXT("duplicate of an earlier target");
				continue;
			}
			Item.Actor = Actor;
			Item.Alive = Actor;
			Item.Id = ActorId(*Actor);
			Item.Path = ActorPath(*Actor);
			Item.Label = ActorName(*Actor);
			TArray<AActor*> Children;
			Actor->GetAttachedActors(Children, true, false);
			Item.Children = Children.Num();

			const ABrush* Brush = Cast<ABrush>(Actor);
			FText Reason;
			FString Problem;
			if (Actor->IsA<AWorldSettings>())
			{
				Problem = TEXT("it is the level's WorldSettings actor");
			}
			else if (Brush != nullptr && !Brush->IsVolumeBrush())
			{
				Problem = TEXT("it is a BSP brush - delete it in the level viewport");
			}
			else if (Actor->IsChildActor() && Actor->GetParentActor() != nullptr)
			{
				Problem = FString::Printf(TEXT("it is a child actor owned by '%s' - remove the ChildActorComponent on that actor instead"), *ActorName(*Actor->GetParentActor()));
			}
			else if (!GUnrealEd->CanDeleteActor(Actor, &Reason))
			{
				Problem = Reason.IsEmpty() ? FString(TEXT("the engine refused to delete it")) : ActorWriteReason(Reason);
			}
			Item.Error = LockedLevelError(*Actor);
			if (Item.Error.IsEmpty() && !Problem.IsEmpty())
			{
				Item.Error = FString::Printf(TEXT("cannot delete '%s': %s"), *Item.Label, *Problem);
			}
			if (Item.Error.IsEmpty())
			{
				Doomed.Add(Actor);
			}
		}

		FAgenEditScope Scope(TEXT("AgenUnLink delete actors"));
		if (!Doomed.IsEmpty())
		{
			for (AActor* Actor : Doomed)
			{
				Scope.Touch(Actor);
			}
			GEditor->GetEditorSubsystem<UEditorActorSubsystem>()->DestroyActors(Doomed);
		}
		TArray<TSharedPtr<FJsonValue>> Results;
		for (int32 Index = 0; Index < Items.Num(); ++Index)
		{
			FItem& Item = Items[Index];
			if (Item.Error.IsEmpty() && Item.Alive.IsValid())
			{
				Item.Error = FString::Printf(TEXT("cannot delete '%s': the engine refused to delete it"), *Item.Label);
			}
			const TSharedRef<FJsonObject> Result = MakeShared<FJsonObject>();
			Result->SetStringField(TEXT("target"), Targets[Index]);
			Result->SetBoolField(TEXT("ok"), Item.Error.IsEmpty());
			if (Item.Error.IsEmpty())
			{
				Result->SetStringField(TEXT("id"), Item.Id);
				Result->SetStringField(TEXT("path"), Item.Path);
				Result->SetNumberField(TEXT("detachedChildren"), Item.Children);
			}
			else
			{
				Result->SetStringField(TEXT("error"), Item.Error);
			}
			Results.Add(MakeShared<FJsonValueObject>(Result));
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetNumberField(TEXT("count"), Results.Num());
		Data->SetArrayField(TEXT("results"), MoveTemp(Results));
		Scope.Finish(*Data);
		return Ok(Data);
	}
}
