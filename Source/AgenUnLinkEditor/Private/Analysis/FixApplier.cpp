#include "Analysis/FixApplier.h"
#include "Analysis/AuditRules.h"
#include "Analysis/FixTypes.h"
#include "Components/LightComponentBase.h"
#include "Components/LightComponent.h"
#include "Components/SceneCaptureComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "GameFramework/Actor.h"
#include "Ops/ObjectResolver.h"
#include "Ops/OpsCommon.h"
#include "Sound/SoundWave.h"

namespace AgenUnLink
{
	namespace
	{
		using FFixOutcome = TValueOrError<FString, FString>;   // what was done, or why not

		/** Changes one property the way the Details panel does, so that everything that depends on it follows. */
		void FixerEdit(UObject& Object, FName Property, TFunctionRef<void()> Change)
		{
			FProperty* Found = Object.GetClass()->FindPropertyByName(Property);
			Object.PreEditChange(Found);
			Change();
			FPropertyChangedEvent Event(Found, EPropertyChangeType::ValueSet);
			Object.PostEditChangeProperty(Event);
		}

		EComponentMobility::Type FixerMobility(const FString& Token)
		{
			return Token == TEXT("movable") ? EComponentMobility::Movable : Token == TEXT("stationary") ? EComponentMobility::Stationary : EComponentMobility::Static;
		}

		/** Components and, for a less mobile setting, what they hang on: a part cannot be less mobile than its parent. */
		FFixOutcome FixerSetMobility(AActor& Actor, TArray<USceneComponent*> Components, const FString& Token, FAgenEditScope& Scope)
		{
			const EComponentMobility::Type Wanted = FixerMobility(Token);
			if (Wanted != EComponentMobility::Movable)
			{
				for (int32 Index = 0; Index < Components.Num(); ++Index)
				{
					USceneComponent* Parent = Components[Index]->GetAttachParent();
					if (Parent == nullptr || Parent->Mobility <= Wanted)
					{
						continue;
					}
					if (Parent->GetOwner() != &Actor)
					{
						return MakeError(FString::Printf(TEXT("it is attached to '%s', which is more mobile; change that one first"), *ActorPath(*Parent->GetOwner())));
					}
					Components.AddUnique(Parent);
				}
			}
			else
			{
				for (int32 Index = 0; Index < Components.Num(); ++Index)
				{
					for (USceneComponent* Child : Components[Index]->GetAttachChildren())
					{
						if (Child != nullptr && Child->GetOwner() == &Actor)
						{
							Components.AddUnique(Child);
						}
					}
				}
			}
			for (USceneComponent* Component : Components)
			{
				Scope.Touch(Component);
				Component->SetMobility(Wanted);
			}
			return MakeValue(FString::Printf(TEXT("mobility set to %s on %d component(s)"), *Token, Components.Num()));
		}

		template <typename T>
		TArray<T*> FixerComponents(AActor& Actor)
		{
			TArray<T*> Out;
			for (UActorComponent* Component : OrderedComponents(Actor))
			{
				if (T* Match = Cast<T>(Component))
				{
					Out.Add(Match);
				}
			}
			return Out;
		}

		FFixOutcome FixerNone(const TCHAR* What)
		{
			return MakeError(FString::Printf(TEXT("the actor has no %s"), What));
		}

