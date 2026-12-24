#pragma once

#include "CoreMinimal.h"

class AActor;
class FJsonObject;
struct FAssetData;

namespace AgenUnLink
{
	/**
	 * Turns files, pictures and Unreal objects into message attachments: {name, kind, path} with kind image, pdf or file and
	 * a path relative to the project, or {name, kind: "unreal", text}. What lies outside the project is copied into it
	 * first, so the AI only ever works on a copy. Functions with OutError return null and a text for the user on failure.
	 */
	class AGENUNLINKEDITOR_API FChatAttachments
	{
	public:
		static constexpr int32 MaxCount = 10;
		static constexpr int64 MaxBytes = 20 * 1024 * 1024;

		/** Both absolute. Copies go to DataDir/attachments. */
		FChatAttachments(const FString& InProjectRoot, const FString& InDataDir);

		TSharedPtr<FJsonObject> FromFile(const FString& Path, FString& OutError) const;
		TSharedPtr<FJsonObject> FromPicture(TConstArrayView64<uint8> Png, const FString& Name, FString& OutError) const;
		/** What the level viewport shows. Game thread. */
		TSharedPtr<FJsonObject> FromLevelView(FString& OutError) const;
		static TSharedRef<FJsonObject> FromActor(const AActor& Actor);
		static TSharedRef<FJsonObject> FromAsset(const FAssetData& Asset);

		/** Copies from old chats would otherwise pile up unseen. */
		void DeleteOlderThan(const FTimespan& Age) const;

	private:
		FString NewPath(const FString& Name) const;

		FString Root;
		FString Folder;
	};

	/** The text of a Word document (.docx). False when it is not one. Pure. */
	AGENUNLINKEDITOR_API bool DocxText(TConstArrayView<uint8> File, FString& OutText);
	/** An uncompressed 24 or 32 bit Windows bitmap, as the clipboard holds it, as PNG. Empty when it is something else. Pure. */
	AGENUNLINKEDITOR_API TArray64<uint8> DibToPng(TConstArrayView64<uint8> Dib);

	/** Whether the clipboard holds files or a picture, and no text: Word puts a picture next to the text one copies. */
	AGENUNLINKEDITOR_API bool ClipboardHasAttachment();
	/** Files, or else a picture as PNG. Both empty when it can't be read. */
	AGENUNLINKEDITOR_API void ReadClipboardAttachment(TArray<FString>& OutFiles, TArray64<uint8>& OutPng);
}
