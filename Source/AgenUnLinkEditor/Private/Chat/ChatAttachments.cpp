#include "Chat/ChatAttachments.h"

#include "AssetRegistry/AssetData.h"
#include "Bridge/CommandRegistry.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/Compression.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Ops/ObjectResolver.h"
#include "Ops/OpsCommon.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include <shellapi.h>
#include "Windows/HideWindowsPlatformTypes.h"

namespace AgenUnLink
{
	namespace
	{
		constexpr int64 ChatAttachMaxXml = 50 * 1024 * 1024;
		constexpr int32 ChatAttachMaxText = 2 * 1024 * 1024;
		constexpr int64 ChatAttachMaxClipboard = 200 * 1024 * 1024;

		TSharedRef<FJsonObject> ChatAttachItem(const FString& Name, const TCHAR* Kind, const TCHAR* Key, const FString& Value)
		{
			const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
			Out->SetStringField(TEXT("name"), Name);
			Out->SetStringField(TEXT("kind"), Kind);
			Out->SetStringField(Key, Value);
			return Out;
		}

		uint32 ChatAttachNumber(TConstArrayView<uint8> From, int64 At, int32 Bytes)
		{
			uint32 Out = 0;
			for (int32 Index = 0; Index < Bytes; ++Index)
			{
				Out |= uint32(From[int32(At + Index)]) << (8 * Index);
			}
			return Out;
		}

		/** One file out of a zip archive. */
		bool ChatAttachUnzip(TConstArrayView<uint8> Zip, const ANSICHAR* Name, TArray<uint8>& Out)
		{
			constexpr int32 EndBytes = 22, EntryBytes = 46, LocalBytes = 30;
			const int32 NameBytes = FCStringAnsi::Strlen(Name);
			int64 End = Zip.Num() - EndBytes;
			while (End >= 0 && End >= Zip.Num() - EndBytes - 65535 && ChatAttachNumber(Zip, End, 4) != 0x06054b50)
			{
				--End;
			}
			if (End < 0 || ChatAttachNumber(Zip, End, 4) != 0x06054b50)
			{
				return false;
			}
			int64 At = ChatAttachNumber(Zip, End + 16, 4);
			for (int32 Left = ChatAttachNumber(Zip, End + 10, 2); Left > 0; --Left)
			{
				if (At + EntryBytes > Zip.Num() || ChatAttachNumber(Zip, At, 4) != 0x02014b50)
				{
					return false;
				}
				const int32 Length = ChatAttachNumber(Zip, At + 28, 2);
				if (Length == NameBytes && At + EntryBytes + Length <= Zip.Num() && FMemory::Memcmp(Zip.GetData() + At + EntryBytes, Name, NameBytes) == 0)
				{
					const uint32 Method = ChatAttachNumber(Zip, At + 10, 2);
					const int64 Packed = ChatAttachNumber(Zip, At + 20, 4);
					const int64 Size = ChatAttachNumber(Zip, At + 24, 4);
					const int64 Local = ChatAttachNumber(Zip, At + 42, 4);
					if (Local + LocalBytes > Zip.Num() || ChatAttachNumber(Zip, Local, 4) != 0x04034b50 || Size > ChatAttachMaxXml)
					{
						return false;
					}
					const int64 Data = Local + LocalBytes + ChatAttachNumber(Zip, Local + 26, 2) + ChatAttachNumber(Zip, Local + 28, 2);
					if (Data + Packed > Zip.Num())
					{
						return false;
					}
					if (Method == 0 && Packed == Size)
					{
						Out = TArray<uint8>(Zip.GetData() + Data, int32(Size));
						return true;
					}
					Out.SetNumUninitialized(int32(Size));
					// Zip files hold deflate data without the zlib header: a negative window size says so.
					return Method == 8 && FCompression::UncompressMemory(NAME_Zlib, Out.GetData(), int32(Size), Zip.GetData() + Data, int32(Packed), COMPRESS_NoFlags, -15);
				}
				At += EntryBytes + Length + ChatAttachNumber(Zip, At + 30, 2) + ChatAttachNumber(Zip, At + 32, 2);
			}
			return false;
		}

