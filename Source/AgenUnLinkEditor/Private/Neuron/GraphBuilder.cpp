#include "Neuron/GraphBuilder.h"

#include "Async/ParallelFor.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/PackageReader.h"
#include "Blueprint/BlueprintSupport.h"
#include "Components/ActorComponent.h"
#include "Engine/Level.h"
#include "Engine/MapBuildDataRegistry.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Internationalization/Regex.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Neuron/GraphQuery.h"
#include "Neuron/GraphSource.h"
#include "UObject/UObjectIterator.h"

namespace AgenUnLink
{
	namespace
	{
		/** The classes that values of a property can be of, also in containers and structs. */
		void GraphPropertyClasses(const FProperty* Property, TSet<const UStruct*>& SeenStructs, TArray<FString>& Out)
		{
			const auto Add = [&Out](const UClass* Class)
			{
				if (Class != nullptr)
				{
					Out.AddUnique(Class->GetPathName());
				}
			};
			if (const FArrayProperty* const Array = CastField<FArrayProperty>(Property))
			{
				GraphPropertyClasses(Array->Inner, SeenStructs, Out);
			}
			else if (const FSetProperty* const Set = CastField<FSetProperty>(Property))
			{
				GraphPropertyClasses(Set->ElementProp, SeenStructs, Out);
			}
			else if (const FMapProperty* const Map = CastField<FMapProperty>(Property))
			{
				GraphPropertyClasses(Map->KeyProp, SeenStructs, Out);
				GraphPropertyClasses(Map->ValueProp, SeenStructs, Out);
			}
			else if (const FStructProperty* const Struct = CastField<FStructProperty>(Property))
			{
				bool bSeen = false;
				SeenStructs.Add(Struct->Struct, &bSeen);
				for (TFieldIterator<FProperty> It(Struct->Struct); It && !bSeen; ++It)
				{
					GraphPropertyClasses(*It, SeenStructs, Out);
				}
			}
			else if (const FClassProperty* const Class = CastField<FClassProperty>(Property))
			{
				Add(Class->MetaClass);
			}
			else if (const FSoftClassProperty* const SoftClass = CastField<FSoftClassProperty>(Property))
			{
				Add(SoftClass->MetaClass);
			}
			else if (const FObjectPropertyBase* const Object = CastField<FObjectPropertyBase>(Property))
			{
				Add(Object->PropertyClass);
			}
			else if (const FInterfaceProperty* const Interface = CastField<FInterfaceProperty>(Property))
			{
				Add(Interface->InterfaceClass);
			}
		}

		/** Adds the project to a graph, part by part. */
		class FGraphBuild
		{
		public:
			FGraphBuild(const FGraphInput& InInput, FGraphProgress& InProgress) : Input(InInput), Progress(InProgress) {}

			FProjectGraph Run()
			{
				Graph.ProjectRoot = Input.ProjectDir;
				AddClasses();
				AddAssets();
				AddPackageUses();
				AddSource();
				if (!Progress.bCancel)
				{
					Enter(TEXT("Finding systems"), 0.9f);
					AddLevels();
					ClusterGraph(Graph);
				}
				Graph.BuiltAtUnixMs = FDateTime::UtcNow().ToUnixTimestampDecimal() * 1000.0;
				return MoveTemp(Graph);
			}

		private:
			struct FPackage
			{
				FName Name;
				FString NodeId;	// for a part of a level: the level
				bool bLevel = false;
				bool bBlueprint = false;
			};

			void Enter(const TCHAR* Stage, float Fraction)
			{
				Progress.Stage = Stage;
				Progress.Fraction = Fraction;
			}

			void AddClasses()
			{
				for (const FGraphClass& Class : Input.Classes)
				{
					Graph.AddNode(Class.Id, EGraphNodeKind::Class, Class.Name, FString(), Class.Id);
					Components.Add(Class.Id, Class.bComponent);
				}
				for (const FGraphClass& Class : Input.Classes)
				{
					Graph.AddEdge(Class.Id, Class.SuperId, EGraphRelation::Inherits);
					for (const FString& Interface : Class.InterfaceIds)
					{
						Graph.AddEdge(Class.Id, Interface, EGraphRelation::Implements);
					}
					for (const FString& Field : Class.FieldIds)
					{
						Graph.AddEdge(Class.Id, Field, EGraphRelation::HasField);
					}
				}
			}

