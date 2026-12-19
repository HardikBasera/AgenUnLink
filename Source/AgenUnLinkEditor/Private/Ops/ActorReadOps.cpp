#include "Ops/OpsCommon.h"
#include "Components/ActorComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Ops/ObjectResolver.h"
#include "Ops/PropertyReader.h"

namespace AgenUnLink::Ops
{
	namespace
	{
		constexpr int32 ActorReadMaxNodes = 2000;
		constexpr int32 ActorReadReplyChars = 32000;

		TArray<TSharedPtr<FJsonValue>> ActorReadComponentClasses(const AActor& Actor)
		{
			TArray<FString> Names;
			for (const UActorComponent* Component : OrderedComponents(Actor))
			{
				Names.Add(Component->GetClass()->GetName());
			}
			return JsonStrings(Names);
		}

		struct FHierarchyBuilder
		{
			TMap<const AActor*, TArray<const AActor*>> Children;
			int32 Nodes = 0;
			bool bTruncated = false;

			TArray<TSharedPtr<FJsonValue>> Build(const TArray<const AActor*>& Actors, int32 DepthLeft)
			{
				TArray<TSharedPtr<FJsonValue>> Result;
				for (const AActor* Actor : Actors)
				{
					if (Nodes >= ActorReadMaxNodes)
					{
						bTruncated = true;
						break;
					}
					++Nodes;
					const TArray<const AActor*>* Own = Children.Find(Actor);
					const TSharedRef<FJsonObject> Node = ActorIdentity(*Actor);
					Node->SetBoolField(TEXT("hidden"), IsActorHidden(*Actor));
					Node->SetNumberField(TEXT("childCount"), Own != nullptr ? Own->Num() : 0);
					Node->SetArrayField(TEXT("components"), ActorReadComponentClasses(*Actor));
					Node->SetArrayField(TEXT("children"), Own != nullptr && DepthLeft > 1 ? Build(*Own, DepthLeft - 1) : TArray<TSharedPtr<FJsonValue>>());
					Result.Add(MakeShared<FJsonValueObject>(Node));
				}
				return Result;
			}
		};
	}

