#include "UI/UiFont.h"

#include "Fonts/CompositeFont.h"
#include "HAL/FileManager.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"

namespace AgenUnLink
{
	namespace
	{
		TSharedPtr<const FCompositeFont> UiFontMake()
		{
			struct FSource { const TCHAR* File; const TCHAR* Bold; TArray<FInt32Range> Ranges; };
			const auto Range = [](int32 First, int32 Last) { return FInt32Range(FInt32Range::BoundsType::Inclusive(First), FInt32Range::BoundsType::Inclusive(Last)); };
			const FCompositeFont* const Engine = FCoreStyle::GetDefaultFontStyle("Regular", 10).GetCompositeFont();
			if (Engine == nullptr)
			{
				return nullptr;
			}
			const TSharedRef<FStandaloneCompositeFont> Result = MakeShared<FStandaloneCompositeFont>();
			static_cast<FCompositeFont&>(*Result) = *Engine;
			const FSource Sources[] = {
				{ TEXT("segoeui.ttf"), TEXT("segoeuib.ttf"), { Range(0x0590, 0x05FF), Range(0xFB1D, 0xFB4F) } },      // Hebrew
				{ TEXT("Nirmala.ttc"), nullptr, { Range(0x0900, 0x0DFF), Range(0xA8E0, 0xA8FF) } },                   // India and Sri Lanka
				{ TEXT("Nirmala.ttf"), TEXT("NirmalaB.ttf"), { Range(0x0900, 0x0DFF), Range(0xA8E0, 0xA8FF) } },      // the same in Windows 10
				{ TEXT("LeelawUI.ttf"), TEXT("LeelaUIb.ttf"), { Range(0x0E00, 0x0EFF), Range(0x1780, 0x17FF) } },     // Thai, Lao, Khmer
				{ TEXT("himalaya.ttf"), nullptr, { Range(0x0F00, 0x0FFF) } },                                          // Tibetan
				{ TEXT("mmrtext.ttf"), TEXT("mmrtextb.ttf"), { Range(0x1000, 0x109F) } },                             // Burmese
			};
			const FString Folder = FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot")) / TEXT("Fonts");
			for (const FSource& Source : Sources)
			{
				if (IFileManager::Get().FileExists(*(Folder / Source.File)))
				{
					FCompositeSubFont& Added = Result->SubTypefaces.AddDefaulted_GetRef();
					Added.Typeface = FTypeface("Regular", Folder / Source.File, EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
					if (Source.Bold != nullptr && IFileManager::Get().FileExists(*(Folder / Source.Bold)))
					{
						Added.Typeface.AppendFont("Bold", Folder / Source.Bold, EFontHinting::Default, EFontLoadingPolicy::LazyLoad);
					}
					Added.CharacterRanges = Source.Ranges;
				}
			}
			return Result;
		}

		void UiFontUse(FSlateFontInfo& Font)
		{
			static const TSharedPtr<const FCompositeFont> Made = UiFontMake();
			if (Made.IsValid())
			{
				Font.CompositeFont = Made;
			}
		}
	}

	FSlateFontInfo UiFont(const ANSICHAR* Typeface, int32 Size)
	{
		FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle(Typeface, Size);
		UiFontUse(Font);
		return Font;
	}

	const FTextBlockStyle& UiTextStyle(FName Name)
	{
		static TMap<FName, TUniquePtr<FTextBlockStyle>> Styles;
		TUniquePtr<FTextBlockStyle>& Style = Styles.FindOrAdd(Name);
		if (!Style.IsValid())
		{
			Style = MakeUnique<FTextBlockStyle>(FAppStyle::GetWidgetStyle<FTextBlockStyle>(Name));
			UiFontUse(Style->Font);
		}
		return *Style;
	}
}