			void AddAssets()
			{
				Enter(TEXT("Listing the assets"), 0.0f);
				const IAssetRegistry& Registry = IAssetRegistry::GetChecked();
				FARFilter Filter;
				for (const FString& Root : Input.Roots)
				{
					Filter.PackagePaths.Add(FName(Root));
				}
				Filter.bRecursivePaths = true;
				Filter.bIncludeOnlyOnDiskAssets = true;	// what is in memory can only be asked on the game thread
				TArray<FAssetData> Assets;
				Registry.GetAssets(Filter, Assets, false);
				Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.PackageName.LexicalLess(B.PackageName); });

				const FTopLevelAssetPath WorldClass = UWorld::StaticClass()->GetClassPathName();
				const FTopLevelAssetPath BuildDataClass = UMapBuildDataRegistry::StaticClass()->GetClassPathName();
				TArray<const FAssetData*> ByKind[3];	// Blueprints, levels, the rest: caps cut the end
				for (const FAssetData& Asset : Assets)
				{
					const FString Package = Asset.PackageName.ToString();
					if (Asset.IsRedirector() || Asset.AssetClassPath == BuildDataClass)
					{
						continue;
					}
					if (Asset.GetOptionalOuterPathName().IsNone() && !Package.Contains(TEXT("/__External")) && Input.IsInScope(Package))
					{
						ByKind[Asset.TagsAndValues.Contains(FBlueprintTags::GeneratedClassPath) ? 0 : Asset.AssetClassPath == WorldClass ? 1 : 2].Add(&Asset);
					}
				}

				for (int32 Kind = 0; Kind < 3; ++Kind)
				{
					for (const FAssetData* const Asset : ByKind[Kind])
					{
						const FString Package = Asset->PackageName.ToString();
						const FString Id = Kind == 1 ? Package : Asset->GetObjectPathString();
						FString Type = Asset->AssetClassPath.ToString();
						if (Kind == 0)
						{
							Type = FPackageName::ExportTextPathToObjectPath(Asset->GetTagValueRef<FString>(FBlueprintTags::GeneratedClassPath));
							BlueprintOfClass.Add(Type, Id);
						}
						Graph.AddNode(Id, Kind == 0 ? EGraphNodeKind::Blueprint : Kind == 1 ? EGraphNodeKind::Level : EGraphNodeKind::Asset, Asset->AssetName.ToString(), Package, Type);
						if (!NodeOfPackage.Contains(Asset->PackageName))
						{
							NodeOfPackage.Add(Asset->PackageName, Id);
							Packages.Add({ Asset->PackageName, Id, Kind == 1, Kind == 0 });
						}
						if (Kind == 1)
						{
							TArray<FString> Folders = ULevel::GetExternalActorsPaths(Package);
							Folders.Append(ULevel::GetExternalObjectsPaths(Package));
							// Actors with a file each: what they use, their level uses.
							TArray<FAssetData> Parts;
							for (const FString& Folder : Folders)
							{
								Registry.GetAssetsByPath(FName(Folder), Parts, true, true);
							}
							TSet<FName> Seen;
							for (const FAssetData& Part : Parts)
							{
								bool bSeen = false;
								Seen.Add(Part.PackageName, &bSeen);
								if (!bSeen)
								{
									Packages.Add({ Part.PackageName, Id, true, false });
								}
							}
						}
						if (Kind == 2)
						{
							Graph.AddEdge(Id, Type, EGraphRelation::References);	// a data asset of a class of the project
						}
					}
				}
				for (const FAssetData* const Asset : ByKind[0])
				{
					AddBlueprintClasses(*Asset);
				}
			}

			void AddBlueprintClasses(const FAssetData& Blueprint)
			{
				const FString Id = Blueprint.GetObjectPathString();
				Graph.AddEdge(Id, NodeOfClass(FPackageName::ExportTextPathToObjectPath(Blueprint.GetTagValueRef<FString>(FBlueprintTags::ParentClassPath))), EGraphRelation::Inherits);
				// ((Interface="/Script/Engine.BlueprintGeneratedClass'/Game/BPI_X.BPI_X_C'",Graphs=(...)),...)
				static const FRegexPattern Interface(TEXT("Interface=\"?[^'\",()]*'\"?([^'\"]+)"));
				FRegexMatcher Matcher(Interface, Blueprint.GetTagValueRef<FString>(FBlueprintTags::ImplementedInterfaces));
				while (Matcher.FindNext())
				{
					Graph.AddEdge(Id, NodeOfClass(Matcher.GetCaptureGroup(1)), EGraphRelation::Implements);
				}
			}

			/** The node that stands for a class: itself, or the Blueprint that makes it. */
			FString NodeOfClass(const FString& ClassPath) const
			{
				const FString* const Blueprint = BlueprintOfClass.Find(ClassPath);
				return Blueprint != nullptr ? *Blueprint : ClassPath;
			}