		void ChatAttachXmlText(const FString& Xml, int32 From, int32 To, FString& Out)
		{
			for (int32 At = From; At < To; ++At)
			{
				if (Xml[At] != TEXT('&'))
				{
					Out.AppendChar(Xml[At]);
					continue;
				}
				int32 End = At + 1;
				while (End < To && End - At < 12 && Xml[End] != TEXT(';'))
				{
					++End;
				}
				const FString Name = Xml.Mid(At + 1, End - At - 1);
				if (End >= To || Xml[End] != TEXT(';'))
				{
					Out.AppendChar(TEXT('&'));
					continue;
				}
				if (Name == TEXT("lt")) { Out.AppendChar(TEXT('<')); }
				else if (Name == TEXT("gt")) { Out.AppendChar(TEXT('>')); }
				else if (Name == TEXT("amp")) { Out.AppendChar(TEXT('&')); }
				else if (Name == TEXT("quot")) { Out.AppendChar(TEXT('"')); }
				else if (Name == TEXT("apos")) { Out.AppendChar(TEXT('\'')); }
				else if (Name.StartsWith(TEXT("#")))
				{
					const uint32 Code = Name.StartsWith(TEXT("#x")) ? FParse::HexNumber(*Name.RightChop(2)) : uint32(FCString::Atoi(*Name.RightChop(1)));
					if (Code >= 0x20 && Code <= 0xFFFF)
					{
						Out.AppendChar(TCHAR(Code));
					}
				}
				At = End;
			}
		}

		/** The clipboard, open for as long as this lives. */
		struct FChatAttachClipboard
		{
			const bool bOpen = ::OpenClipboard(nullptr) != 0;
			~FChatAttachClipboard()
			{
				if (bOpen)
				{
					::CloseClipboard();
				}
			}
			static TArray64<uint8> Bytes(uint32 Format)
			{
				TArray64<uint8> Out;
				const HANDLE Handle = ::IsClipboardFormatAvailable(Format) ? ::GetClipboardData(Format) : nullptr;
				const int64 Size = Handle != nullptr ? int64(::GlobalSize(Handle)) : 0;
				if (Size > 0 && Size <= ChatAttachMaxClipboard)
				{
					if (const void* Data = ::GlobalLock(Handle))
					{
						Out.Append(static_cast<const uint8*>(Data), Size);
						::GlobalUnlock(Handle);
					}
				}
				return Out;
			}
			static uint32 PngFormat()
			{
				static const uint32 Format = ::RegisterClipboardFormatW(L"PNG");
				return Format;
			}
		};
	}

	FChatAttachments::FChatAttachments(const FString& InProjectRoot, const FString& InDataDir)
		: Root(FPaths::ConvertRelativePathToFull(InProjectRoot))
		, Folder(FPaths::ConvertRelativePathToFull(InDataDir / TEXT("attachments")))
	{
	}

	FString FChatAttachments::NewPath(const FString& Name) const
	{
		const FString Stamp = FDateTime::Now().ToString(TEXT("%Y%m%d-%H%M%S "));
		FString Path = Folder / Stamp + Name;
		for (int32 N = 2; FPaths::FileExists(Path); ++N)
		{
			Path = Folder / Stamp + FPaths::GetBaseFilename(Name) + FString::Printf(TEXT(" %d"), N) + FPaths::GetExtension(Name, true);
		}
		return Path;
	}

