#include "Analysis/Auditors.h"
#include "Analysis/AuditRules.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/LightComponent.h"
#include "Components/PlanarReflectionComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SceneCaptureComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/MovementComponent.h"
#include "GameFramework/Pawn.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Ops/ObjectResolver.h"
#include "Particles/ParticleSystemComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "Rendering/SkeletalMeshRenderData.h"

namespace AgenUnLink
{
	namespace
	{
		void LevelAuditAdd(const TCHAR* RuleId, int64 Value, const FString& Target, TArray<FString> Args, TArray<FAuditFinding>& Out)
		{
			const FRuleSpec* Rule = FindRule(RuleId);
			check(Rule != nullptr);
			const EAuditSeverity Severity = EvaluateRule(*Rule, Value);
			if (Severity != EAuditSeverity::None)
			{
				Out.Add(MakeFinding(*Rule, Severity, Target, Args));
			}
		}

		const TCHAR* LevelAuditLightKind(const ULightComponentBase& Light)
		{
			return Light.IsA<USkyLightComponent>() ? TEXT("Sky") : Light.IsA<UDirectionalLightComponent>() ? TEXT("Directional") : Light.IsA<URectLightComponent>() ? TEXT("Rect")
				: Light.IsA<USpotLightComponent>() ? TEXT("Spot") : TEXT("Point");
		}

		/** False when the component shows no mesh. */
		bool LevelAuditMeshFacts(const UMeshComponent& Component, FMeshFacts& Out)
		{
			if (const UStaticMeshComponent* Static = Cast<UStaticMeshComponent>(&Component))
			{
				const UStaticMesh* Mesh = Static->GetStaticMesh();
				if (Mesh == nullptr)
				{
					return false;
				}
				Out.Triangles = Mesh->GetNumTriangles(0);
				Out.NumLods = Mesh->GetNumLODs();
				Out.bNanite = Mesh->IsNaniteEnabled();
				Out.bComplexCollision = Static->IsCollisionEnabled() && Mesh->GetBodySetup() != nullptr && Mesh->GetBodySetup()->GetCollisionTraceFlag() == CTF_UseComplexAsSimple;
				Out.MeshName = Mesh->GetName();
				Out.MeshPath = IsProjectPath(Mesh->GetOutermost()->GetName()) ? Mesh->GetPathName() : FString();
				return true;
			}
			if (const USkeletalMeshComponent* Skeletal = Cast<USkeletalMeshComponent>(&Component))
			{
				const USkeletalMesh* Mesh = Skeletal->GetSkeletalMeshAsset();
				if (Mesh == nullptr)
				{
					return false;
				}
				const FSkeletalMeshRenderData* Data = Mesh->GetResourceForRendering();
				Out.Triangles = Data != nullptr && Data->LODRenderData.Num() > 0 ? Data->LODRenderData[0].GetTotalFaces() : 0;
				// LOD groups are for static meshes; this keeps mesh.no-lod quiet.
				Out.NumLods = MAX_int32;
				Out.MeshName = Mesh->GetName();
			}
			return true;
		}

		int32 LevelAuditSetting(const TCHAR* Name)
		{
			const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
			return Variable != nullptr ? Variable->GetInt() : 0;
		}
	}

	void AuditMesh(const FMeshFacts& Mesh, const FString& ActorTarget, TArray<FAuditFinding>& Out)
	{
		const FString Triangles = FormatThousands(Mesh.Triangles);
		if (!Mesh.bNanite)
		{
			LevelAuditAdd(TEXT("mesh.high-poly"), Mesh.Triangles, ActorTarget, { Triangles, Mesh.MeshName }, Out);
			// One finding for a mesh, however many actors show it: the fix changes the mesh.
			const FString Target = Mesh.MeshPath.IsEmpty() ? Mesh.MeshName : Mesh.MeshPath;
			if (Mesh.NumLods == 1 && !Out.ContainsByPredicate([&Target](const FAuditFinding& Other) { return Other.Target == Target && Other.Id == TEXT("mesh.no-lod"); }))
			{
				const int32 Before = Out.Num();
				LevelAuditAdd(TEXT("mesh.no-lod"), Mesh.Triangles, Target, { Triangles }, Out);
				if (Out.Num() > Before && Mesh.MeshPath.IsEmpty())
				{
					Out.Last().FixType.Reset();
					Out.Last().FixValue.Reset();
				}
			}
		}
		if (Mesh.bComplexCollision)
		{
			LevelAuditAdd(TEXT("physics.complex-collision"), Mesh.Triangles, ActorTarget, { Triangles }, Out);
		}
	}

