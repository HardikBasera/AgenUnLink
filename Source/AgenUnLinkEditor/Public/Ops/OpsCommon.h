#pragma once

#include "CoreMinimal.h"
#include "Bridge/CommandRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

class AActor;
class FScopedTransaction;
class UWorld;

/** What the bridge tools share. Game thread. */
namespace AgenUnLink
{
	inline constexpr int32 ApplyFixesBudgetMs = 55000;
	inline constexpr int32 ExecuteCodeBudgetMs = 18000;

	/** Registers every bridge tool. */
	AGENUNLINKEDITOR_API void RegisterOps();

	/** The world being edited; null between two levels. */
	AGENUNLINKEDITOR_API UWorld* EditorWorld();
	/** The playing world during Play-In-Editor, else the editor world. OutKind is editor or pie. */
	AGENUNLINKEDITOR_API UWorld* ReadWorld(FString& OutKind);
	AGENUNLINKEDITOR_API bool IsPlayingOrStarting();
	/** The text for a missing level (W6), and for a tool refused during play (W4). */
	AGENUNLINKEDITOR_API FString NoLevelError();
	AGENUNLINKEDITOR_API FString PlayingError(const FString& Tool);

	/** The world for a tool that edits. Null, with OutError set, during play and when no level is open. */
	AGENUNLINKEDITOR_API UWorld* RequireEditWorld(const FString& Tool, FString& OutError);
	/** Empty, or why Actor's level cannot be edited (G6). */
	AGENUNLINKEDITOR_API FString LockedLevelError(const AActor& Actor);

	/**
	 * One call of a tool that edits: one entry in the undo history. Everything that is about to change goes through
	 * Touch() first. A scope that touched nothing leaves no entry.
	 */
	class AGENUNLINKEDITOR_API FAgenEditScope
	{
	public:
		explicit FAgenEditScope(const TCHAR* Label);
		~FAgenEditScope();
		UE_NONCOPYABLE(FAgenEditScope);

		/** Modify(), once per object. */
		void Touch(UObject* Object);
		/** For a new actor: there is nothing to record before the change. */
		void LevelChanged() { bLevelDirty = true; }
		/** Takes the call back: no entry. */
		void Cancel();
		bool IsLevelDirty() const { return bLevelDirty; }
		bool IsAssetDirty() const { return bAssetDirty; }
		/** Writes levelDirty and note. */
		void Finish(FJsonObject& Data) const;

	private:
		TUniquePtr<FScopedTransaction> Transaction;
		TSet<TObjectPtr<UObject>> Touched;
		bool bLevelDirty = false;
		bool bAssetDirty = false;
	};
	/** The note for unsaved changes (X8), or null. */
	AGENUNLINKEDITOR_API TSharedRef<FJsonValue> DirtyNote(bool bLevelDirty, bool bAssetsDirty);

	/** location, rotation, scale and worldSpace as a caller gives them; a number that was left out stays as it is. */
	struct FTransformParams
	{
		TOptional<double> Location[3], Rotation[3], Scale[3];
		bool bLocation = false, bRotation = false, bScale = false, bWorldSpace = false;
		bool Any() const { return bLocation || bRotation || bScale; }
	};
	AGENUNLINKEDITOR_API bool ReadTransformParams(const FJsonObject& Params, FTransformParams& Out, FString& OutError);
	/** Moves Actor, which has a root component. Does nothing when it is there already. */
	AGENUNLINKEDITOR_API void ApplyTransform(AActor& Actor, const FTransformParams& Transform, FAgenEditScope& Scope);

	/** Optional parameters (E11-E13). Absent and null give the default. False, with OutError set, for a wrong JSON type. */
	AGENUNLINKEDITOR_API bool ReadStringParam(const FJsonObject& Params, const TCHAR* Key, FString& Out, FString& OutError);
	AGENUNLINKEDITOR_API bool ReadBoolParam(const FJsonObject& Params, const TCHAR* Key, bool bDefault, bool& bOut, FString& OutError);
	AGENUNLINKEDITOR_API bool ReadStringsParam(const FJsonObject& Params, const TCHAR* Key, TArray<FString>& Out, FString& OutError);
	AGENUNLINKEDITOR_API int32 ReadIntParam(const FJsonObject& Params, const TCHAR* Key, int32 Default, int32 Min, int32 Max);

	AGENUNLINKEDITOR_API TArray<TSharedPtr<FJsonValue>> JsonStrings(const TArray<FString>& Strings);
	/** Text, or null when it is empty. */
	AGENUNLINKEDITOR_API TSharedRef<FJsonValue> JsonTextOrNull(const FString& Text);

	/** id, name, path and class of an actor (A7). */
	AGENUNLINKEDITOR_API TSharedRef<FJsonObject> ActorIdentity(const AActor& Actor);
	/** The eighteen fields of an actor described in full (G2). */
	AGENUNLINKEDITOR_API TSharedRef<FJsonObject> ActorSummary(const AActor& Actor);
	/** The short name of the level an actor is in (G3). */
	AGENUNLINKEDITOR_API FString ActorLevelName(const AActor& Actor);
	AGENUNLINKEDITOR_API bool IsActorHidden(const AActor& Actor);

	namespace Ops
	{
		FAgenResult GetProjectInfo(const FJsonObject& Params);
		FAgenResult ReadOutputLog(const FJsonObject& Params);
		FAgenResult GetCompileErrors(const FJsonObject& Params);
		FAgenResult GetLevelHierarchy(const FJsonObject& Params);
		FAgenResult GetSelection(const FJsonObject& Params);
		FAgenResult FindAssets(const FJsonObject& Params);
		FAgenResult FindActors(const FJsonObject& Params);
		FAgenResult GetActor(const FJsonObject& Params);
		FAgenResult CreateActor(const FJsonObject& Params);
		FAgenResult ModifyActor(const FJsonObject& Params);
		FAgenResult DeleteActors(const FJsonObject& Params);
		FAgenResult ManageComponent(const FJsonObject& Params);
		FAgenResult SetComponentProperties(const FJsonObject& Params);
		FAgenResult ManageLevel(const FJsonObject& Params);
		FAgenResult ManageAsset(const FJsonObject& Params);
		FAgenResult RefreshAssets(const FJsonObject& Params);
		FAgenResult ExecuteConsoleCommand(const FJsonObject& Params);
		FAgenResult PlayMode(const FJsonObject& Params);
		FAgenResult SetSelection(const FJsonObject& Params);
		FAgenResult CaptureScreenshot(const FJsonObject& Params);
		FAgenResult RunTests(const FJsonObject& Params);
		FAgenResult ExecuteCode(const FJsonObject& Params);
		FAgenResult AuditLevel(const FJsonObject& Params);
		FAgenResult AuditAssets(const FJsonObject& Params);
		FAgenResult ApplyFixes(const FJsonObject& Params);
		FAgenResult PerfStart(const FJsonObject& Params);
		FAgenResult PerfStatus(const FJsonObject& Params);
		FAgenResult PerfReport(const FJsonObject& Params);
		FAgenResult GraphBuild(const FJsonObject& Params);
		FAgenResult GraphStatus(const FJsonObject& Params);
		FAgenResult GraphQuery(const FJsonObject& Params);
		FAgenResult GraphSystems(const FJsonObject& Params);
		FAgenResult GraphNameSystems(const FJsonObject& Params);

		/** The answer while code execution is switched off; empty when it is on. */
		FString CodeExecutionDisabledError();
	}
}
