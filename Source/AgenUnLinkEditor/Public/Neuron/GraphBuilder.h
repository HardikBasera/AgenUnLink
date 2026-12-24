#pragma once

#include "CoreMinimal.h"
#include "Neuron/ProjectGraph.h"
#include <atomic>

namespace AgenUnLink
{
	/** Classes that a package names, read from its file without loading it. */
	struct FGraphPackage
	{
		struct FObject
		{
			FString ClassPath;
			bool bTemplate = false;	// a component of a Blueprint
		};
		TArray<FString> ClassPaths;	// "/Script/Module.Class" or "/Game/BP_X.BP_X_C"
		TArray<FObject> Objects;	// what it holds, with each class once per kind
	};
	/** False when the file cannot be read. Any thread. */
	AGENUNLINKEDITOR_API bool ReadGraphPackage(const FString& File, FGraphPackage& Out);

	struct FGraphClass
	{
		FString Id;	// class path
		FString Name;
		TArray<FString> CppNames;	// AGun; UUsable and IUsable for an interface
		FString SuperId;
		TArray<FString> InterfaceIds;
		TArray<FString> FieldIds;	// classes that its properties hold
		bool bComponent = false;
	};

	/** What a build works from. */
	struct FGraphInput
	{
		TArray<FString> Roots = { TEXT("/Game") };
		TArray<FString> Folders;	// only what is under one of these, "/Game/Props"; empty = everything
		FString ProjectDir;
		FString SourceDir;
		TArray<FGraphClass> Classes;

		bool IsInScope(const FString& PackageName) const;
	};
	/** The C++ classes of the modules in SourceDir. Game thread. */
	AGENUNLINKEDITOR_API TArray<FGraphClass> CollectGraphClasses(const FString& SourceDir);

	/** Shared with the thread that builds. */
	struct FGraphProgress
	{
		std::atomic<const TCHAR*> Stage{ TEXT("Starting") };
		std::atomic<float> Fraction{ 0.0f };	// of the whole build
		std::atomic<bool> bCancel{ false };
	};

	/**
	 * Reads the project as it is saved on disk; nothing is loaded. C++ classes: super class, interfaces, properties, and
	 * which classes their code names. Blueprints and levels: what they are made of. Any asset: what it refers to.
	 * Ends with the levels of each node and the systems. Any thread, once the asset registry has finished its scan.
	 */
	AGENUNLINKEDITOR_API FProjectGraph BuildProjectGraph(const FGraphInput& Input, FGraphProgress& Progress);
}