			void AddPackageUses()
			{
				Enter(TEXT("Reading Blueprints and levels"), 0.1f);
				const IAssetRegistry& Registry = IAssetRegistry::GetChecked();
				TSet<FName> Modules;
				for (const FGraphClass& Class : Input.Classes)
				{
					Modules.Add(FName(FPackageName::ObjectPathToPackageName(Class.Id)));
				}
				TArray<const FPackage*> ToRead;
				for (const FPackage& Package : Packages)
				{
					if (Progress.bCancel)
					{
						return;
					}
					TArray<FName> Uses;
					Registry.GetDependencies(Package.Name, Uses, UE::AssetRegistry::EDependencyCategory::Package);
					Uses.Sort(FNameLexicalLess());
					bool bUsesModules = false;
					for (const FName& Use : Uses)
					{
						bUsesModules |= Modules.Contains(Use);
						if (const FString* const Used = NodeOfPackage.Find(Use))
						{
							Graph.AddEdge(Package.NodeId, *Used, EGraphRelation::AssetRef);
						}
					}
					if (Package.bBlueprint || (Package.bLevel && bUsesModules))
					{
						ToRead.Add(&Package);
					}
				}

				TArray<FGraphPackage> Read;
				Read.SetNum(ToRead.Num());
				std::atomic<int32> Done{ 0 };
				ParallelFor(ToRead.Num(), [&](int32 At)
				{
					const FString File = FPackageName::LongPackageNameToFilename(ToRead[At]->Name.ToString(), ToRead[At]->Name == FName(ToRead[At]->NodeId) ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension());
					if (!Progress.bCancel)
					{
						ReadGraphPackage(File, Read[At]);
						Progress.Fraction = 0.1f + 0.5f * ++Done / ToRead.Num();
					}
				}, EParallelForFlags::BackgroundPriority);
				for (int32 At = 0; At < Read.Num(); ++At)
				{
					const FString& Id = ToRead[At]->NodeId;
					TSet<FString> Explained;
					for (const FGraphPackage::FObject& Object : Read[At].Objects)
					{
						if (Object.bTemplate || Components.FindRef(Object.ClassPath))
						{
							Graph.AddEdge(Id, NodeOfClass(Object.ClassPath), EGraphRelation::Component);
							Explained.Add(Object.ClassPath);
						}
					}
					for (const FString& Class : Read[At].ClassPaths)
					{
						// Blueprint classes are there already, as asset references.
						if (Components.Contains(Class) && !Explained.Contains(Class) && !HasClassEdge(Id, Class))
						{
							Graph.AddEdge(Id, Class, EGraphRelation::References);
						}
					}
				}
			}

			bool HasClassEdge(const FString& From, const FString& To) const
			{
				const FGraphNeighborhood Direct = Graph.Neighbors(From, 1, EGraphDirection::Out, GraphKindBit(EGraphNodeKind::Class),
					GraphRelationBit(EGraphRelation::Inherits) | GraphRelationBit(EGraphRelation::Implements), MAX_int32);
				return Direct.Nodes.ContainsByPredicate([&To](const FGraphNode& Node) { return Node.Id == To; });
			}