	void AuditTotals(const FLevelTotals& Totals, const FString& LevelName, TArray<FAuditFinding>& Out)
	{
		const FString Lights = LexToString(Totals.MovableLights);
		const FString Shadowed = LexToString(Totals.ShadowedMovableLights);
		LevelAuditAdd(TEXT("level.triangle-budget"), Totals.Triangles, LevelName, { FormatThousands(Totals.Triangles) }, Out);
		LevelAuditAdd(TEXT("light.movable-count"), Totals.MovableLights, LevelName, { Lights, Shadowed }, Out);
		LevelAuditAdd(TEXT("light.movable-shadows"), Totals.ShadowedMovableLights, LevelName, { Shadowed }, Out);
		LevelAuditAdd(TEXT("light.unbuilt"), Totals.bLightingUnbuilt && Totals.BakedLights > 0 ? 1 : 0, LevelName, { LexToString(Totals.BakedLights) }, Out);
		LevelAuditAdd(TEXT("render.translucent-overdraw"), Totals.TranslucentSlots, LevelName, { LexToString(Totals.TranslucentSlots) }, Out);
		LevelAuditAdd(TEXT("physics.simulating-count"), Totals.SimulatingBodies, LevelName, { LexToString(Totals.SimulatingBodies) }, Out);
	}

	void AuditRenderSettings(const FRenderSettingsFacts& Settings, TArray<FAuditFinding>& Out)
	{
		const FString Target = TEXT("Project Settings");
		LevelAuditAdd(TEXT("settings.mobile-hdr"), Settings.bMobileHdr ? 1 : 0, Target, {}, Out);
		LevelAuditAdd(TEXT("settings.dynamic-gi"), Settings.GlobalIllumination == 1 ? 1 : 0, Target, { TEXT("Lumen") }, Out);
		LevelAuditAdd(TEXT("settings.virtual-shadow-maps"), Settings.bVirtualShadowMaps ? 1 : 0, Target, {}, Out);
		LevelAuditAdd(TEXT("settings.csm-cascades"), Settings.ShadowCascades, Target, { LexToString(Settings.ShadowCascades) }, Out);
	}

