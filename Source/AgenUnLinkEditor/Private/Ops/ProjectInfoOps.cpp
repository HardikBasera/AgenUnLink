#include "Ops/OpsCommon.h"
#include "AgenUnLinkPaths.h"
#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Bridge/CompileWatcher.h"
#include "Bridge/LogCapture.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/RendererSettings.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "IContentBrowserSingleton.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/App.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/EngineVersion.h"
#include "Misc/PackageName.h"
#include "Ops/ObjectResolver.h"
#include "Ops/PropertyReader.h"

namespace AgenUnLink::Ops
{
	FAgenResult GetProjectInfo(const FJsonObject& Params)
	{
		check(IsInGameThread());
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("engineVersion"), FEngineVersion::Current().ToString(EVersionComponent::Patch));
		Data->SetStringField(TEXT("projectPath"), ProjectRoot());
		Data->SetStringField(TEXT("projectName"), FApp::GetProjectName());
		FString Company;
		GConfig->GetString(TEXT("/Script/EngineSettings.GeneralProjectSettings"), TEXT("CompanyName"), Company, GGameIni);
		Data->SetStringField(TEXT("companyName"), Company);
		Data->SetStringField(TEXT("platform"), FPlatformProperties::IniPlatformName());

		const TSharedRef<FJsonObject> Renderer = MakeShared<FJsonObject>();
		const URendererSettings* Settings = GetDefault<URendererSettings>();
		const TPair<const TCHAR*, const TCHAR*> Fields[] = {
			{ TEXT("mobileHDR"), TEXT("bMobilePostProcessing") }, { TEXT("dynamicGI"), TEXT("DynamicGlobalIllumination") }, { TEXT("reflectionMethod"), TEXT("Reflections") },
			{ TEXT("shadowMapMethod"), TEXT("ShadowMapMethod") }, { TEXT("antiAliasing"), TEXT("DefaultFeatureAntiAliasing") } };
		for (const TPair<const TCHAR*, const TCHAR*>& Field : Fields)
		{
			const FProperty* Property = Settings->GetClass()->FindPropertyByName(Field.Value);
			Renderer->SetField(Field.Key, Property != nullptr ? ReadProperty(Settings, Property, 0) : StaticCastSharedRef<FJsonValue>(MakeShared<FJsonValueNull>()));
		}
		Data->SetObjectField(TEXT("renderer"), Renderer);

