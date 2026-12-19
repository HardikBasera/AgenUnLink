#pragma once

#include "CoreMinimal.h"

class AActor;
class UActorComponent;
class UWorld;

/** Turns the strings a caller names things with into actors, components, classes and assets. Conventions, sections 3 to 6. Game thread. */
namespace AgenUnLink
{
	/** The internal name inside the persistent level, the full object path elsewhere. */
	AGENUNLINKEDITOR_API FString ActorId(const AActor& Actor);
	/** The label. */
	AGENUNLINKEDITOR_API FString ActorName(const AActor& Actor);
	/** The labels from the attachment root down to the actor, joined with a slash. */
	AGENUNLINKEDITOR_API FString ActorPath(const AActor& Actor);

	/** Whether the Outliner shows the actor. */
	AGENUNLINKEDITOR_API bool IsListedActor(const AActor* Actor);
	AGENUNLINKEDITOR_API TArray<AActor*> ListedActors(const UWorld* World);

	/** An actor by id, label path or unique label. Null, with OutError set, when there is none or more than one. */
	AGENUNLINKEDITOR_API AActor* ResolveActor(UWorld* World, const FString& Ref, FString& OutError);

	/** A class by path, Blueprint path or short name. Base (may be null) is the class it has to derive from. Loads Blueprints. */
	AGENUNLINKEDITOR_API UClass* ResolveClass(const FString& Text, const UClass* Base, FString& OutError);
	/** False, with OutError set, for a class that cannot be instantiated. */
	AGENUNLINKEDITOR_API bool CheckInstantiable(const UClass* Class, FString& OutError);

	/** The components a caller can name: the root first, then by name. Visualization components are left out. */
	AGENUNLINKEDITOR_API TArray<UActorComponent*> OrderedComponents(const AActor& Actor);
	/** A component by its name, or the Index-th of a class. Tool is for the error text. */
	AGENUNLINKEDITOR_API UActorComponent* ResolveComponent(const AActor& Actor, const FString& TypeText, int32 Index, const FString& Tool, FString& OutError);

	/** Whether a package belongs to the project (its content, its modules or its plugins) and not to the engine. */
	AGENUNLINKEDITOR_API bool IsProjectPath(const FString& PackagePath);
	/** Splits an asset string into /Game/Folder/Asset and /Game/Folder/Asset.Asset. False when it is not one. */
	AGENUNLINKEDITOR_API bool NormalizeAssetPath(const FString& Text, FString& OutPackage, FString& OutObjectPath);
	AGENUNLINKEDITOR_API FString InvalidAssetPathError(const FString& Text);
	/** Loads the asset. Null, with OutError set, when the string is malformed or nothing is there. */
	AGENUNLINKEDITOR_API UObject* ResolveAsset(const FString& Text, FString& OutError);
}