	TSharedPtr<FJsonObject> FChatAttachments::FromFile(const FString& Path, FString& OutError) const
	{
		FString Full = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeDirectoryName(Full);
		const FString Name = FPaths::GetCleanFilename(Full);
		if (FPaths::DirectoryExists(Full))
		{
			OutError = Name + TEXT(" is a folder. Add the files inside it instead.");
			return nullptr;
		}
		const int64 Size = IFileManager::Get().FileSize(*Full);
		if (Size < 0)
		{
			OutError = Name + TEXT(" couldn't be found.");
			return nullptr;
		}
		if (Size > MaxBytes)
		{
			OutError = Name + TEXT(" is too big. Each attachment can be up to 20 MB.");
			return nullptr;
		}
		const auto Relative = [this](FString Of) { FPaths::MakePathRelativeTo(Of, *(Root / TEXT(""))); return Of; };
		const FString Extension = FPaths::GetExtension(Name).ToLower();
		if (Extension == TEXT("docx"))
		{
			TArray<uint8> Bytes;
			FString Text;
			if (!FFileHelper::LoadFileToArray(Bytes, *Full, FILEREAD_AllowWrite) || !DocxText(Bytes, Text))
			{
				OutError = Name + TEXT(" couldn't be read as a Word document.");
				return nullptr;
			}
			const FString Copy = NewPath(Name + TEXT(".txt"));
			if (!FFileHelper::SaveStringToFile(Text, *Copy, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				OutError = Name + TEXT(" couldn't be copied into the project.");
				return nullptr;
			}
			return ChatAttachItem(Name, TEXT("file"), TEXT("path"), Relative(Copy));
		}

		static const TSet<FString> Pictures = { TEXT("png"), TEXT("jpg"), TEXT("jpeg"), TEXT("gif"), TEXT("webp") };
		const TCHAR* Kind = Pictures.Contains(Extension) ? TEXT("image") : Extension == TEXT("pdf") ? TEXT("pdf") : TEXT("file");
		if (!FPaths::IsUnderDirectory(Full, Root))
		{
			const FString Copy = NewPath(Name);
			if (IFileManager::Get().Copy(*Copy, *Full) != COPY_OK)
			{
				OutError = Name + TEXT(" couldn't be copied into the project.");
				return nullptr;
			}
			Full = Copy;
		}
		return ChatAttachItem(Name, Kind, TEXT("path"), Relative(Full));
	}

	TSharedPtr<FJsonObject> FChatAttachments::FromPicture(TConstArrayView64<uint8> Png, const FString& Name, FString& OutError) const
	{
		const FString Copy = NewPath(Name);
		if (Png.IsEmpty() || !FFileHelper::SaveArrayToFile(Png, *Copy))
		{
			OutError = TEXT("The picture couldn't be saved.");
			return nullptr;
		}
		return FromFile(Copy, OutError);
	}

	TSharedPtr<FJsonObject> FChatAttachments::FromLevelView(FString& OutError) const
	{
		FBridgeRequest Request;
		Request.Id = TEXT("chat");
		Request.Command = TEXT("capture_screenshot");
		TSharedPtr<FJsonObject> Answer;
		const TSharedPtr<FJsonObject>* Data = nullptr;
		FString Path;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FAgenCommandRegistry::Get().DispatchOnGameThread(Request)), Answer) || !Answer.IsValid()
			|| !Answer->TryGetObjectField(TEXT("data"), Data) || !(*Data)->TryGetStringField(TEXT("path"), Path))
		{
			OutError = TEXT("Open a level viewport first.");
			return nullptr;
		}
		TSharedPtr<FJsonObject> Out = FromFile(Path, OutError);
		if (Out.IsValid())
		{
			Out->SetStringField(TEXT("name"), TEXT("Level view.png"));
		}
		return Out;
	}

	TSharedRef<FJsonObject> FChatAttachments::FromActor(const AActor& Actor)
	{
		FString Path = Actor.GetActorLabel();
		for (const AActor* Parent = Actor.GetAttachParentActor(); Parent != nullptr; Parent = Parent->GetAttachParentActor())
		{
			Path = Parent->GetActorLabel() + TEXT("/") + Path;
		}
		const UWorld* World = Actor.GetWorld();
		return ChatAttachItem(Actor.GetActorLabel(), TEXT("unreal"), TEXT("text"), FString::Printf(TEXT("%s \"%s\" (id %s) in level %s"),
			*Actor.GetClass()->GetName(), *Path, *ActorId(Actor), World != nullptr ? *World->GetMapName() : TEXT("?")));
	}

	TSharedRef<FJsonObject> FChatAttachments::FromAsset(const FAssetData& Asset)
	{
		return ChatAttachItem(Asset.AssetName.ToString(), TEXT("unreal"), TEXT("text"), Asset.AssetClassPath.GetAssetName().ToString() + TEXT(" asset at ") + Asset.PackageName.ToString());
	}

	void FChatAttachments::DeleteOlderThan(const FTimespan& Age) const
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *(Folder / TEXT("*")), true, false);
		for (const FString& File : Files)
		{
			const FDateTime Written = IFileManager::Get().GetTimeStamp(*(Folder / File));
			if (Written != FDateTime::MinValue() && FDateTime::UtcNow() - Written > Age)
			{
				IFileManager::Get().Delete(*(Folder / File), false, true, true);
			}
		}
	}

	bool DocxText(TConstArrayView<uint8> File, FString& OutText)
	{
		TArray<uint8> Bytes;
		if (!ChatAttachUnzip(File, "word/document.xml", Bytes))
		{
			return false;
		}
		FString Xml;
		FFileHelper::BufferToString(Xml, Bytes.GetData(), Bytes.Num());
		OutText.Reset();
		bool bText = false;
		int32 At = 0;
		while (At < Xml.Len() && OutText.Len() < ChatAttachMaxText)
		{
			int32 Open = At;
			while (Open < Xml.Len() && Xml[Open] != TEXT('<'))
			{
				++Open;
			}
			if (bText)
			{
				ChatAttachXmlText(Xml, At, Open, OutText);
			}
			int32 Close = Open;
			while (Close < Xml.Len() && Xml[Close] != TEXT('>'))
			{
				++Close;
			}
			if (Close >= Xml.Len())
			{
				break;
			}
			const bool bEnd = Xml[Open + 1] == TEXT('/');
			const bool bEmpty = Xml[Close - 1] == TEXT('/');
			int32 NameEnd = Open + (bEnd ? 2 : 1);
			int32 NameStart = NameEnd;
			while (NameEnd < Close && !FChar::IsWhitespace(Xml[NameEnd]) && Xml[NameEnd] != TEXT('/'))
			{
				if (Xml[NameEnd++] == TEXT(':'))
				{
					NameStart = NameEnd;
				}
			}
			const FStringView Name(*Xml + NameStart, NameEnd - NameStart);
			bText = !bEnd && !bEmpty && Name.Equals(TEXTVIEW("t"));
			if (bEnd && Name.Equals(TEXTVIEW("p")) || !bEnd && Name.Equals(TEXTVIEW("br")))
			{
				OutText.AppendChar(TEXT('\n'));
			}
			else if (!bEnd && Name.Equals(TEXTVIEW("tab")))
			{
				OutText.AppendChar(TEXT('\t'));
			}
			At = Close + 1;
		}
		OutText.TrimStartAndEndInline();
		return true;
	}

	TArray64<uint8> DibToPng(TConstArrayView64<uint8> Dib)
	{
		TArray64<uint8> Png;
		BITMAPINFOHEADER Header;
		if (Dib.Num() < int64(sizeof(Header)))
		{
			return Png;
		}
		FMemory::Memcpy(&Header, Dib.GetData(), sizeof(Header));
		const bool bTopDown = Header.biHeight < 0;
		const int64 Width = Header.biWidth, Height = FMath::Abs(int64(Header.biHeight)), Bits = Header.biBitCount;
		if (Header.biSize < sizeof(Header) || Header.biSize > 1024 || Width <= 0 || Height <= 0 || Width > 16384 || Height > 16384 || (Bits != 24 && Bits != 32)
			|| (Header.biCompression != BI_RGB && Header.biCompression != BI_BITFIELDS))
		{
			return Png;
		}
		const int64 Start = Header.biSize + (Header.biCompression == BI_BITFIELDS && Header.biSize == sizeof(Header) ? 12 : 0);
		const int64 Stride = (Width * Bits + 31) / 32 * 4;
		if (Start + Stride * Height > Dib.Num())
		{
			return Png;
		}
		TArray<FColor> Pixels;
		Pixels.SetNumUninitialized(int32(Width * Height));
		for (int64 Y = 0; Y < Height; ++Y)
		{
			const uint8* Row = Dib.GetData() + Start + (bTopDown ? Y : Height - 1 - Y) * Stride;
			for (int64 X = 0; X < Width; ++X, Row += Bits / 8)
			{
				Pixels[int32(Y * Width + X)] = FColor(Row[2], Row[1], Row[0], 255);   // the fourth byte is usually junk
			}
		}
		FImageUtils::PNGCompressImageArray(int32(Width), int32(Height), Pixels, Png);
		return Png;
	}

	bool ClipboardHasAttachment()
	{
		return !::IsClipboardFormatAvailable(CF_UNICODETEXT)
			&& (::IsClipboardFormatAvailable(CF_HDROP) || ::IsClipboardFormatAvailable(CF_DIB) || ::IsClipboardFormatAvailable(FChatAttachClipboard::PngFormat()));
	}

	void ReadClipboardAttachment(TArray<FString>& OutFiles, TArray64<uint8>& OutPng)
	{
		OutFiles.Reset();
		OutPng.Reset();
		const FChatAttachClipboard Clipboard;
		if (!Clipboard.bOpen || !ClipboardHasAttachment())
		{
			return;
		}
		if (const HDROP Drop = ::IsClipboardFormatAvailable(CF_HDROP) ? static_cast<HDROP>(::GetClipboardData(CF_HDROP)) : nullptr)
		{
			const uint32 Count = ::DragQueryFileW(Drop, 0xFFFFFFFF, nullptr, 0);
			for (uint32 Index = 0; Index < Count; ++Index)
			{
				TArray<WCHAR> Name;
				Name.SetNumZeroed(::DragQueryFileW(Drop, Index, nullptr, 0) + 1);
				if (::DragQueryFileW(Drop, Index, Name.GetData(), Name.Num()) > 0)
				{
					OutFiles.Add(Name.GetData());
				}
			}
			return;
		}
		OutPng = FChatAttachClipboard::Bytes(FChatAttachClipboard::PngFormat());
		if (OutPng.IsEmpty())
		{
			OutPng = DibToPng(FChatAttachClipboard::Bytes(CF_DIB));
		}
	}
}
