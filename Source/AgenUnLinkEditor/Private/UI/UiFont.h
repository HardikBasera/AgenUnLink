#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Styling/SlateTypes.h"

namespace AgenUnLink
{
	/** The editor's font with fonts of Windows for scripts it has none for, such as Hebrew, Tamil or Bengali. Typeface: "Regular", "Bold", "Italic", "Mono" and so on. */
	FSlateFontInfo UiFont(const ANSICHAR* Typeface, int32 Size);
	/** A text style of the editor, such as "SmallText", with that font. */
	const FTextBlockStyle& UiTextStyle(FName Name);
}
