#include "Analysis/Auditors.h"
#include "Analysis/AuditRules.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Dom/JsonObject.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "Ops/ObjectResolver.h"
#include "Sound/SoundWave.h"

namespace AgenUnLink
{
	namespace
	{
		void AssetAuditAdd(const TCHAR* RuleId, int64 Value, const FString& Target, TArray<FString> Args, TArray<FAuditFinding>& Out)
		{
			const FRuleSpec* Rule = FindRule(RuleId);
			check(Rule != nullptr);
			const EAuditSeverity Severity = EvaluateRule(*Rule, Value);
			if (Severity != EAuditSeverity::None)
			{
				Out.Add(MakeFinding(*Rule, Severity, Target, Args));
			}
		}
	}

	bool AuditAsset(const UObject& Asset, const FString& Target, TArray<FAuditFinding>& Out)
	{
		if (const UTexture2D* Texture = Cast<UTexture2D>(&Asset))
		{
			const int32 Width = int32(Texture->Source.GetSizeX());
			const int32 Height = int32(Texture->Source.GetSizeY());
			const int32 Limit = Texture->MaxTextureSize > 0 ? Texture->MaxTextureSize : MAX_int32;
			const int32 Largest = FMath::Min(FMath::Max(Width, Height), Limit);
			const bool bUi = Texture->LODGroup == TEXTUREGROUP_UI;
			AssetAuditAdd(TEXT("tex.large"), Largest, Target, { LexToString(Largest) }, Out);
			AssetAuditAdd(TEXT("tex.uncompressed"), Texture->CompressionNone && !bUi ? 1 : 0, Target, {}, Out);
			const bool bOdd = Width > 0 && Height > 0 && (!IsPowerOfTwo(Width) || !IsPowerOfTwo(Height)) && Texture->PowerOfTwoMode == ETexturePowerOfTwoSetting::None;
			AssetAuditAdd(TEXT("tex.npot"), bOdd && !bUi ? 1 : 0, Target, { LexToString(Width), LexToString(Height) }, Out);
			AssetAuditAdd(TEXT("tex.no-mip-streaming"), Texture->NeverStream && Texture->MipGenSettings != TMGS_NoMipmaps && !bOdd && !bUi ? 1 : 0, Target, {}, Out);
			return true;
		}
		if (const UStaticMesh* Mesh = Cast<UStaticMesh>(&Asset))
		{
			AssetAuditAdd(TEXT("mesh.cpu-access"), Mesh->bAllowCPUAccess ? 1 : 0, Target, {}, Out);
			return true;
		}
		if (const USoundWave* Sound = Cast<USoundWave>(&Asset))
		{
			const int64 Bytes = Sound->RawData.GetPayloadSize();
			if (Sound->GetLoadingBehavior(false) == ESoundWaveLoadingBehavior::ForceInline)
			{
				AssetAuditAdd(TEXT("audio.force-inline"), Bytes, Target, { FormatThousands(Bytes / 1024) }, Out);
			}
			return true;
		}
		return false;
	}

	TArray<FAuditFinding> AuditLevelAssets(const UWorld& World, TSharedPtr<FJsonObject>& OutStats)
	{
		TArray<FAuditFinding> Out;
		OutStats = MakeShared<FJsonObject>();
		const FString Level = World.GetOutermost()->GetName();
		if (FPackageName::IsTempPackage(Level) || !FPackageName::DoesPackageExist(Level))
		{
			OutStats->SetStringField(TEXT("note"), TEXT("The level has never been saved, so what it uses is not known. Save it, then run the asset audit again."));
			return Out;
		}

		const IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		TArray<FName> Open = { FName(Level) };
		for (const UPackage* Actor : World.PersistentLevel->GetLoadedExternalObjectPackages())
		{
			Open.Add(Actor->GetFName());   // one file per actor
		}
		TSet<FName> Seen(Open);
		int32 NumTextures = 0, NumMeshes = 0, NumSounds = 0;
		while (Open.Num() > 0)
		{
			const FName Package = Open.Pop(EAllowShrinking::No);
			TArray<FName> Uses;
			Registry.GetDependencies(Package, Uses, UE::AssetRegistry::EDependencyCategory::Package);
			for (const FName Used : Uses)
			{
				// Engine content is the same in every project, and nobody should change it.
				if (!Seen.Contains(Used) && IsProjectPath(Used.ToString()) && !FPackageName::IsScriptPackage(Used.ToString()))
				{
					Seen.Add(Used);
					Open.Add(Used);
				}
			}
			TArray<FAssetData> Assets;
			Registry.GetAssetsByPackageName(Package, Assets);
			for (const FAssetData& Data : Assets)
			{
				const UClass* Class = Data.GetClass();
				const bool bTexture = Class != nullptr && Class->IsChildOf<UTexture2D>();
				const bool bMesh = Class != nullptr && Class->IsChildOf<UStaticMesh>();
				const bool bSound = Class != nullptr && Class->IsChildOf<USoundWave>();
				const UObject* Asset = bTexture || bMesh || bSound ? Data.GetAsset() : nullptr;
				if (Asset != nullptr && AuditAsset(*Asset, Asset->GetPathName(), Out))
				{
					NumTextures += bTexture ? 1 : 0;
					NumMeshes += bMesh ? 1 : 0;
					NumSounds += bSound ? 1 : 0;
				}
			}
		}
		OutStats->SetNumberField(TEXT("texturesAudited"), NumTextures);
		OutStats->SetNumberField(TEXT("meshesAudited"), NumMeshes);
		OutStats->SetNumberField(TEXT("soundsAudited"), NumSounds);
		return Out;
	}
}