			void AddSource()
			{
				Enter(TEXT("Reading the C++ code"), 0.6f);
				struct FFile
				{
					FString Path;	// relative to the project
					FString Text;
					FGraphSourceFile Read;
				};
				TArray<FFile> Files;
				TArray<FString> Found;
				for (const TCHAR* const Pattern : { TEXT("*.h"), TEXT("*.hpp"), TEXT("*.inl"), TEXT("*.cpp") })
				{
					IFileManager::Get().FindFilesRecursive(Found, *Input.SourceDir, Pattern, true, false, false);
				}
				Found.Sort();
				for (const FString& File : Found)
				{
					FString Path = File;
					FPaths::NormalizeFilename(Path);
					if (!Path.Contains(TEXT("/ThirdParty/")) && !Path.Contains(TEXT("/Intermediate/")) && IFileManager::Get().FileSize(*File) < 2 * 1024 * 1024)
					{
						FPaths::MakePathRelativeTo(Path, *(Input.ProjectDir / TEXT("")));
						FFile& Added = Files.AddDefaulted_GetRef();
						Added.Path = MoveTemp(Path);
						FFileHelper::LoadFileToString(Added.Text, *File);
					}
				}
				const auto ReadAll = [&](const TSet<FString>& Known, const TMap<FString, FString>& Homes)
				{
					ParallelFor(Files.Num(), [&](int32 At)
					{
						if (!Progress.bCancel)
						{
							Files[At].Read = ReadGraphSource(Files[At].Text, Homes.FindRef(FPaths::GetBaseFilename(Files[At].Path)), Known);
						}
					}, EParallelForFlags::BackgroundPriority);
				};
				ReadAll({}, {});
				Progress.Fraction = 0.7f;

				// C++ name -> node; empty when two classes have it.
				TMap<FString, FString> Ids;
				for (const FGraphClass& Class : Input.Classes)
				{
					for (const FString& Name : Class.CppNames)
					{
						Ids.Add(Name, Class.Id);
					}
				}
				TSet<FString> Reflected;
				Ids.GetKeys(Reflected);
				TMap<FString, FString> Homes;	// file name without extension -> the class it is named after, else its first
				for (const FFile& File : Files)
				{
					const FString Base = FPaths::GetBaseFilename(File.Path);
					for (const FGraphSourceFile::FClass& Class : File.Read.Classes)
					{
						if (Reflected.Contains(Class.Name))
						{
							FGraphNode* const Node = Graph.FindNode(Ids[Class.Name]);
							Node->Path = Node->Path.IsEmpty() ? File.Path : Node->Path;
						}
						else
						{
							const FString Id = File.Path + TEXT(":") + Class.Name;
							Graph.AddNode(Id, EGraphNodeKind::Class, Class.Name, File.Path, Class.Name);
							FString* const Known = Ids.Find(Class.Name);
							Known == nullptr ? (void)Ids.Add(Class.Name, Id) : *Known != Id ? Known->Empty() : (void)0;
						}
						const bool bNamed = Class.Name == Base || Class.Name.Mid(1) == Base;
						if (bNamed || !Homes.Contains(Base))
						{
							Homes.Add(Base, Class.Name);
						}
					}
				}

				TSet<FString> Known;
				Ids.GetKeys(Known);
				ReadAll(Known, Homes);
				Progress.Fraction = 0.85f;
				for (const FFile& File : Files)
				{
					const auto IdOf = [&](const FString& Name)
					{
						const FString Own = File.Path + TEXT(":") + Name;
						return Graph.FindNode(Own) != nullptr ? Own : Ids.FindRef(Name);
					};
					for (const FGraphSourceFile::FClass& Class : File.Read.Classes)
					{
						for (const FString& Base : Class.Bases)
						{
							const FString From = IdOf(Class.Name);
							const FString To = IdOf(Base);
							// Reflection has told about interfaces already.
							if (!Reflected.Contains(Class.Name) || !Reflected.Contains(Base))
							{
								Graph.AddEdge(From, To, EGraphRelation::Inherits);
							}
						}
					}
					for (const FGraphSourceFile::FUse& Use : File.Read.Uses)
					{
						Graph.AddEdge(IdOf(Use.User), IdOf(Use.Used), EGraphRelation::References);
					}
				}
			}

			/** Marks everything a level needs with that level. A level that is streamed in or opened from it keeps its own things. */
			void AddLevels()
			{
				TMap<FString, TArray<FString>> Needs;
				for (const FGraphEdge& Edge : Graph.GetEdges())
				{
					// Code that names a class does not need it; what a class derives from, it does.
					if (Graph.FindNode(Edge.From)->Kind != EGraphNodeKind::Class || Edge.Relation == EGraphRelation::Inherits || Edge.Relation == EGraphRelation::Implements)
					{
						Needs.FindOrAdd(Edge.From).Add(Edge.To);
					}
				}
				for (int32 At = 0; At < Graph.NodeNum(); ++At)
				{
					const FGraphNode& Level = Graph.NodeAt(At);
					if (Level.Kind != EGraphNodeKind::Level)
					{
						continue;
					}
					TSet<FString> Seen = { Level.Id };
					TArray<FString> Open = { Level.Id };
					while (Open.Num() > 0)
					{
						const FString Current = Open.Pop(EAllowShrinking::No);
						if (const TArray<FString>* const Needed = Needs.Find(Current))
						{
							for (const FString& Id : *Needed)
							{
								FGraphNode* const Node = Graph.FindNode(Id);
								bool bSeen = Node->Kind == EGraphNodeKind::Level;
								if (!bSeen)
								{
									Seen.Add(Id, &bSeen);
								}
								if (!bSeen)
								{
									Node->LevelIds.Add(Level.Id);
									Open.Add(Id);
								}
							}
						}
					}
				}
			}

