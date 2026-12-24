#include "Neuron/GraphStore.h"

#include "AgenUnLinkLog.h"
#include "AgenUnLinkPaths.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace AgenUnLink
{
	namespace
	{
		const TCHAR* const GraphConfigSection = TEXT("AgenUnLink.Neuron");
		const TCHAR* const GraphConfigFolders = TEXT("Folders");
	}

	FGraphStore* FGraphStore::ForTests = nullptr;

	FGraphStore& FGraphStore::Get()
	{
		static FGraphStore Store;
		return ForTests != nullptr ? *ForTests : Store;
	}

	FGraphStore::FGraphStore(const FString& InCacheFile)
		: CacheFile(InCacheFile.IsEmpty() ? CacheDir() / TEXT("neuron-graph.json") : InCacheFile)
	{
		Source.ProjectDir = ProjectRoot();
		Source.SourceDir = Source.ProjectDir / TEXT("Source");
		if (InCacheFile.IsEmpty())
		{
			GConfig->GetArray(GraphConfigSection, GraphConfigFolders, Source.Folders, GEditorPerProjectIni);
		}
	}

	FGraphStore::~FGraphStore()
	{
		Shutdown();
	}

	void FGraphStore::Startup()
	{
		IAssetRegistry& Registry = IAssetRegistry::GetChecked();
		const FDelegateHandle Added = Registry.OnAssetAdded().AddRaw(this, &FGraphStore::NoteAsset);
		const FDelegateHandle Removed = Registry.OnAssetRemoved().AddRaw(this, &FGraphStore::NoteAsset);
		const FDelegateHandle Updated = Registry.OnAssetUpdatedOnDisk().AddRaw(this, &FGraphStore::NoteAsset);
		const FDelegateHandle Renamed = Registry.OnAssetRenamed().AddLambda([this](const FAssetData& Asset, const FString&) { NoteAsset(Asset); });
		const FDelegateHandle Reloaded = FCoreUObjectDelegates::ReloadCompleteDelegate.AddLambda([this](EReloadCompleteReason) { NoteStale(); });
		const FDelegateHandle Saved = UPackage::PackageSavedWithContextEvent.AddLambda([this](const FString&, UPackage* Package, FObjectPostSaveContext Context)
		{
			if ((Context.GetSaveFlags() & SAVE_FromAutosave) == 0)
			{
				NotePackage(Package->GetName());
			}
		});
		Unwatch.Add([Added, Removed, Updated, Renamed, Reloaded, Saved]
		{
			if (IAssetRegistry* const Still = IAssetRegistry::Get())
			{
				Still->OnAssetAdded().Remove(Added);
				Still->OnAssetRemoved().Remove(Removed);
				Still->OnAssetUpdatedOnDisk().Remove(Updated);
				Still->OnAssetRenamed().Remove(Renamed);
			}
			FCoreUObjectDelegates::ReloadCompleteDelegate.Remove(Reloaded);
			UPackage::PackageSavedWithContextEvent.Remove(Saved);
		});
	}

	void FGraphStore::Shutdown()
	{
		for (const TFunction<void()>& Stop : Unwatch)
		{
			Stop();
		}
		Unwatch.Reset();
		FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
		Ticker.Reset();
		if (Progress.IsValid())
		{
			Progress->bCancel = true;
		}
		if (Result.IsValid())
		{
			Result.Wait();
			Result.Reset();
		}
		Phase = EPhase::Idle;
	}

	void FGraphStore::NoteAsset(const FAssetData& Asset)
	{
		// While the editor starts, every asset is "added".
		if (!IAssetRegistry::GetChecked().IsLoadingAssets())
		{
			NotePackage(Asset.PackageName.ToString());
		}
	}

	void FGraphStore::NotePackage(const FString& Name)
	{
		// Actors with a file each are kept outside of the folder of their level.
		if (Source.IsInScope(Name) || Name.Contains(TEXT("/__External")))
		{
			NoteStale();
		}
	}

	void FGraphStore::NoteStale()
	{
		bChangedWhileBuilding = true;
		if (!bStale)
		{
			bStale = true;
			OnChanged.Broadcast();
		}
	}

	const FProjectGraph* FGraphStore::Graph()
	{
		if (!Current.IsValid() && !bTriedFile)
		{
			bTriedFile = true;
			FString Text;
			const TSharedPtr<FProjectGraph> Read = MakeShared<FProjectGraph>();
			if (FFileHelper::LoadFileToString(Text, *CacheFile) && LoadGraphText(Text, *Read, SystemNames))
			{
				Current = Read;
			}
		}
		return Current.Get();
	}

	const TCHAR* FGraphStore::Stage() const
	{
		return Phase == EPhase::WaitForAssets ? TEXT("Waiting until Unreal has listed the assets") : Phase == EPhase::Reading ? Progress->Stage.load() : TEXT("");
	}

	float FGraphStore::Fraction() const
	{
		return Phase == EPhase::Reading ? Progress->Fraction.load() : 0.0f;
	}

	bool FGraphStore::RequestRebuild()
	{
		if (IsBuilding())
		{
			return false;
		}
		Graph();	// for its names
		Phase = EPhase::WaitForAssets;
		bChangedWhileBuilding = false;
		Progress = MakeShared<FGraphProgress, ESPMode::ThreadSafe>();
		// The one before may be running right now, when the folders changed during its build.
		FTSTicker::RemoveTicker(Ticker);
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float) { Tick(); return IsBuilding(); }), 0.1f);
		OnChanged.Broadcast();
		return true;
	}

	void FGraphStore::Tick()
	{
		if (Phase == EPhase::WaitForAssets && !IAssetRegistry::GetChecked().IsLoadingAssets())
		{
			Phase = EPhase::Reading;
			Source.Classes = CollectGraphClasses(Source.SourceDir);
			Result = Async(EAsyncExecution::Thread, [Input = Source, Names = SystemNames, Shared = Progress, File = CacheFile]
			{
				const TSharedPtr<FProjectGraph> Built = MakeShared<FProjectGraph>(BuildProjectGraph(Input, *Shared));
				ApplyGraphNames(*Built, Names);
				return Built;
			});
		}
		if (Phase != EPhase::Reading || !Result.IsReady())
		{
			return;
		}
		Current = Result.Get();
		Result.Reset();
		ApplyGraphNames(*Current, SystemNames);	// with names given in the meantime
		bTriedFile = true;
		bStale = bChangedWhileBuilding;
		Phase = EPhase::Idle;
		Save(SaveGraphText(*Current, SystemNames));
		if (bAgain)
		{
			bAgain = false;
			RequestRebuild();
			return;
		}
		OnChanged.Broadcast();
	}

	void FGraphStore::SetFolders(const TArray<FString>& Folders)
	{
		if (Folders == Source.Folders)
		{
			return;
		}
		Source.Folders = Folders;
		if (this != ForTests)
		{
			GConfig->SetArray(GraphConfigSection, GraphConfigFolders, Folders, GEditorPerProjectIni);
			GConfig->Flush(false, GEditorPerProjectIni);
		}
		bAgain = !RequestRebuild();
	}

	int32 FGraphStore::NameSystems(TConstArrayView<FString> Ids, TConstArrayView<FString> Names)
	{
		if (Graph() == nullptr)
		{
			return 0;
		}
		const int32 Count = NameGraphSystems(*Current, SystemNames, Ids, Names);
		if (Count > 0)
		{
			Save(SaveGraphText(*Current, SystemNames));
			OnChanged.Broadcast();
		}
		return Count;
	}

	bool FGraphStore::Save(const FString& Text) const
	{
		// Renamed into place, so that a crash leaves the old file.
		const FString Part = CacheFile + TEXT(".tmp");
		const bool bSaved = FFileHelper::SaveStringToFile(Text, *Part, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) && IFileManager::Get().Move(*CacheFile, *Part);
		if (!bSaved)
		{
			UE_LOG(LogAgenUnLink, Warning, TEXT("The project graph could not be saved to '%s'. It is lost when the editor closes."), *CacheFile);
		}
		return bSaved;
	}
}
