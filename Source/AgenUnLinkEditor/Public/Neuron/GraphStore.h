#pragma once

#include "Async/Future.h"
#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "Neuron/GraphBuilder.h"
#include "Neuron/GraphQuery.h"

struct FAssetData;

namespace AgenUnLink
{
	/** The project graph of this editor: kept in a file, built again on request in the background. Game thread. */
	class AGENUNLINKEDITOR_API FGraphStore
	{
	public:
		static FGraphStore& Get();
		/** Tests put their own store here for as long as they run. */
		static FGraphStore* ForTests;

		/** CacheFile empty = the project's own. */
		explicit FGraphStore(const FString& CacheFile = FString());
		~FGraphStore();
		UE_NONCOPYABLE(FGraphStore);

		/** Watches the assets, to know when the graph is out of date. */
		void Startup();
		/** Stops a build and waits for its thread. */
		void Shutdown();

		/** The last graph, read from the file the first time. Null when none was built yet. Valid until the next OnChanged. */
		const FProjectGraph* Graph();
		const FGraphNames& Names() const { return SystemNames; }

		/** Starts a build and returns at once. False when one is running. */
		bool RequestRebuild();
		bool IsBuilding() const { return Phase != EPhase::Idle; }
		const TCHAR* Stage() const;
		float Fraction() const;
		/** True when assets or code changed since the graph was built. */
		bool IsStale() const { return bStale; }

		/** Folders under /Game that the graph is limited to; empty = everything. Remembered per project and user. */
		const TArray<FString>& Folders() const { return Source.Folders; }
		/** Builds again when they are others than before. */
		void SetFolders(const TArray<FString>& Folders);

		/** See NameGraphSystems. Saves the names. */
		int32 NameSystems(TConstArrayView<FString> Ids, TConstArrayView<FString> Names);

		/** A step of the build; called by itself. */
		void Tick();

		/** What to read; tests change it. */
		FGraphInput Source;
		/** The graph, its state or its names changed. */
		FSimpleMulticastDelegate OnChanged;

	private:
		enum class EPhase : uint8 { Idle, WaitForAssets, Reading };

		void NoteAsset(const FAssetData& Asset);
		void NotePackage(const FString& Name);
		void NoteStale();
		bool Save(const FString& Text) const;

		FString CacheFile;
		TSharedPtr<FProjectGraph> Current;
		FGraphNames SystemNames;
		bool bTriedFile = false;
		bool bStale = false;
		bool bChangedWhileBuilding = false;
		bool bAgain = false;	// the folders changed during a build
		EPhase Phase = EPhase::Idle;
		TSharedPtr<FGraphProgress, ESPMode::ThreadSafe> Progress;
		TFuture<TSharedPtr<FProjectGraph>> Result;
		FTSTicker::FDelegateHandle Ticker;
		TArray<TFunction<void()>> Unwatch;
	};
}