			const FGraphInput& Input;
			FGraphProgress& Progress;
			FProjectGraph Graph;
			TArray<FPackage> Packages;
			TMap<FName, FString> NodeOfPackage;
			TMap<FString, FString> BlueprintOfClass;
			TMap<FString, bool> Components;	// classes of the project: is it a component?
		};
	}

	bool ReadGraphPackage(const FString& File, FGraphPackage& Out)
	{
		FPackageReader Reader;
		TArray<FObjectImport> Imports;
		TArray<FObjectExport> Exports;
		if (!Reader.OpenPackageFile(FStringView(File)) || !Reader.GetImports(Imports) || !Reader.GetExports(Exports))
		{
			return false;
		}
		const auto PathOf = [&Imports](FPackageIndex Index)
		{
			if (!Index.IsImport() || !Imports.IsValidIndex(Index.ToImport()))
			{
				return FString();
			}
			const FObjectImport& Import = Imports[Index.ToImport()];
			return Import.OuterIndex.IsImport() && Imports.IsValidIndex(Import.OuterIndex.ToImport())
				? Imports[Import.OuterIndex.ToImport()].ObjectName.ToString() + TEXT(".") + Import.ObjectName.ToString() : FString();
		};
		for (int32 At = 0; At < Imports.Num(); ++At)
		{
			// Class, BlueprintGeneratedClass, WidgetBlueprintGeneratedClass, ...
			if (Imports[At].ClassName.ToString().EndsWith(TEXT("Class")))
			{
				const FString Path = PathOf(FPackageIndex::FromImport(At));
				if (!Path.IsEmpty())
				{
					Out.ClassPaths.AddUnique(Path);
				}
			}
		}
		TSet<TPair<FString, bool>> Seen;
		for (const FObjectExport& Export : Exports)
		{
			const FString Class = PathOf(Export.ClassIndex);
			const bool bTemplate = Export.ObjectName.ToString().EndsWith(TEXT("_GEN_VARIABLE"));
			bool bSeen = Class.IsEmpty();
			if (!bSeen)
			{
				Seen.Add({ Class, bTemplate }, &bSeen);
			}
			if (!bSeen)
			{
				Out.Objects.Add({ Class, bTemplate });
			}
		}
		return true;
	}

	bool FGraphInput::IsInScope(const FString& PackageName) const
	{
		const auto IsUnder = [&PackageName](const FString& Folder) { return PackageName.StartsWith(Folder + TEXT("/")); };
		return Roots.ContainsByPredicate(IsUnder) && (Folders.IsEmpty() || Folders.ContainsByPredicate(IsUnder));
	}

	TArray<FGraphClass> CollectGraphClasses(const FString& SourceDir)
	{
		check(IsInGameThread());
		TArray<FString> BuildFiles;
		IFileManager::Get().FindFilesRecursive(BuildFiles, *SourceDir, TEXT("*.Build.cs"), true, false);
		TSet<FName> Modules;
		for (const FString& File : BuildFiles)
		{
			Modules.Add(FName(TEXT("/Script/") + FPaths::GetCleanFilename(File).LeftChop(9)));
		}
		TArray<FGraphClass> Classes;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			const UClass* const Class = *It;
			if (!Modules.Contains(Class->GetPackage()->GetFName()) || !Class->IsNative() || Class->HasAnyClassFlags(CLASS_NewerVersionExists))
			{
				continue;
			}
			FGraphClass& Added = Classes.AddDefaulted_GetRef();
			Added.Id = Class->GetPathName();
			Added.Name = Class->GetName();
			Added.CppNames.Add(Class->GetPrefixCPP() + Added.Name);
			if (Class->HasAnyClassFlags(CLASS_Interface))
			{
				Added.CppNames.Add(TEXT("I") + Added.Name);
			}
			Added.SuperId = Class->GetSuperClass() != nullptr ? Class->GetSuperClass()->GetPathName() : FString();
			for (const FImplementedInterface& Interface : Class->Interfaces)
			{
				Added.InterfaceIds.Add(GetPathNameSafe(Interface.Class));
			}
			TSet<const UStruct*> SeenStructs;
			for (TFieldIterator<FProperty> Property(Class, EFieldIterationFlags::None); Property; ++Property)
			{
				GraphPropertyClasses(*Property, SeenStructs, Added.FieldIds);
			}
			Added.bComponent = Class->IsChildOf<UActorComponent>();
		}
		Classes.Sort([](const FGraphClass& A, const FGraphClass& B) { return A.Id < B.Id; });
		return Classes;
	}

	FProjectGraph BuildProjectGraph(const FGraphInput& Input, FGraphProgress& Progress)
	{
		return FGraphBuild(Input, Progress).Run();
	}
}