		FFixOutcome FixerLevel(UWorld& World, const FFixRequest& Fix, const FFixValue& Value)
		{
			FString Error;
			AActor* Actor = ResolveActor(&World, Fix.Target, Error);
			if (Actor == nullptr)
			{
				return MakeError(Error);
			}
			Error = LockedLevelError(*Actor);
			if (!Error.IsEmpty())
			{
				return MakeError(Error);
			}
			FAgenEditScope Scope(TEXT("AgenUnLink fix"));
			const auto Is = [&Fix](const TCHAR* Type) { return Fix.Type.Equals(Type, ESearchCase::CaseSensitive); };
			const TCHAR* OnOff = Value.bBool ? TEXT("on") : TEXT("off");
			FFixOutcome Out = MakeError(FString(TEXT("not supported")));
			if (Is(TEXT("set_mobility")))
			{
				const TArray<UStaticMeshComponent*> Meshes = FixerComponents<UStaticMeshComponent>(*Actor);
				Out = Meshes.IsEmpty() ? FixerNone(TEXT("static mesh component")) : FixerSetMobility(*Actor, TArray<USceneComponent*>(Meshes), Value.Token, Scope);
			}
			else if (Is(TEXT("set_light_mobility")))
			{
				const TArray<ULightComponentBase*> Lights = FixerComponents<ULightComponentBase>(*Actor);
				Out = Lights.IsEmpty() ? FixerNone(TEXT("light component")) : FixerSetMobility(*Actor, TArray<USceneComponent*>(Lights), Value.Token, Scope);
			}
			else if (Is(TEXT("set_capture_every_frame")))
			{
				const TArray<USceneCaptureComponent*> Captures = FixerComponents<USceneCaptureComponent>(*Actor);
				for (USceneCaptureComponent* Capture : Captures)
				{
					Scope.Touch(Capture);
					FixerEdit(*Capture, TEXT("bCaptureEveryFrame"), [&] { Capture->bCaptureEveryFrame = Value.bBool; });
				}
				Out = Captures.IsEmpty() ? FixerNone(TEXT("scene capture")) : FFixOutcome(MakeValue(FString::Printf(TEXT("capture every frame %s"), OnOff)));
			}
			else if (Is(TEXT("set_light_shadows")))
			{
				const TArray<ULightComponentBase*> Lights = FixerComponents<ULightComponentBase>(*Actor);
				for (ULightComponentBase* Light : Lights)
				{
					Scope.Touch(Light);
					FixerEdit(*Light, TEXT("CastShadows"), [&] { Light->CastShadows = Value.bBool; });
				}
				Out = Lights.IsEmpty() ? FixerNone(TEXT("light component")) : FFixOutcome(MakeValue(FString::Printf(TEXT("light shadows %s"), OnOff)));
			}
			else
			{
				const bool bShadow = Is(TEXT("set_shadow_casting"));
				if (!bShadow && Value.Number < 0.0f)
				{
					return MakeError(FString(TEXT("the distance must be 0 (no limit) or more, in centimetres")));
				}
				const TArray<UMeshComponent*> Meshes = FixerComponents<UMeshComponent>(*Actor);
				for (UMeshComponent* Mesh : Meshes)
				{
					Scope.Touch(Mesh);
					if (bShadow)
					{
						FixerEdit(*Mesh, TEXT("CastShadow"), [&] { Mesh->CastShadow = Value.bBool; });
					}
					else
					{
						FixerEdit(*Mesh, TEXT("LDMaxDrawDistance"), [&] { Mesh->LDMaxDrawDistance = Value.Number; });
					}
				}
				Out = Meshes.IsEmpty() ? FixerNone(TEXT("mesh component"))
					: FFixOutcome(MakeValue(bShadow ? FString::Printf(TEXT("shadow casting %s"), OnOff) : FString::Printf(TEXT("max draw distance set to %g cm"), Value.Number)));
			}
			if (Out.HasError())
			{
				Scope.Cancel();
			}
			return Out;
		}