	FAgenResult GetLevelHierarchy(const FJsonObject& Params)
	{
		check(IsInGameThread());
		const int32 MaxDepth = ReadIntParam(Params, TEXT("maxDepth"), 3, 1, 8);
		FString Kind;
		const UWorld* World = ReadWorld(Kind);
		if (World == nullptr)
		{
			return Fail(NoLevelError());
		}
		FHierarchyBuilder Builder;
		TArray<const AActor*> Roots;
		for (const AActor* Actor : ListedActors(World))
		{
			const AActor* Parent = Actor->GetAttachParentActor();
			if (IsListedActor(Parent))
			{
				Builder.Children.FindOrAdd(Parent).Add(Actor);
			}
			else
			{
				Roots.Add(Actor);
			}
		}
		const FString Package = UWorld::RemovePIEPrefix(World->GetOutermost()->GetName());
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("world"), Kind);
		Data->SetStringField(TEXT("level"), FPackageName::GetShortName(Package));
		Data->SetField(TEXT("levelPath"), JsonTextOrNull(FPackageName::IsTempPackage(Package) ? FString() : Package));
		Data->SetNumberField(TEXT("rootCount"), Roots.Num());
		Data->SetArrayField(TEXT("roots"), Builder.Build(Roots, MaxDepth));
		Data->SetBoolField(TEXT("truncated"), Builder.bTruncated);
		return Ok(Data);
	}

	FAgenResult FindActors(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error, Name, Path, ClassText, ComponentText, Tag;
		if (!ReadStringParam(Params, TEXT("name"), Name, Error) || !ReadStringParam(Params, TEXT("path"), Path, Error) || !ReadStringParam(Params, TEXT("class"), ClassText, Error)
			|| !ReadStringParam(Params, TEXT("component"), ComponentText, Error) || !ReadStringParam(Params, TEXT("tag"), Tag, Error))
		{
			return Fail(Error);
		}
		const int32 Max = ReadIntParam(Params, TEXT("max"), 100, 1, 500);
		FString Kind;
		const UWorld* World = ReadWorld(Kind);
		if (World == nullptr)
		{
			return Fail(NoLevelError());
		}
		const UClass* Class = ClassText.IsEmpty() ? nullptr : ResolveClass(ClassText, AActor::StaticClass(), Error);
		const UClass* ComponentClass = ComponentText.IsEmpty() || !Error.IsEmpty() ? nullptr : ResolveClass(ComponentText, UActorComponent::StaticClass(), Error);
		if (!Error.IsEmpty())
		{
			return Fail(Error);
		}

		int32 Total = 0;
		TArray<TSharedPtr<FJsonValue>> Matches;
		for (const AActor* Actor : ListedActors(World))
		{
			if ((!Name.IsEmpty() && !ActorName(*Actor).Contains(Name, ESearchCase::IgnoreCase))
				|| (!Path.IsEmpty() && !ActorPath(*Actor).Equals(Path, ESearchCase::CaseSensitive))
				|| (Class != nullptr && !Actor->IsA(Class))
				|| (!Tag.IsEmpty() && (Tag.Len() >= NAME_SIZE || !Actor->ActorHasTag(*Tag)))
				|| (ComponentClass != nullptr && !OrderedComponents(*Actor).ContainsByPredicate([ComponentClass](const UActorComponent* Component) { return Component->IsA(ComponentClass); })))
			{
				continue;
			}
			++Total;
			if (Matches.Num() < Max)
			{
				const TSharedRef<FJsonObject> Match = ActorIdentity(*Actor);
				Match->SetBoolField(TEXT("hidden"), IsActorHidden(*Actor));
				TArray<FString> Tags;
				for (const FName& Own : Actor->Tags)
				{
					Tags.Add(Own.ToString());
				}
				Match->SetArrayField(TEXT("tags"), JsonStrings(Tags));
				Match->SetArrayField(TEXT("components"), ActorReadComponentClasses(*Actor));
				Matches.Add(MakeShared<FJsonValueObject>(Match));
			}
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("world"), Kind);
		Data->SetNumberField(TEXT("total"), Total);
		Data->SetBoolField(TEXT("truncated"), Total > Matches.Num());
		Data->SetArrayField(TEXT("matches"), MoveTemp(Matches));
		return Ok(Data);
	}

	FAgenResult GetActor(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error, Target, ComponentType;
		bool bProperties = true;
		if (!ReadStringParam(Params, TEXT("target"), Target, Error) || !ReadBoolParam(Params, TEXT("includeProperties"), true, bProperties, Error)
			|| !ReadStringParam(Params, TEXT("componentType"), ComponentType, Error))
		{
			return Fail(Error);
		}
		const int32 MaxDepth = ReadIntParam(Params, TEXT("maxDepth"), 2, 1, 6);
		const int32 Index = ReadIntParam(Params, TEXT("componentIndex"), 0, 0, MAX_int32);
		FString Kind;
		UWorld* World = ReadWorld(Kind);
		if (World == nullptr)
		{
			return Fail(NoLevelError());
		}
		const AActor* Actor = ResolveActor(World, Target, Error);
		if (Actor == nullptr)
		{
			return Fail(Error);
		}
		const bool bOnlyActor = ComponentType.Equals(TEXT("Actor"), ESearchCase::IgnoreCase);
		const UActorComponent* Only = nullptr;
		if (bProperties && !ComponentType.IsEmpty() && !bOnlyActor)
		{
			Only = ResolveComponent(*Actor, ComponentType, Index, TEXT("agen_get_actor"), Error);
			if (Only == nullptr)
			{
				return Fail(Error);
			}
		}

		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("world"), Kind);
		Data->Values.Append(ActorSummary(*Actor)->Values);
		int32 Used = 0;
		bool bTruncated = false;
		const auto Read = [&](const UObject* Object)
		{
			if (Used > ActorReadReplyChars)
			{
				bTruncated = true;
				const TSharedRef<FJsonObject> Marker = MakeShared<FJsonObject>();
				Marker->SetBoolField(TEXT("__truncated"), true);
				return Marker;
			}
			int32 Chars = 0;
			const TSharedRef<FJsonObject> Properties = ReadProperties(Object, MaxDepth, &Chars);
			Used += Chars;
			return Properties;
		};
		if (bProperties && (ComponentType.IsEmpty() || bOnlyActor))
		{
			Data->SetObjectField(TEXT("properties"), Read(Actor));
		}
		TArray<TSharedPtr<FJsonValue>> Components;
		for (const UActorComponent* Component : OrderedComponents(*Actor))
		{
			const TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
			Item->SetStringField(TEXT("name"), Component->GetName());
			Item->SetStringField(TEXT("class"), Component->GetClass()->GetName());
			Item->SetStringField(TEXT("classPath"), Component->GetClass()->GetPathName());
			if (bProperties && (ComponentType.IsEmpty() || Component == Only))
			{
				Item->SetObjectField(TEXT("properties"), Read(Component));
			}
			Components.Add(MakeShared<FJsonValueObject>(Item));
		}
		Data->SetNumberField(TEXT("componentCount"), Components.Num());
		Data->SetArrayField(TEXT("components"), MoveTemp(Components));
		Data->SetBoolField(TEXT("truncated"), bTruncated);
		return Ok(Data);
	}
}
