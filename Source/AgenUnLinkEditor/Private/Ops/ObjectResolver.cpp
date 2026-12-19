#include "Ops/ObjectResolver.h"
#include "ActorEditorUtils.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Blueprint/BlueprintSupport.h"
#include "Components/ActorComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectIterator.h"

namespace AgenUnLink
{
	namespace
	{
		FString ResolverList(const TArray<FString>& Items, int32 Max)
		{
			return FString::Join(TArray<FString>(Items.GetData(), FMath::Min(Items.Num(), Max)), TEXT(", ")) + (Items.Num() > Max ? TEXT(", ...") : TEXT(""));
		}

		FString ResolverScanning()
		{
			const IAssetRegistry* Registry = IAssetRegistry::Get();
			return Registry != nullptr && Registry->IsLoadingAssets() ? TEXT(" The asset registry is still scanning - retry shortly.") : TEXT("");
		}

		bool ResolverIsUsable(const UClass* Class, const UClass* Base)
		{
			const FString Name = Class->GetName();
			return !Class->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists) && !Name.StartsWith(TEXT("SKEL_")) && !Name.StartsWith(TEXT("REINST_"))
				&& (Base == nullptr || Class->IsChildOf(Base));
		}

		/** Loaded classes of that short name, and Blueprints of that name that have to be loaded first. */
		TArray<UClass*> ResolverByShortName(const FString& Name, const UClass* Base)
		{
			TArray<UClass*> Found;
			for (TObjectIterator<UClass> It; It; ++It)
			{
				const FString ClassName = It->GetName();
				if ((ClassName.Equals(Name, ESearchCase::IgnoreCase) || ClassName.Equals(Name + TEXT("_C"), ESearchCase::IgnoreCase)) && ResolverIsUsable(*It, Base))
				{
					Found.Add(*It);
				}
			}
			if (IAssetRegistry* Registry = IAssetRegistry::Get())
			{
				FString AssetName = Name;
				AssetName.RemoveFromEnd(TEXT("_C"));
				FARFilter Filter;
				Filter.ClassPaths.Add(UBlueprint::StaticClass()->GetClassPathName());
				Filter.bRecursiveClasses = true;
				TArray<FAssetData> Assets;
				Registry->GetAssets(Filter, Assets);
				for (const FAssetData& Asset : Assets)
				{
					FString ClassPath;
					if (Asset.AssetName.ToString().Equals(AssetName, ESearchCase::IgnoreCase) && Asset.GetTagValue(FBlueprintTags::GeneratedClassPath, ClassPath))
					{
						UClass* Class = LoadObject<UClass>(nullptr, *FPackageName::ExportTextPathToObjectPath(ClassPath));
						if (Class != nullptr && ResolverIsUsable(Class, Base))
						{
							Found.AddUnique(Class);
						}
					}
				}
			}
			return Found;
		}
	}

	FString ActorId(const AActor& Actor)
	{
		const UWorld* World = Actor.GetWorld();
		return World != nullptr && Actor.GetLevel() == World->PersistentLevel ? Actor.GetName() : Actor.GetPathName();
	}

	FString ActorName(const AActor& Actor)
	{
		return Actor.GetActorNameOrLabel();
	}

	FString ActorPath(const AActor& Actor)
	{
		FString Path = ActorName(Actor);
		for (const AActor* Parent = Actor.GetAttachParentActor(); Parent != nullptr; Parent = Parent->GetAttachParentActor())
		{
			Path = ActorName(*Parent) + TEXT("/") + Path;
		}
		return Path;
	}

	bool IsListedActor(const AActor* Actor)
	{
		return IsValid(Actor) && Actor->IsListedInSceneOutliner() && FActorEditorUtils::IsActorDisplayable(Actor);
	}

	TArray<AActor*> ListedActors(const UWorld* World)
	{
		TArray<AActor*> Result;
		for (const ULevel* Level : World->GetLevels())
		{
			if (Level != nullptr)
			{
				for (AActor* Actor : Level->Actors)
				{
					if (IsListedActor(Actor))
					{
						Result.Add(Actor);
					}
				}
			}
		}
		return Result;
	}

	AActor* ResolveActor(UWorld* World, const FString& Ref, FString& OutError)
	{
		const TCHAR* Where = World->WorldType == EWorldType::PIE ? TEXT("the Play-In-Editor world") : TEXT("any loaded level");
		if (Ref.IsEmpty())
		{
			OutError = TEXT("missing target (pass an id, a label path 'Parent/Child', or a label)");
			return nullptr;
		}
		if (Ref.StartsWith(TEXT("/")))
		{
			AActor* Actor = FindObject<AActor>(nullptr, *Ref);
			if (IsValid(Actor) && Actor->GetWorld() == World)
			{
				return Actor;
			}
			OutError = FString::Printf(TEXT("no actor with id '%s' in %s (it may have been deleted or its level unloaded - call agen_find_actors again)"), *Ref, Where);
			return nullptr;
		}

		TArray<AActor*> Matches;
		const bool bPath = Ref.Contains(TEXT("/"));
		if (!bPath)
		{
			const FName Name = Ref.Len() < NAME_SIZE ? FName(*Ref, FNAME_Find) : NAME_None;
			if (!Name.IsNone())
			{
				AActor* Persistent = FindObjectFast<AActor>(World->PersistentLevel, Name);
				if (IsValid(Persistent))
				{
					return Persistent;
				}
				for (ULevel* Level : World->GetLevels())
				{
					AActor* Actor = Level != nullptr && Level != World->PersistentLevel ? FindObjectFast<AActor>(Level, Name) : nullptr;
					if (IsValid(Actor))
					{
						Matches.Add(Actor);
					}
				}
			}
		}
		if (Matches.IsEmpty())
		{
			for (AActor* Actor : ListedActors(World))
			{
				if ((bPath ? ActorPath(*Actor) : ActorName(*Actor)).Equals(Ref, ESearchCase::CaseSensitive))
				{
					Matches.Add(Actor);
				}
			}
		}
		if (Matches.Num() == 1)
		{
			return Matches[0];
		}
		if (Matches.IsEmpty())
		{
			OutError = FString::Printf(TEXT("no actor %s '%s' in %s"), bPath ? TEXT("at path") : TEXT("named"), *Ref, Where);
			return nullptr;
		}
		TArray<FString> Candidates;
		for (const AActor* Actor : Matches)
		{
			Candidates.Add(FString::Printf(TEXT("%s (%s)"), *ActorId(*Actor), *ActorPath(*Actor)));
		}
		OutError = FString::Printf(TEXT("'%s' is ambiguous (%d matches: %s). Use an id."), *Ref, Matches.Num(), *ResolverList(Candidates, 5));
		return nullptr;
	}

	UClass* ResolveClass(const FString& Text, const UClass* Base, FString& OutError)
	{
		const FString S = FPackageName::ExportTextPathToObjectPath(Text);
		const FString Unknown = FString::Printf(TEXT("unknown class '%s'. Use '/Script/Module.Class', a Blueprint asset path, or a class name."), *Text);
		UClass* Class = nullptr;
		if (S.StartsWith(TEXT("/Script/")))
		{
			Class = FindObject<UClass>(nullptr, *S);
		}
		else if (S.StartsWith(TEXT("/")))
		{
			FString Package = S, Object;
			if (!S.Split(TEXT("."), &Package, &Object))
			{
				if (Package.EndsWith(TEXT("_C")) && !FPackageName::DoesPackageExist(Package))
				{
					Package.LeftChopInline(2);
				}
				Object = FPackageName::GetShortName(Package);
			}
			if (FPackageName::IsValidLongPackageName(Package, true) && (FPackageName::DoesPackageExist(Package) || FindPackage(nullptr, *Package) != nullptr))
			{
				UObject* Asset = LoadObject<UObject>(nullptr, *(Package + TEXT(".") + Object), nullptr, LOAD_NoWarn | LOAD_Quiet);
				Class = Cast<UClass>(Asset);
				if (const UBlueprint* Blueprint = Cast<UBlueprint>(Asset))
				{
					Class = Blueprint->GeneratedClass;
					if (Class == nullptr)
					{
						OutError = FString::Printf(TEXT("Blueprint '%s' has no generated class - compile it first"), *Package);
						return nullptr;
					}
				}
				else if (Asset == nullptr && !Object.EndsWith(TEXT("_C")))
				{
					Class = LoadObject<UClass>(nullptr, *(Package + TEXT(".") + Object + TEXT("_C")), nullptr, LOAD_NoWarn | LOAD_Quiet);
				}
				else if (Asset != nullptr && Class == nullptr)
				{
					OutError = FString::Printf(TEXT("'%s' is not a Blueprint class (it is a %s asset)"), *Text, *Asset->GetClass()->GetName());
					return nullptr;
				}
			}
		}
		else if (!S.IsEmpty())
		{
			TArray<UClass*> Found = ResolverByShortName(S, Base);
			if (Found.IsEmpty() && S.Len() > 2 && (S[0] == TEXT('A') || S[0] == TEXT('U')) && FChar::IsUpper(S[1]))
			{
				Found = ResolverByShortName(S.Mid(1), Base);
			}
			if (Found.IsEmpty() && Base == UActorComponent::StaticClass())
			{
				Found = ResolverByShortName(S + TEXT("Component"), Base);
			}
			const TArray<UClass*> Project = Found.FilterByPredicate([](const UClass* Candidate) { return IsProjectPath(Candidate->GetOutermost()->GetName()); });
			if (!Project.IsEmpty())
			{
				Found = Project;
			}
			if (Found.Num() > 1)
			{
				TArray<FString> Paths;
				for (const UClass* Candidate : Found)
				{
					Paths.Add(Candidate->GetPathName());
				}
				Paths.Sort();
				OutError = FString::Printf(TEXT("class '%s' is ambiguous (%d matches: %s). Use the full class path."), *Text, Found.Num(), *ResolverList(Paths, 5));
				return nullptr;
			}
			if (Found.IsEmpty())
			{
				OutError = Unknown + ResolverScanning();
				return nullptr;
			}
			Class = Found[0];
		}
		if (Class == nullptr)
		{
			OutError = Unknown;
			return nullptr;
		}
		if (Base != nullptr && !Class->IsChildOf(Base))
		{
			OutError = FString::Printf(TEXT("'%s' is not a subclass of %s"), *Class->GetPathName(), *Base->GetName());
			return nullptr;
		}
		return Class;
	}

	bool CheckInstantiable(const UClass* Class, FString& OutError)
	{
		if (Class->HasAnyClassFlags(CLASS_Abstract))
		{
			OutError = FString::Printf(TEXT("'%s' is abstract and cannot be instantiated; name a concrete class"), *Class->GetPathName());
			return false;
		}
		if (Class->HasAnyClassFlags(CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			OutError = FString::Printf(TEXT("'%s' is deprecated and cannot be instantiated"), *Class->GetPathName());
			return false;
		}
		return true;
	}

	TArray<UActorComponent*> OrderedComponents(const AActor& Actor)
	{
		TArray<UActorComponent*> Result;
		for (UActorComponent* Component : Actor.GetComponents())
		{
			if (IsValid(Component) && !Component->IsVisualizationComponent())
			{
				Result.Add(Component);
			}
		}
		const UActorComponent* Root = Actor.GetRootComponent();
		Result.Sort([Root](const UActorComponent& A, const UActorComponent& B)
		{
			if ((&A == Root) != (&B == Root))
			{
				return &A == Root;
			}
			return A.GetName().Compare(B.GetName(), ESearchCase::IgnoreCase) < 0;
		});
		return Result;
	}

	UActorComponent* ResolveComponent(const AActor& Actor, const FString& TypeText, int32 Index, const FString& Tool, FString& OutError)
	{
		if (TypeText.IsEmpty())
		{
			OutError = Tool + TEXT(" requires componentType");
			return nullptr;
		}
		if (TypeText.Equals(TEXT("Actor"), ESearchCase::IgnoreCase))
		{
			OutError = TEXT("'Actor' is not a component; use agen_modify_actor or agen_set_component_properties");
			return nullptr;
		}
		if (Index == 0)
		{
			for (UActorComponent* Component : Actor.GetComponents())
			{
				if (IsValid(Component) && Component->GetName().Equals(TypeText, ESearchCase::IgnoreCase))
				{
					return Component;
				}
			}
		}
		const TArray<UActorComponent*> Components = OrderedComponents(Actor);
		TArray<FString> Names;
		for (const UActorComponent* Component : Components)
		{
			Names.Add(FString::Printf(TEXT("%s (%s)"), *Component->GetName(), *Component->GetClass()->GetName()));
		}
		const UClass* Class = ResolveClass(TypeText, UActorComponent::StaticClass(), OutError);
		if (Class == nullptr)
		{
			if (OutError.StartsWith(TEXT("unknown class")))
			{
				OutError = FString::Printf(TEXT("'%s' is neither a component of '%s' nor a component class. Components: %s"), *TypeText, *ActorName(Actor), *ResolverList(Names, 10));
			}
			return nullptr;
		}
		const TArray<UActorComponent*> Matches = Components.FilterByPredicate([Class](const UActorComponent* Component) { return Component->IsA(Class); });
		if (Matches.IsEmpty())
		{
			OutError = FString::Printf(TEXT("'%s' has no %s component. Components: %s"), *ActorName(Actor), *Class->GetName(), *ResolverList(Names, 10));
			return nullptr;
		}
		if (!Matches.IsValidIndex(Index))
		{
			OutError = FString::Printf(TEXT("'%s' has %d %s component(s); index %d is out of range"), *ActorName(Actor), Matches.Num(), *Class->GetName(), Index);
			return nullptr;
		}
		return Matches[Index];
	}

	bool IsProjectPath(const FString& PackagePath)
	{
		if (PackagePath.StartsWith(TEXT("/Script/")))
		{
			FModuleStatus Status;
			return FModuleManager::Get().QueryModule(*PackagePath.Mid(8), Status)
				&& FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Status.FilePath), FPaths::ConvertRelativePathToFull(FPaths::ProjectDir()));
		}
		const FString Mount = FPackageName::GetPackageMountPoint(PackagePath).ToString();
		if (Mount == TEXT("Game"))
		{
			return true;
		}
		const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(Mount);
		return Plugin.IsValid() && Plugin->GetLoadedFrom() == EPluginLoadedFrom::Project;
	}

	bool NormalizeAssetPath(const FString& Text, FString& OutPackage, FString& OutObjectPath)
	{
		const FString S = FPackageName::ExportTextPathToObjectPath(Text);
		if (!S.StartsWith(TEXT("/")) || S.Contains(TEXT("\\")) || S.Contains(TEXT(":")) || S.Contains(TEXT("//")) || S.EndsWith(TEXT(".uasset")) || S.EndsWith(TEXT(".umap")))
		{
			return false;
		}
		FString Object;
		OutPackage = S;
		if (!S.Split(TEXT("."), &OutPackage, &Object))
		{
			Object = FPackageName::GetShortName(OutPackage);
		}
		OutObjectPath = OutPackage + TEXT(".") + Object;
		return !Object.IsEmpty() && FPackageName::IsValidLongPackageName(OutPackage, true);
	}

	FString InvalidAssetPathError(const FString& Text)
	{
		return FString::Printf(TEXT("invalid asset path '%s' (expected '/Game/Folder/Asset' or '/Game/Folder/Asset.Asset')"), *Text);
	}

	UObject* ResolveAsset(const FString& Text, FString& OutError)
	{
		FString Package, ObjectPath;
		if (!NormalizeAssetPath(Text, Package, ObjectPath))
		{
			OutError = InvalidAssetPathError(Text);
			return nullptr;
		}
		UObject* Asset = FindObject<UObject>(nullptr, *ObjectPath);
		if (Asset == nullptr && FPackageName::DoesPackageExist(Package))
		{
			Asset = LoadObject<UObject>(nullptr, *ObjectPath, nullptr, LOAD_NoWarn | LOAD_Quiet);
		}
		if (!IsValid(Asset))
		{
			const FString Scanning = ResolverScanning();
			OutError = FString::Printf(TEXT("no asset found at '%s'%s"), *Text, Scanning.IsEmpty() ? TEXT("") : *(TEXT(".") + Scanning));
			return nullptr;
		}
		return Asset;
	}
}
