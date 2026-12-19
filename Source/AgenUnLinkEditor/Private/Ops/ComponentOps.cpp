#include "Ops/OpsCommon.h"
#include "Components/ActorComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Kismet2/ComponentEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Ops/ObjectResolver.h"
#include "Ops/PropertyReader.h"
#include "SubobjectData.h"
#include "SubobjectDataHandle.h"
#include "SubobjectDataSubsystem.h"

namespace AgenUnLink::Ops
{
	FAgenResult ManageComponent(const FJsonObject& Params)
	{
		check(IsInGameThread());
		static const FString Tool = TEXT("agen_manage_component");
		FString Error, Action, Target, ComponentType;
		if (!ReadStringParam(Params, TEXT("action"), Action, Error) || !ReadStringParam(Params, TEXT("target"), Target, Error) || !ReadStringParam(Params, TEXT("componentType"), ComponentType, Error))
		{
			return Fail(Error);
		}
		const bool bAdd = Action == TEXT("add");
		if (!bAdd && Action != TEXT("remove"))
		{
			return Fail(Tool + TEXT(" action must be add or remove"));
		}
		if (ComponentType.IsEmpty())
		{
			return Fail(Tool + TEXT(" requires componentType"));
		}
		if (ComponentType.Equals(TEXT("Actor"), ESearchCase::IgnoreCase))
		{
			return Fail(TEXT("'Actor' is not a component; use agen_modify_actor or agen_set_component_properties"));
		}
		const int32 Index = ReadIntParam(Params, TEXT("index"), 0, 0, MAX_int32);
		UWorld* World = RequireEditWorld(Tool, Error);
		AActor* Actor = World != nullptr ? ResolveActor(World, Target, Error) : nullptr;
		if (Actor == nullptr)
		{
			return Fail(Error);
		}
		const FString Label = ActorName(*Actor);
		Error = LockedLevelError(*Actor);
		if (!Error.IsEmpty())
		{
			return Fail(Error);
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("action"), Action);
		Data->SetStringField(TEXT("id"), ActorId(*Actor));

		if (bAdd)
		{
			UClass* Class = ResolveClass(ComponentType, UActorComponent::StaticClass(), Error);
			if (Class == nullptr || !CheckInstantiable(Class, Error))
			{
				return Fail(Error);
			}
			if (!FKismetEditorUtilities::IsClassABlueprintSpawnableComponent(Class))
			{
				return Fail(FString::Printf(TEXT("'%s' cannot be added to an actor in the editor (its class is not marked BlueprintSpawnableComponent)"), *Class->GetPathName()));
			}
			FAgenEditScope Scope(TEXT("AgenUnLink add component"));
			Scope.Touch(Actor);
			USubobjectDataSubsystem* Subobjects = USubobjectDataSubsystem::Get();
			TArray<FSubobjectDataHandle> Handles;
			Subobjects->GatherSubobjectData(Actor, Handles);
			FText Reason;
			const UActorComponent* Component = nullptr;
			if (!Handles.IsEmpty())
			{
				FAddNewSubobjectParams Add;
				Add.ParentHandle = Handles[0];
				Add.NewClass = Class;
				const FSubobjectDataHandle Handle = Subobjects->AddNewSubobject(Add, Reason);
				Component = Handle.IsValid() ? Handle.GetData()->FindComponentInstanceInActor(Actor) : nullptr;
			}
			if (Component == nullptr)
			{
				Scope.Cancel();
				FString Why = Reason.ToString().Replace(TEXT("\""), TEXT("'")).TrimStartAndEnd();
				Why.RemoveFromEnd(TEXT("."));
				return Fail(FString::Printf(TEXT("could not add %s to '%s'%s"), *Class->GetName(), *Label, Why.IsEmpty() ? TEXT(" (the engine gave no reason)") : *(TEXT(": ") + Why)));
			}
			Data->SetStringField(TEXT("component"), Component->GetName());
			Data->SetStringField(TEXT("class"), Component->GetClass()->GetName());
			Data->SetObjectField(TEXT("properties"), ReadProperties(Component, 2));
			Scope.Finish(*Data);
			return Ok(Data);
		}

		UActorComponent* Component = ResolveComponent(*Actor, ComponentType, Index, Tool, Error);
		if (Component == nullptr)
		{
			return Fail(Error);
		}
		const FString Name = Component->GetName(), Class = Component->GetClass()->GetName();
		if (Component == Actor->GetRootComponent())
		{
			return Fail(FString::Printf(TEXT("'%s' is the root component of '%s' and cannot be removed"), *Name, *Label));
		}
		if (!FComponentEditorUtils::CanDeleteComponent(Component))
		{
			return Fail(FString::Printf(TEXT("'%s' comes from the class of '%s', not from this actor, and cannot be removed here - edit the Blueprint or class instead"), *Name, *Label));
		}
		FAgenEditScope Scope(TEXT("AgenUnLink remove component"));
		Scope.Touch(Actor);
		UActorComponent* Next = nullptr;
		if (FComponentEditorUtils::DeleteComponents({ Component }, Next) == 0)
		{
			Scope.Cancel();
			return Fail(FString::Printf(TEXT("could not remove '%s' from '%s' (the engine refused it)"), *Name, *Label));
		}
		Data->SetStringField(TEXT("component"), Name);
		Data->SetStringField(TEXT("class"), Class);
		Data->SetBoolField(TEXT("ok"), true);
		Scope.Finish(*Data);
		return Ok(Data);
	}
}