		FFixOutcome FixerAsset(const FFixRequest& Fix, const FFixValue& Value)
		{
			FString Error;
			UObject* Asset = ResolveAsset(Fix.Target, Error);
			if (Asset == nullptr)
			{
				return MakeError(Error);
			}
			UPackage* Package = Asset->GetOutermost();
			if (!IsProjectPath(Package->GetName()))
			{
				return MakeError(FString(TEXT("only project content (under /Game/ or a project plugin) can be changed")));
			}
			if (Package->IsDirty())
			{
				return MakeError(FString(TEXT("the asset has unsaved changes, and this fix saves it; save or undo them first")));
			}
			const auto Is = [&Fix](const TCHAR* Type) { return Fix.Type.Equals(Type, ESearchCase::CaseSensitive); };
			UTexture2D* Texture = Cast<UTexture2D>(Asset);
			UStaticMesh* Mesh = Cast<UStaticMesh>(Asset);
			USoundWave* Sound = Cast<USoundWave>(Asset);
			const bool bForTexture = Fix.Type.StartsWith(TEXT("set_texture_"), ESearchCase::CaseSensitive);
			const bool bForMesh = Fix.Type.StartsWith(TEXT("set_mesh_"), ESearchCase::CaseSensitive);
			if (bForTexture ? Texture == nullptr : bForMesh ? Mesh == nullptr : Sound == nullptr)
			{
				return MakeError(FString::Printf(TEXT("the asset is a %s, not a %s"), *Asset->GetClass()->GetName(), bForTexture ? TEXT("texture") : bForMesh ? TEXT("static mesh") : TEXT("sound")));
			}

			FString Done;
			if (Is(TEXT("set_texture_max_size")))
			{
				if (!IsPowerOfTwo(Value.IntNumber) || Value.IntNumber < 32 || Value.IntNumber > 16384)
				{
					return MakeError(FString(TEXT("the size must be a power of two from 32 to 16384")));
				}
				FixerEdit(*Texture, TEXT("MaxTextureSize"), [&] { Texture->MaxTextureSize = Value.IntNumber; });
				Done = FString::Printf(TEXT("max texture size set to %d"), Value.IntNumber);
			}
			else if (Is(TEXT("set_texture_compression")))
			{
				FixerEdit(*Texture, TEXT("CompressionNone"), [&] { Texture->CompressionNone = false; });
				Done = TEXT("compression on");
			}
			else if (Is(TEXT("set_texture_mip_streaming")))
			{
				FixerEdit(*Texture, TEXT("NeverStream"), [&] { Texture->NeverStream = !Value.bBool; });
				Done = FString::Printf(TEXT("mip streaming %s"), Value.bBool ? TEXT("on") : TEXT("off"));
			}
			else if (Is(TEXT("set_mesh_cpu_access")))
			{
				FixerEdit(*Mesh, TEXT("bAllowCPUAccess"), [&] { Mesh->bAllowCPUAccess = Value.bBool; });
				Done = FString::Printf(TEXT("CPU access %s"), Value.bBool ? TEXT("on") : TEXT("off"));
			}
			else if (Is(TEXT("set_mesh_lod_group")))
			{
				TArray<FName> Groups;
				UStaticMesh::GetLODGroups(Groups);
				const FName Group(*Value.Token);
				if (!Groups.Contains(Group))
				{
					return MakeError(FString::Printf(TEXT("there is no LOD group '%s'; there are: %s"), *Value.Token, *FString::JoinBy(Groups, TEXT(", "), [](FName Name) { return Name.ToString(); })));
				}
				Mesh->SetLODGroup(Group);
				Done = FString::Printf(TEXT("LOD group set to %s"), *Group.ToString());
			}
			else
			{
				const ESoundWaveLoadingBehavior Behavior = Value.Token == TEXT("prime_on_load") ? ESoundWaveLoadingBehavior::PrimeOnLoad
					: Value.Token == TEXT("load_on_demand") ? ESoundWaveLoadingBehavior::LoadOnDemand : ESoundWaveLoadingBehavior::RetainOnLoad;
				const FEnumProperty* Property = FindFProperty<FEnumProperty>(USoundWave::StaticClass(), TEXT("LoadingBehavior"));
				if (Property == nullptr)
				{
					return MakeError(FString(TEXT("this engine version has no loading behavior on sounds")));
				}
				FixerEdit(*Sound, TEXT("LoadingBehavior"), [&] { Property->GetUnderlyingProperty()->SetIntPropertyValue(Property->ContainerPtrToValuePtr<void>(Sound), int64(Behavior)); });
				Done = FString::Printf(TEXT("loading behavior set to %s"), *Value.Token);
			}
			Package->MarkPackageDirty();
			// No dialog may open: nobody is there to answer it.
			TGuardValue<bool> Quiet(GIsRunningUnattendedScript, true);
			return UEditorLoadingAndSavingUtils::SavePackages({ Package }, true) ? FFixOutcome(MakeValue(Done + TEXT(", saved")))
				: FFixOutcome(MakeError(Done + TEXT(", but the file could not be saved; it may be read-only or checked in")));
		}
	}

	TArray<FFixResult> ApplyFixes(UWorld& World, TConstArrayView<FFixRequest> Fixes, const FString& Source, const FString& LogDir, bool& bOutLevelDirty)
	{
		check(IsInGameThread());
		bOutLevelDirty = false;
		TArray<FFixResult> Out;
		for (const FFixRequest& Fix : Fixes)
		{
			FFixResult& Result = Out.AddDefaulted_GetRef();
			Result.Type = Fix.Type;
			Result.Target = Fix.Target;
			Result.bPermanent = IsPermanentFix(Fix.Type);
			FFixValue Value;
			if (!ResolveFixValue(Fix.Type, Fix.Value, Value, Result.Text))
			{
				continue;
			}
			if (Value.bUsedDefault && !Fix.Value.TrimStartAndEnd().IsEmpty())
			{
				Result.Text = FString::Printf(TEXT("'%s' is not a value for %s"), *Fix.Value, *Fix.Type);
				continue;
			}
			const FFixOutcome Outcome = Result.bPermanent ? FixerAsset(Fix, Value) : FixerLevel(World, Fix, Value);
			Result.bOk = Outcome.HasValue();
			Result.Text = Result.bOk ? Outcome.GetValue() : Outcome.GetError();
			bOutLevelDirty |= Result.bOk && !Result.bPermanent;
		}
		AppendAnalysisLog(LogDir, Source, Out, bOutLevelDirty, FDateTime::UtcNow());
		return Out;
	}
}
