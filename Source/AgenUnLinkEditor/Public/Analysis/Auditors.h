#pragma once

#include "Analysis/AuditFinding.h"
#include "CoreMinimal.h"

class UWorld;

/** Looks for what costs performance in the open level and in its assets. Changes nothing. Game thread. */
namespace AgenUnLink
{
	/** What the mesh rules look at, for one mesh component. */
	struct FMeshFacts
	{
		int64 Triangles = 0;         // LOD 0 of one instance
		int32 NumLods = 1;
		bool bNanite = false;
		bool bComplexCollision = false;
		FString MeshName;
		FString MeshPath;            // empty = not an asset of the project, so nothing to fix
	};
	/** mesh.high-poly and physics.complex-collision about the actor, mesh.no-lod about the mesh. Pure. */
	AGENUNLINKEDITOR_API void AuditMesh(const FMeshFacts& Mesh, const FString& ActorTarget, TArray<FAuditFinding>& Out);

	/** What the rules about the whole level look at. */
	struct FLevelTotals
	{
		int64 Triangles = 0;         // without Nanite meshes
		int32 MeshComponents = 0;
		int32 StaticMeshComponents = 0;   // those that are not Movable
		int32 MovableLights = 0;
		int32 ShadowedMovableLights = 0;
		int32 BakedLights = 0;       // Static and Stationary
		int32 DistinctMaterials = 0;
		int32 TranslucentSlots = 0;
		int32 SimulatingBodies = 0;
		int32 ParticleSystems = 0;
		bool bLightingUnbuilt = false;
	};
	/** Pure. */
	AGENUNLINKEDITOR_API void AuditTotals(const FLevelTotals& Totals, const FString& LevelName, TArray<FAuditFinding>& Out);

	struct FRenderSettingsFacts
	{
		bool bMobileHdr = false;
		int32 GlobalIllumination = 0;   // r.DynamicGlobalIlluminationMethod
		bool bVirtualShadowMaps = false;
		int32 ShadowCascades = 0;
	};
	/** Pure. */
	AGENUNLINKEDITOR_API void AuditRenderSettings(const FRenderSettingsFacts& Settings, TArray<FAuditFinding>& Out);

	/** All level rules. OutStats gets the counts. */
	AGENUNLINKEDITOR_API TArray<FAuditFinding> AuditLevel(UWorld& World, TSharedPtr<FJsonObject>& OutStats);

	/** The asset rules for one texture, static mesh or sound. False for an asset of another kind. */
	AGENUNLINKEDITOR_API bool AuditAsset(const UObject& Asset, const FString& Target, TArray<FAuditFinding>& Out);

	/** All project assets the saved level depends on. A level that was never saved gives stats with a note only. */
	AGENUNLINKEDITOR_API TArray<FAuditFinding> AuditLevelAssets(const UWorld& World, TSharedPtr<FJsonObject>& OutStats);
}
