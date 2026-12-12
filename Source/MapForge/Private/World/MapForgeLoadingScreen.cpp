#include "World/MapForgeLoadingScreen.h"

#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MapForgeLoadingScreen"

TSharedRef<SWidget> UMapForgeLoadingScreen::RebuildWidget()
{
	return SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FLinearColor::Black)
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(48.f))
		[
			SNew(STextBlock)
			.Text(LOCTEXT("Loading", "Loading..."))
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 28))
			.ColorAndOpacity(FLinearColor(0.8f, 0.8f, 0.8f))
		];
}

#undef LOCTEXT_NAMESPACE