	TArray<FAuditFinding> AuditLevel(UWorld& World, TSharedPtr<FJsonObject>& OutStats)
	{
		TArray<FAuditFinding> Out;
		FLevelTotals Totals;
		TSet<const UMaterialInterface*> Materials;
		const TArray<AActor*> Actors = ListedActors(&World);
		TMap<FString, int32> Paths;
		int32 Cascades = 0;
		for (const AActor* Actor : Actors)
		{
			++Paths.FindOrAdd(ActorPath(*Actor));
		}

		for (const AActor* Actor : Actors)
		{
			// A fix must find exactly this actor again.
			const FString Path = ActorPath(*Actor);
			const FString Target = Paths[Path] == 1 ? Path : ActorId(*Actor);
			const AActor* Parent = Actor->GetAttachParentActor();
			const bool bMayMove = Actor->IsA<APawn>() || Actor->FindComponentByClass<UMovementComponent>() != nullptr || Actor->FindComponentByClass<USkeletalMeshComponent>() != nullptr
				|| (Parent != nullptr && Parent->IsRootComponentMovable());
			bool bMovableMesh = false, bSimulates = false, bMovableLight = false, bCapture = false;
			for (const UActorComponent* Component : OrderedComponents(*Actor))
			{
				if (Component->IsEditorOnly())
				{
					continue;
				}
				if (const UPrimitiveComponent* Primitive = Cast<UPrimitiveComponent>(Component); Primitive != nullptr && Primitive->BodyInstance.bSimulatePhysics)
				{
					bSimulates = true;
					++Totals.SimulatingBodies;
				}
				if (const UMeshComponent* Mesh = Cast<UMeshComponent>(Component))
				{
					FMeshFacts Facts;
					if (!LevelAuditMeshFacts(*Mesh, Facts))
					{
						LevelAuditAdd(TEXT("level.missing-mesh"), 1, Target, {}, Out);
						continue;
					}
					++Totals.MeshComponents;
					Totals.StaticMeshComponents += Mesh->Mobility != EComponentMobility::Movable ? 1 : 0;
					bMovableMesh |= Mesh->IsA<UStaticMeshComponent>() && Mesh->Mobility == EComponentMobility::Movable;
					const UInstancedStaticMeshComponent* Instanced = Cast<UInstancedStaticMeshComponent>(Mesh);
					Totals.Triangles += Facts.bNanite ? 0 : Facts.Triangles * (Instanced != nullptr ? Instanced->GetInstanceCount() : 1);
					for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
					{
						if (const UMaterialInterface* Material = Mesh->GetMaterial(Slot))
						{
							Materials.Add(Material);
							const EBlendMode Blend = Material->GetBlendMode();
							Totals.TranslucentSlots += Blend != BLEND_Opaque && Blend != BLEND_Masked ? 1 : 0;
						}
					}
					AuditMesh(Facts, Target, Out);
				}
				else if (const ULightComponentBase* Light = Cast<ULightComponentBase>(Component))
				{
					if (const UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(Light); Sun != nullptr && Sun->CastShadows)
					{
						Cascades = FMath::Max(Cascades, Sun->DynamicShadowCascades);
					}
					if (Light->Mobility != EComponentMobility::Movable)
					{
						++Totals.BakedLights;
						continue;
					}
					++Totals.MovableLights;
					Totals.ShadowedMovableLights += Light->CastShadows ? 1 : 0;
					if (!bMovableLight)
					{
						LevelAuditAdd(TEXT("light.movable"), 1, Target, { LevelAuditLightKind(*Light), Light->CastShadows ? TEXT("on") : TEXT("off") }, Out);
					}
					bMovableLight = true;
				}
				else if (const USceneCaptureComponent* Capture = Cast<USceneCaptureComponent>(Component))
				{
					if (Capture->bCaptureEveryFrame && !bCapture)
					{
						bCapture = true;
						LevelAuditAdd(TEXT("render.capture-every-frame"), 1, Target, { Capture->IsA<UPlanarReflectionComponent>() ? TEXT("planar reflection") : TEXT("scene capture") }, Out);
					}
				}
				else if (Component->IsA<UFXSystemComponent>())
				{
					++Totals.ParticleSystems;
				}
			}
			LevelAuditAdd(TEXT("mesh.movable"), bMovableMesh && !bSimulates && !bMayMove ? 1 : 0, Target, {}, Out);
		}

		Totals.DistinctMaterials = Materials.Num();
		Totals.bLightingUnbuilt = World.NumLightingUnbuiltObjects > 0 && LevelAuditSetting(TEXT("r.AllowStaticLighting")) != 0;
		AuditTotals(Totals, World.GetMapName(), Out);
		AuditRenderSettings({ LevelAuditSetting(TEXT("r.MobileHDR")) != 0, LevelAuditSetting(TEXT("r.DynamicGlobalIlluminationMethod")),
			LevelAuditSetting(TEXT("r.Shadow.Virtual.Enable")) != 0, FMath::Min(Cascades, LevelAuditSetting(TEXT("r.Shadow.CSM.MaxCascades"))) }, Out);

		OutStats = MakeShared<FJsonObject>();
		OutStats->SetNumberField(TEXT("levelTriangles"), double(Totals.Triangles));
		OutStats->SetNumberField(TEXT("meshComponents"), Totals.MeshComponents);
		OutStats->SetNumberField(TEXT("staticMeshComponents"), Totals.StaticMeshComponents);
		OutStats->SetNumberField(TEXT("movableLights"), Totals.MovableLights);
		OutStats->SetNumberField(TEXT("shadowedMovableLights"), Totals.ShadowedMovableLights);
		OutStats->SetNumberField(TEXT("distinctMaterials"), Totals.DistinctMaterials);
		OutStats->SetNumberField(TEXT("translucentMaterialSlots"), Totals.TranslucentSlots);
		OutStats->SetNumberField(TEXT("simulatingBodies"), Totals.SimulatingBodies);
		OutStats->SetNumberField(TEXT("particleSystems"), Totals.ParticleSystems);
		OutStats->SetBoolField(TEXT("lightingNeedsRebuild"), Totals.bLightingUnbuilt);
		return Out;
	}
}