		TArray<TSharedPtr<FJsonValue>> Levels;
		FString Active;
		if (const UWorld* World = EditorWorld())
		{
			Active = FPackageName::GetShortName(World->GetOutermost()->GetName());
			const auto Add = [&Levels](const UPackage* Package, const FString& Name, bool bActive)
			{
				const TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
				Item->SetStringField(TEXT("name"), FPackageName::GetShortName(Name));
				Item->SetField(TEXT("path"), JsonTextOrNull(FPackageName::IsTempPackage(Name) ? FString() : Name));
				Item->SetBoolField(TEXT("isActive"), bActive);
				Item->SetBoolField(TEXT("isLoaded"), Package != nullptr);
				Item->SetBoolField(TEXT("isDirty"), Package != nullptr && Package->IsDirty());
				Levels.Add(MakeShared<FJsonValueObject>(Item));
			};
			for (const ULevel* Level : World->GetLevels())
			{
				if (Level != nullptr)
				{
					Add(Level->GetOutermost(), Level->GetOutermost()->GetName(), Level == World->GetCurrentLevel());
				}
			}
			for (const ULevelStreaming* Streaming : World->GetStreamingLevels())
			{
				if (Streaming != nullptr && Streaming->GetLoadedLevel() == nullptr)
				{
					Add(nullptr, Streaming->GetWorldAssetPackageName(), false);
				}
			}
		}
		Data->SetField(TEXT("activeLevel"), JsonTextOrNull(Active));
		Data->SetArrayField(TEXT("levels"), MoveTemp(Levels));
		Data->SetBoolField(TEXT("isPlaying"), GEditor != nullptr && GEditor->PlayWorld != nullptr);
		Data->SetBoolField(TEXT("isCompiling"), FAgenCompileWatcher::IsCompiling());
		return Ok(Data);
	}

	FAgenResult ReadOutputLog(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error, Type;
		if (!ReadStringParam(Params, TEXT("type"), Type, Error))
		{
			return Fail(Error);
		}
		Type = Type.IsEmpty() ? TEXT("all") : Type;
		if (Type != TEXT("all") && Type != TEXT("error") && Type != TEXT("warning") && Type != TEXT("log"))
		{
			return Fail(TEXT("type must be all, error, warning, or log"));
		}
		TArray<TSharedPtr<FJsonValue>> Entries;
		for (const FAgenLogEntry& Entry : FAgenLogCapture::Get().Snapshot(Type, ReadIntParam(Params, TEXT("max"), 50, 1, 500)))
		{
			const TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
			Item->SetStringField(TEXT("type"), Entry.Type);
			Item->SetStringField(TEXT("category"), Entry.Category);
			Item->SetStringField(TEXT("message"), Entry.Message);
			Entries.Add(MakeShared<FJsonValueObject>(Item));
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetNumberField(TEXT("count"), Entries.Num());
		Data->SetArrayField(TEXT("entries"), MoveTemp(Entries));
		return Ok(Data);
	}

	FAgenResult GetCompileErrors(const FJsonObject& Params)
	{
		check(IsInGameThread());
		int32 Errors = 0;
		TArray<TSharedPtr<FJsonValue>> Messages;
		for (const FAgenCompileMessage& Message : FAgenCompileWatcher::Get().AllMessages())
		{
			Errors += Message.Type == TEXT("Error") ? 1 : 0;
			const TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
			Item->SetStringField(TEXT("type"), Message.Type);
			Item->SetStringField(TEXT("message"), Message.Message);
			Item->SetStringField(TEXT("file"), Message.File);
			Item->SetNumberField(TEXT("line"), Message.Line);
			Messages.Add(MakeShared<FJsonValueObject>(Item));
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetBoolField(TEXT("isCompiling"), FAgenCompileWatcher::IsCompiling());
		Data->SetNumberField(TEXT("errorCount"), Errors);
		Data->SetNumberField(TEXT("warningCount"), Messages.Num() - Errors);
		Data->SetArrayField(TEXT("messages"), MoveTemp(Messages));
		return Ok(Data);
	}

	FAgenResult GetSelection(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Kind;
		const UWorld* World = ReadWorld(Kind);
		TArray<TSharedPtr<FJsonValue>> Objects;
		for (FSelectionIterator It(GEditor->GetSelectedActorIterator()); It; ++It)
		{
			const AActor* Actor = Cast<AActor>(*It);
			if (IsValid(Actor) && Actor->GetWorld() == World)
			{
				Objects.Add(MakeShared<FJsonValueObject>(ActorIdentity(*Actor)));
			}
		}
		if (FContentBrowserModule* Browser = FModuleManager::GetModulePtr<FContentBrowserModule>(TEXT("ContentBrowser")))
		{
			TArray<FAssetData> Assets;
			Browser->Get().GetSelectedAssets(Assets);
			for (const FAssetData& Asset : Assets)
			{
				const TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
				Item->SetStringField(TEXT("name"), Asset.AssetName.ToString());
				Item->SetStringField(TEXT("class"), Asset.AssetClassPath.GetAssetName().ToString());
				Item->SetStringField(TEXT("objectPath"), Asset.GetObjectPathString());
				Objects.Add(MakeShared<FJsonValueObject>(Item));
			}
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetStringField(TEXT("world"), Kind);
		Data->SetField(TEXT("activeObject"), JsonTextOrNull(Objects.IsEmpty() ? FString() : Objects[0]->AsObject()->GetStringField(TEXT("name"))));
		Data->SetNumberField(TEXT("count"), Objects.Num());
		Data->SetArrayField(TEXT("objects"), MoveTemp(Objects));
		return Ok(Data);
	}

	FAgenResult FindAssets(const FJsonObject& Params)
	{
		check(IsInGameThread());
		FString Error, Query;
		if (!ReadStringParam(Params, TEXT("query"), Query, Error))
		{
			return Fail(Error);
		}
		if (Query.TrimStartAndEnd().IsEmpty())
		{
			return Fail(TEXT("agen_find_assets requires query"));
		}
		const int32 Max = ReadIntParam(Params, TEXT("max"), 100, 1, 500);

		FARFilter Filter;
		Filter.bRecursivePaths = true;
		Filter.bRecursiveClasses = true;
		TArray<FString> Words, Tokens;
		Query.ParseIntoArrayWS(Tokens);
		for (const FString& Token : Tokens)
		{
			if (Token.StartsWith(TEXT("class:")))
			{
				const UClass* Class = ResolveClass(Token.Mid(6), nullptr, Error);
				if (Class == nullptr)
				{
					return Fail(Error);
				}
				Filter.ClassPaths.Add(Class->GetClassPathName());
			}
			else if (Token.StartsWith(TEXT("path:")))
			{
				FString Path = Token.Mid(5);
				Path.RemoveFromEnd(TEXT("/"));
				if (!Path.StartsWith(TEXT("/")))
				{
					return Fail(FString::Printf(TEXT("invalid folder '%s' (expected '/Game/Folder')"), *Path));
				}
				Filter.PackagePaths.Add(*Path);
			}
			else
			{
				Words.Add(Token);
			}
		}
		if (Filter.PackagePaths.IsEmpty())
		{
			Filter.PackagePaths.Add(TEXT("/Game"));
			for (const TSharedRef<IPlugin>& Plugin : IPluginManager::Get().GetEnabledPluginsWithContent())
			{
				if (Plugin->GetLoadedFrom() == EPluginLoadedFrom::Project)
				{
					FString Mount = Plugin->GetMountedAssetPath();
					Mount.RemoveFromEnd(TEXT("/"));
					Filter.PackagePaths.Add(*Mount);
				}
			}
		}

		TArray<FAssetData> Assets;
		IAssetRegistry::GetChecked().GetAssets(Filter, Assets);
		Assets.RemoveAll([&Words](const FAssetData& Asset)
		{
			const FString Name = Asset.AssetName.ToString();
			return Words.ContainsByPredicate([&Name](const FString& Word) { return !Name.Contains(Word, ESearchCase::IgnoreCase); });
		});
		Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.GetObjectPathString() < B.GetObjectPathString(); });
		TArray<TSharedPtr<FJsonValue>> Items;
		for (int32 Index = 0; Index < FMath::Min(Assets.Num(), Max); ++Index)
		{
			const TSharedRef<FJsonObject> Item = MakeShared<FJsonObject>();
			Item->SetStringField(TEXT("objectPath"), Assets[Index].GetObjectPathString());
			Item->SetStringField(TEXT("class"), Assets[Index].AssetClassPath.GetAssetName().ToString());
			Items.Add(MakeShared<FJsonValueObject>(Item));
		}
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		Data->SetNumberField(TEXT("total"), Assets.Num());
		Data->SetNumberField(TEXT("returned"), Items.Num());
		Data->SetArrayField(TEXT("assets"), MoveTemp(Items));
		return Ok(Data);
	}
}
