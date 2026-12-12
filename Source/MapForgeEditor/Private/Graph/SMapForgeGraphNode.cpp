#include "Graph/SMapForgeGraphNode.h"

#include "Graph/MapForgeEdGraphNode.h"
#include "Styling/AppStyle.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMapForgeGraphNode"

void SMapForgeGraphNode::Construct(const FArguments& InArgs, UMapForgeEdGraphNode* InNode)
{
	GraphNode = InNode;
	SetCursor(EMouseCursor::CardinalCross);
	UpdateGraphNode();
}

void SMapForgeGraphNode::CreateBelowPinControls(TSharedPtr<SVerticalBox> MainBox)
{
	MainBox->AddSlot()
	.AutoHeight()
	.Padding(FMargin(10.f, 2.f, 10.f, 6.f))
	[
		SNew(STextBlock)
		.Text(this, &SMapForgeGraphNode::GetStatsText)
		.Visibility(this, &SMapForgeGraphNode::GetStatsVisibility)
		.Font(FAppStyle::GetFontStyle(TEXT("SmallFont")))
		.ColorAndOpacity(FLinearColor(0.75f, 0.75f, 0.75f))
		.AutoWrapText(true)
	];
}

FText SMapForgeGraphNode::GetStatsText() const
{
	const UMapForgeEdGraphNode* Node = Cast<UMapForgeEdGraphNode>(GraphNode);
	if (!Node || !Node->bHasRunStats)
	{
		return FText::GetEmpty();
	}
	FNumberFormattingOptions Format;
	Format.MinimumFractionalDigits = 2;
	Format.MaximumFractionalDigits = 2;
	const FText Time = FText::AsNumber(Node->LastMilliseconds, &Format);
	return Node->LastResultSummary.IsEmpty()
		? FText::Format(LOCTEXT("StatsTimeOnly", "{0} ms"), Time)
		: FText::Format(LOCTEXT("Stats", "{0} ms  |  {1}"), Time, FText::FromString(Node->LastResultSummary));
}

EVisibility SMapForgeGraphNode::GetStatsVisibility() const
{
	const UMapForgeEdGraphNode* Node = Cast<UMapForgeEdGraphNode>(GraphNode);
	return Node && Node->bHasRunStats ? EVisibility::Visible : EVisibility::Collapsed;
}

#undef LOCTEXT_NAMESPACE
