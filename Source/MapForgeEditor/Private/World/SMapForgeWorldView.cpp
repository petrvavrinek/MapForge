#include "World/SMapForgeWorldView.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IContentBrowserSingleton.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "MapForgeMapType.h"
#include "Preview/MapForgePreviewActor.h"
#include "Rendering/DrawElements.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SMapForgeWorldView"

namespace UE::MapForge::Editor::WorldViewPrivate
{
	namespace Colors
	{
		const FLinearColor Background(0.016f, 0.016f, 0.02f);
		const FLinearColor GridMinor(0.03f, 0.03f, 0.036f);
		const FLinearColor GridMajor(0.05f, 0.05f, 0.06f);
		const FLinearColor Shadow(0.f, 0.f, 0.f, 0.45f);
		const FLinearColor Body(0.07f, 0.075f, 0.09f);
		const FLinearColor Edge(0.16f, 0.17f, 0.2f);
		const FLinearColor BandMap(0.11f, 0.24f, 0.46f);
		const FLinearColor BandStart(0.1f, 0.38f, 0.17f);
		const FLinearColor BandRolled(0.27f, 0.18f, 0.42f);
		const FLinearColor PoolFill(0.06f, 0.045f, 0.09f, 0.9f);
		const FLinearColor Side(0.62f, 0.47f, 0.92f);
		const FLinearColor Selected(1.f, 0.6f, 0.1f);
		const FLinearColor Hovered(0.55f, 0.6f, 0.7f);
		const FLinearColor Error(0.95f, 0.22f, 0.17f);
		const FLinearColor Warning(0.95f, 0.75f, 0.15f);
		const FLinearColor Text(0.92f, 0.92f, 0.95f);
		const FLinearColor TextDim(0.6f, 0.62f, 0.68f);
		const FLinearColor Link(0.62f, 0.66f, 0.74f);
		const FLinearColor LinkConditional(0.92f, 0.5f, 0.22f);
		const FLinearColor PinLinked(0.72f, 0.86f, 1.f);
		const FLinearColor PinOpen(0.42f, 0.44f, 0.5f);
		const FLinearColor Marquee(0.3f, 0.55f, 1.f);
	}

	FLinearColor SeverityColor(EMapForgeSeverity Severity, const FLinearColor& Otherwise)
	{
		return Severity == EMapForgeSeverity::Error ? Colors::Error : Severity == EMapForgeSeverity::Warning ? Colors::Warning : Otherwise;
	}
}

/** Pannable, zoomable, editable drawing of the map network. Graph coordinates are FMapForgeWorldNode::EditorPosition. */
class SMapForgeWorldCanvas : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SMapForgeWorldCanvas) {}
	SLATE_END_ARGS()

	enum class EBoxKind : uint8 { Authored, Pool, Rolled };

	struct FPin
	{
		FName Key;
		/** Filled by a side-area rule when the world is rolled: not linkable by hand. */
		bool bSideSlot = false;
		bool bLinked = false;
		/** Info = no problem. */
		EMapForgeSeverity Severity = EMapForgeSeverity::Info;
		/** Slot placement and problems, for the hover tip. */
		TArray<FString> Tip;
	};

	struct FBox
	{
		EBoxKind Kind = EBoxKind::Authored;
		FName Id;
		/** Pool and rolled boxes: the authored node they belong to. */
		FName Owner;
		FVector2D Pos = FVector2D::ZeroVector;
		FVector2D Size = FVector2D::ZeroVector;
		FString Title;
		TArray<FString> Lines;
		TArray<FPin> Pins;
		EMapForgeSeverity Severity = EMapForgeSeverity::Info;
		int32 NumProblems = 0;
		TArray<FString> Tip;
		bool bStart = false;
		FMapForgeRolledNode Rolled;
	};

	struct FLinkLine
	{
		/** Index into the asset's Links; INDEX_NONE for dashed helper lines (pools, rolled side areas). */
		int32 LinkIndex = INDEX_NONE;
		FName NodeA, PinA, NodeB, PinB;
		/** Helper lines connect a pin (PinA of NodeA) or a box (PinA None) to box NodeB. */
		bool bDashed = false;
		FString Label;
		FLinearColor Color = FLinearColor::White;
	};

	void Construct(const FArguments& InArgs, SMapForgeWorldView* InView)
	{
		View = InView;
	}

	void SetData(const UMapForgeWorldAsset* Asset, const FMapForgeRolledWorld& Rolled, const TArray<FMapForgeWorldIssue>& Issues, bool bShowRolled)
	{
		using namespace UE::MapForge::Editor::WorldViewPrivate;
		Boxes.Reset();
		LinkLines.Reset();
		if (!Asset)
		{
			return;
		}
		const FName StartNode = Asset->GetStartNode();
		const bool bAnyPosition = Asset->Nodes.ContainsByPredicate([](const FMapForgeWorldNode& N) { return !N.EditorPosition.IsNearlyZero(); });

		auto WorstOf = [](EMapForgeSeverity A, EMapForgeSeverity B) { return uint8(A) >= uint8(B) ? A : B; };
		auto IssueLine = [](const FMapForgeWorldIssue& Issue)
		{
			return FString::Printf(TEXT("%s: %s"), Issue.Severity == EMapForgeSeverity::Error ? TEXT("Error") : TEXT("Warning"), *Issue.Message);
		};

		// Authored maps with their portal pins.
		for (int32 I = 0; I < Asset->Nodes.Num(); ++I)
		{
			const FMapForgeWorldNode& Node = Asset->Nodes[I];
			if (Node.Id.IsNone() || FindBox(Node.Id))
			{
				continue;
			}
			FBox& Box = Boxes.AddDefaulted_GetRef();
			Box.Kind = EBoxKind::Authored;
			Box.Id = Node.Id;
			Box.Pos = bAnyPosition ? Node.EditorPosition : FVector2D(I * (NodeWidth + 120.0), 0.0);
			Box.bStart = Node.Id == StartNode;
			Box.Title = Node.Id.ToString();
			Box.Lines.Add(Node.MapType ? Node.MapType->GetName() : TEXT("<no Map Type>"));
			TArray<FString> Info;
			if (const FMapForgeRolledNode* R = Rolled.FindNode(Node.Id))
			{
				Info.Add(FString::Printf(TEXT("seed %d"), R->Seed));
			}
			const UMapForgeGraph* Graph = Node.MapType ? Node.MapType->Graph.Get() : nullptr;
			if (const FPropertyBagPropertyDesc* AreaLevel = Graph ? Graph->FindVariable(TEXT("AreaLevel")) : nullptr)
			{
				const FMapForgeVariableOverrides Overrides = Node.MapType->CombineOverrides(Node.VariableOverrides);
				const FMapForgeValueRef Own = Overrides.Find(AreaLevel->ID);
				const FMapForgeValueRef Value = Own.Property ? Own : Graph->GetVariableDefault(AreaLevel->ID);
				Info.Add(FString::Printf(TEXT("area level %g"), Value.ToNumber()));
			}
			Box.Lines.Add(FString::Join(Info, TEXT("   ")));

			TArray<FName> Keys;
			Asset->GetNodePortalKeys(Node.Id, Keys);
			for (const FMapForgeWorldLink& Link : Asset->Links)
			{
				if (Link.FromNode == Node.Id && !Link.FromPortal.IsNone()) { Keys.AddUnique(Link.FromPortal); }
				if (Link.ToNode == Node.Id && !Link.ToPortal.IsNone()) { Keys.AddUnique(Link.ToPortal); }
			}
			TArray<FMapForgePortalSlotInfo> Slots;
			if (Node.MapType)
			{
				Node.MapType->GetPortalSlots(Slots);
			}
			const FMapForgeSideAreaRules* Rules = Asset->FindSideAreaRules(Node.Id);
			for (const FName Key : Keys)
			{
				FPin& Pin = Box.Pins.AddDefaulted_GetRef();
				Pin.Key = Key;
				Pin.bSideSlot = Rules && Rules->Rules.ContainsByPredicate([Key](const FMapForgeSideAreaRule& R) { return R.PortalSlot == Key; });
				Pin.bLinked = Asset->Links.ContainsByPredicate([&](const FMapForgeWorldLink& L)
				{
					return (L.FromNode == Node.Id && L.FromPortal == Key) || (L.ToNode == Node.Id && L.ToPortal == Key);
				});
				const FMapForgeRolledLink* RolledLink = Pin.bLinked || Pin.bSideSlot ? nullptr : Rolled.FindLink(Node.Id, Key);
				if (RolledLink)
				{
					Pin.bLinked = true;
					Pin.Tip.Add(FString::Printf(TEXT("Linked by the Network Rules. With this seed: %s.%s"), *RolledLink->ToNode.ToString(), *RolledLink->ToPortal.ToString()));
				}
				for (const FMapForgePortalSlotInfo& Slot : Slots)
				{
					bool bMatches = Slot.Key == Key;
					for (int32 K = 0; K < 16 && !bMatches; ++K)
					{
						bMatches = Slot.GetPortalKey(K, 2) == Key;
					}
					if (bMatches)
					{
						Pin.Tip.Add(FString::Printf(TEXT("Slot %s: %s"), *Slot.Key.ToString(), *Slot.Placement));
						break;
					}
				}
				if (Pin.bSideSlot)
				{
					Pin.Tip.Add(TEXT("Filled by side-area rules when the world is rolled."));
				}
				else if (!Pin.bLinked)
				{
					Pin.Tip.Add(TEXT("Drag to another map's pin to link."));
				}
			}
			Box.Size = FVector2D(NodeWidth, HeaderHeight + Box.Pins.Num() * PinRow + 8.0);

			for (const FMapForgeWorldIssue& Issue : Issues)
			{
				if (Issue.Node != Node.Id)
				{
					continue;
				}
				Box.Severity = WorstOf(Box.Severity, Issue.Severity);
				++Box.NumProblems;
				Box.Tip.Add(IssueLine(Issue));
				if (FPin* Pin = Box.Pins.FindByPredicate([&](const FPin& P) { return P.Key == Issue.Portal; }))
				{
					Pin->Severity = WorstOf(Pin->Severity, Issue.Severity);
					Pin->Tip.Add(IssueLine(Issue));
				}
			}

			// Side-area rules: a dashed pool box under the map, its rolled side areas under that.
			if (Rules && !Rules->Rules.IsEmpty())
			{
				FBox Pool;
				Pool.Kind = EBoxKind::Pool;
				Pool.Id = FName(*(Node.Id.ToString() + TEXT(".<pool>")));
				Pool.Owner = Node.Id;
				Pool.Title = TEXT("Side areas");
				for (const FMapForgeSideAreaRule& Rule : Rules->Rules)
				{
					FString Choices;
					for (const FMapForgeSideAreaChoice& Choice : Rule.Pool)
					{
						Choices += FString::Printf(TEXT("%s%s %g"), Choices.IsEmpty() ? TEXT("") : TEXT(", "), *Choice.Name.ToString(), Choice.Weight);
					}
					Pool.Lines.Add(FString::Printf(TEXT("%s: %d-%d of {%s} -> %s"), *Rule.PortalSlot.ToString(), Rule.MinCount, Rule.MaxCount,
						Choices.IsEmpty() ? TEXT("empty") : *Choices, *Rule.ArrivalPortal.ToString()));
					FLinkLine& Line = LinkLines.AddDefaulted_GetRef();
					Line.NodeA = Node.Id;
					Line.PinA = Rule.PortalSlot;
					Line.NodeB = Pool.Id;
					Line.bDashed = true;
					Line.Color = Colors::Side * 0.85f;
				}
				Pool.Pos = Box.Pos + FVector2D(0.0, Box.Size.Y + 36.0);
				Pool.Size = FVector2D(NodeWidth + 40.0, TitleBand + 4.0 + Pool.Lines.Num() * PinRow + 6.0);
				const FVector2D PoolPos = Pool.Pos;
				const double PoolBottom = Pool.Pos.Y + Pool.Size.Y;
				const FName PoolId = Pool.Id;
				Boxes.Add(MoveTemp(Pool));

				if (bShowRolled)
				{
					TArray<const FMapForgeRolledNode*> Sides;
					for (const FMapForgeRolledNode& R : Rolled.Nodes)
					{
						if (R.Parent == Node.Id)
						{
							Sides.Add(&R);
						}
					}
					for (int32 K = 0; K < Sides.Num(); ++K)
					{
						FBox& SideBox = Boxes.AddDefaulted_GetRef();
						SideBox.Kind = EBoxKind::Rolled;
						SideBox.Id = Sides[K]->Id;
						SideBox.Owner = Node.Id;
						SideBox.Rolled = *Sides[K];
						SideBox.Title = Sides[K]->Id.ToString();
						SideBox.Lines.Add(FString::Printf(TEXT("%s   seed %d"), *GetNameSafe(Sides[K]->MapType), Sides[K]->Seed));
						SideBox.Size = FVector2D(RolledWidth, TitleBand + 4.0 + InfoLine + 6.0);
						SideBox.Pos = FVector2D(PoolPos.X + K * (RolledWidth + 12.0), PoolBottom + 30.0);
						FLinkLine& Line = LinkLines.AddDefaulted_GetRef();
						Line.NodeA = PoolId;
						Line.NodeB = SideBox.Id;
						Line.bDashed = true;
						Line.Color = Colors::Side * 0.7f;
						if (const FMapForgeRolledLink* Down = Rolled.Links.FindByPredicate([&](const FMapForgeRolledLink& L) { return L.ToNode == SideBox.Id; }))
						{
							Line.Label = FString::Printf(TEXT("%s -> %s"), *Down->FromPortal.ToString(), *Down->ToPortal.ToString());
						}
					}
				}
			}
		}

		// Authored links between pins.
		for (int32 I = 0; I < Asset->Links.Num(); ++I)
		{
			const FMapForgeWorldLink& Link = Asset->Links[I];
			FLinkLine& Line = LinkLines.AddDefaulted_GetRef();
			Line.LinkIndex = I;
			Line.NodeA = Link.FromNode;
			Line.PinA = Link.FromPortal;
			Line.NodeB = Link.ToNode;
			Line.PinB = Link.ToPortal;
			Line.Color = !Link.Conditions.IsEmpty() ? Colors::LinkConditional : Colors::Link;
			TArray<FString> Notes;
			if (Link.Policy != EMapForgeTravelPolicy::Solo)
			{
				Notes.Add(Link.Policy == EMapForgeTravelPolicy::ReadyCheck ? TEXT("ready check") : TEXT("pull party"));
			}
			if (Link.ReturnPolicy != EMapForgeTravelPolicy::Solo)
			{
				Notes.Add(Link.ReturnPolicy == EMapForgeTravelPolicy::ReadyCheck ? TEXT("back: ready check") : TEXT("back: pull party"));
			}
			if (!Link.Conditions.IsEmpty())
			{
				Notes.Add(FString::Printf(TEXT("%d condition%s"), Link.Conditions.Num(), Link.Conditions.Num() == 1 ? TEXT("") : TEXT("s")));
			}
			Line.Label = FString::Join(Notes, TEXT(", "));
		}
	}

	TMap<FName, FVector2D> GetAuthoredPositions() const
	{
		TMap<FName, FVector2D> Out;
		for (const FBox& Box : Boxes)
		{
			if (Box.Kind == EBoxKind::Authored)
			{
				Out.Add(Box.Id, Box.Pos);
			}
		}
		return Out;
	}

	TArray<FName> GetAuthoredIds() const
	{
		TArray<FName> Out;
		for (const FBox& Box : Boxes)
		{
			if (Box.Kind == EBoxKind::Authored)
			{
				Out.Add(Box.Id);
			}
		}
		return Out;
	}

	/**
	 * Columns by link distance from the start map (maps it cannot reach in a last column), each column ordered by the mean row of the maps it links to on the
	 * left, so links cross less.
	 * Side-area pools stay under their map.
	 */
	TMap<FName, FVector2D> ComputeArrangement(const UMapForgeWorldAsset& Asset) const
	{
		auto Neighbours = [&Asset](FName Node, TArray<FName>& Out)
		{
			for (const FMapForgeWorldLink& L : Asset.Links)
			{
				if (L.FromNode == Node && L.ToNode != Node) { Out.Add(L.ToNode); }
				else if (L.ToNode == Node && L.FromNode != Node) { Out.Add(L.FromNode); }
			}
		};

		TMap<FName, int32> Depth;
		TArray<FName> Queue;
		const FName Start = Asset.GetStartNode();
		if (FindBox(Start))
		{
			Depth.Add(Start, 0);
			Queue.Add(Start);
		}
		int32 MaxDepth = 0;
		for (int32 Q = 0; Q < Queue.Num(); ++Q)
		{
			const int32 D = Depth[Queue[Q]];
			TArray<FName> Next;
			Neighbours(Queue[Q], Next);
			for (const FName N : Next)
			{
				if (FindBox(N) && !Depth.Contains(N))
				{
					Depth.Add(N, D + 1);
					MaxDepth = FMath::Max(MaxDepth, D + 1);
					Queue.Add(N);
				}
			}
		}

		TArray<TArray<FName>> Columns;
		for (const FBox& Box : Boxes)
		{
			if (Box.Kind != EBoxKind::Authored)
			{
				continue;
			}
			const int32* D = Depth.Find(Box.Id);
			const int32 Column = D ? *D : (Depth.IsEmpty() ? 0 : MaxDepth + 1);
			Columns.SetNum(FMath::Max(Columns.Num(), Column + 1));
			Columns[Column].Add(Box.Id);
		}

		TMap<FName, double> Row;
		for (int32 C = 0; C < Columns.Num(); ++C)
		{
			if (C > 0)
			{
				TMap<FName, double> SortKey;
				for (int32 I = 0; I < Columns[C].Num(); ++I)
				{
					TArray<FName> Next;
					Neighbours(Columns[C][I], Next);
					double Sum = 0.0;
					int32 Count = 0;
					for (const FName N : Next)
					{
						if (const double* R = Row.Find(N))
						{
							Sum += *R;
							++Count;
						}
					}
					SortKey.Add(Columns[C][I], Count > 0 ? Sum / Count : 1.0e6 + I);
				}
				Columns[C].StableSort([&SortKey](FName A, FName B) { return SortKey[A] < SortKey[B]; });
			}
			for (int32 I = 0; I < Columns[C].Num(); ++I)
			{
				Row.Add(Columns[C][I], I);
			}
		}

		TMap<FName, FVector2D> Out;
		double X = 0.0;
		for (const TArray<FName>& Column : Columns)
		{
			double Total = 0.0;
			double Width = NodeWidth;
			for (const FName N : Column)
			{
				const FVector2D Extent = GetGroupExtent(N);
				Total += Extent.Y + GroupGap;
				Width = FMath::Max(Width, Extent.X);
			}
			double Y = -Total * 0.5;
			for (const FName N : Column)
			{
				Out.Add(N, SnapToGrid(FVector2D(X, Y)));
				Y += GetGroupExtent(N).Y + GroupGap;
			}
			X += Width + ColumnGap;
		}
		return Out;
	}

	/** Frames the selected maps (with their pools), or every box. Waits for the first layout if not painted yet. */
	void Frame(bool bSelectedOnly)
	{
		if (LastSize.X < 2.0 || LastSize.Y < 2.0)
		{
			bFramePending = true;
			bFrameSelectedOnly = bSelectedOnly;
			return;
		}
		FBox2D Bounds(ForceInit);
		for (const FBox& Box : Boxes)
		{
			const FName Group = Box.Kind == EBoxKind::Authored ? Box.Id : Box.Owner;
			if (!bSelectedOnly || View->IsNodeSelected(Group))
			{
				Bounds += Box.Pos;
				Bounds += Box.Pos + Box.Size;
			}
		}
		if (!Bounds.bIsValid)
		{
			if (bSelectedOnly)
			{
				Frame(false);
			}
			return;
		}
		Bounds = Bounds.ExpandBy(48.0);
		const FVector2D Extent = Bounds.GetSize();
		Zoom = float(FMath::Clamp(FMath::Min(LastSize.X / Extent.X, LastSize.Y / Extent.Y), double(MinZoom), 1.25));
		Offset = LastSize / (2.0 * Zoom) - Bounds.GetCenter();
	}

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(600.0, 400.0); }
	virtual bool SupportsKeyboardFocus() const override { return true; }

	virtual void Tick(const FGeometry& Geometry, const double CurrentTime, const float DeltaTime) override
	{
		LastSize = Geometry.GetLocalSize();
		if (bFramePending && LastSize.X >= 2.0 && LastSize.Y >= 2.0)
		{
			bFramePending = false;
			Frame(bFrameSelectedOnly);
		}
	}

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& CullingRect, FSlateWindowElementList& Out,
		int32 LayerId, const FWidgetStyle& Style, bool bParentEnabled) const override
	{
		using namespace UE::MapForge::Editor::WorldViewPrivate;
		const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
		const FSlateBrush* PinOpenBrush = FAppStyle::GetBrush("Graph.Pin.Disconnected");
		const FSlateBrush* PinLinkedBrush = FAppStyle::GetBrush("Graph.Pin.Connected");
		const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		const FVector2D Size = Geometry.GetLocalSize();
		const bool bDetailed = Zoom >= 0.45f;

		const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Regular", FMath::Clamp(8.5f * Zoom, 4.f, 16.f));
		const FSlateFontInfo Bold = FCoreStyle::GetDefaultFontStyle("Bold", FMath::Clamp(9.5f * Zoom, 5.f, 18.f));
		const FSlateFontInfo UiFont = FCoreStyle::GetDefaultFontStyle("Regular", 9);

		auto Text = [&](int32 Layer, const FVector2D& LocalPos, const FString& String, const FSlateFontInfo& F, const FLinearColor& Color)
		{
			FSlateDrawElement::MakeText(Out, Layer, Geometry.ToPaintGeometry(FVector2f(4000.f, 400.f), FSlateLayoutTransform(FVector2f(LocalPos))), String, F,
				ESlateDrawEffect::None, Color);
		};
		auto Rect = [&](int32 Layer, const FVector2D& TopLeft, const FVector2D& RectSize, const FLinearColor& Color, const FSlateBrush* Brush = nullptr)
		{
			FSlateDrawElement::MakeBox(Out, Layer, Geometry.ToPaintGeometry(FVector2f(RectSize), FSlateLayoutTransform(FVector2f(TopLeft))),
				Brush ? Brush : White, ESlateDrawEffect::None, Color);
		};
		auto Segment = [&](int32 Layer, const FVector2D& A, const FVector2D& B, const FLinearColor& Color, float Thickness)
		{
			FSlateDrawElement::MakeLines(Out, Layer, Geometry.ToPaintGeometry(), TArray<FVector2f>({ FVector2f(A), FVector2f(B) }), ESlateDrawEffect::None, Color, true, Thickness);
		};
		auto Dashed = [&](int32 Layer, const FVector2D& A, const FVector2D& B, const FLinearColor& Color, float Thickness)
		{
			const double Length = FVector2D::Distance(A, B);
			const int32 Dashes = FMath::Clamp(FMath::CeilToInt32(Length / 7.0), 1, 400);
			for (int32 I = 0; I < Dashes; I += 2)
			{
				Segment(Layer, FMath::Lerp(A, B, double(I) / Dashes), FMath::Lerp(A, B, double(FMath::Min(I + 1, Dashes)) / Dashes), Color, Thickness);
			}
		};
		auto Chip = [&](int32 Layer, const FVector2D& Center, const FString& String, const FSlateFontInfo& F, const FLinearColor& Fill, const FLinearColor& Color)
		{
			const FVector2D TextSize = Measure->Measure(String, F);
			const FVector2D Pad(5.0, 1.0);
			const FVector2D TopLeft = Center - TextSize * 0.5 - Pad;
			Rect(Layer, TopLeft, TextSize + Pad * 2.0, Fill, &ChipBrush);
			Text(Layer + 1, TopLeft + Pad, String, F, Color);
		};

		// Background and grid.
		Rect(LayerId, FVector2D::ZeroVector, Size, Colors::Background);
		for (const double Spacing : { GridMinor, GridMajor })
		{
			const double Step = Spacing * Zoom;
			if (Step < 8.0)
			{
				continue;
			}
			const FLinearColor Color = Spacing == GridMajor ? Colors::GridMajor : Colors::GridMinor;
			for (double X = FMath::Fmod(FMath::Fmod(Offset.X * Zoom, Step) + Step, Step); X < Size.X; X += Step)
			{
				Segment(LayerId + 1, FVector2D(X, 0.0), FVector2D(X, Size.Y), Color, 1.f);
			}
			for (double Y = FMath::Fmod(FMath::Fmod(Offset.Y * Zoom, Step) + Step, Step); Y < Size.Y; Y += Step)
			{
				Segment(LayerId + 1, FVector2D(0.0, Y), FVector2D(Size.X, Y), Color, 1.f);
			}
		}

		// Links and helper lines.
		const int32 LinkLayer = LayerId + 2;
		for (const FLinkLine& L : LinkLines)
		{
			const bool bSelected = L.LinkIndex != INDEX_NONE && L.LinkIndex == View->GetSelectedLink();
			const bool bHover = L.LinkIndex != INDEX_NONE && L.LinkIndex == HoverLink;
			const FLinearColor Color = bSelected ? Colors::Selected : (bHover ? FMath::Lerp(L.Color, FLinearColor::White, 0.35f) : L.Color);
			FVector2D LabelPos;
			if (L.bDashed)
			{
				FVector2D A, B;
				if (!GetHelperEnds(L, A, B))
				{
					continue;
				}
				Dashed(LinkLayer, A, B, Color, 1.5f);
				LabelPos = (A + B) * 0.5;
			}
			else
			{
				FCurve C;
				if (!GetCurve(L, C))
				{
					continue;
				}
				const float Thickness = (bSelected ? 3.5f : (bHover ? 3.f : 2.f)) * FMath::Clamp(Zoom, 0.6f, 1.5f);
				FSlateDrawElement::MakeSpline(Out, LinkLayer, Geometry.ToPaintGeometry(), C.A, C.TA, C.B, C.TB, Thickness, ESlateDrawEffect::None, Color);
				LabelPos = C.Eval(0.5);
			}
			if (!L.Label.IsEmpty() && bDetailed)
			{
				Chip(LinkLayer + 1, LabelPos, L.Label, Font, FLinearColor(0.f, 0.f, 0.f, 0.75f), Color);
			}
		}

		TMap<TPair<FName, FName>, uint8> UsedEdges;
		CollectUsedEdges(UsedEdges);

		// Boxes, each on its own layers so overlapping boxes do not mix.
		int32 Layer = LinkLayer + 3;
		for (const FBox& Box : Boxes)
		{
			const FVector2D TopLeft = ToLocal(Box.Pos);
			const FVector2D BoxSize = Box.Size * Zoom;
			if (TopLeft.X > Size.X || TopLeft.Y > Size.Y || TopLeft.X + BoxSize.X < 0.0 || TopLeft.Y + BoxSize.Y < 0.0)
			{
				continue;
			}
			const FName Group = Box.Kind == EBoxKind::Authored ? Box.Id : Box.Owner;
			const bool bSelected = Box.Kind == EBoxKind::Authored ? View->IsNodeSelected(Box.Id) : (Box.Kind == EBoxKind::Pool && View->IsNodeSelected(Box.Owner));
			const bool bPrimary = Box.Kind == EBoxKind::Authored && Box.Id == View->GetSelectedNode();
			const bool bHover = Group == HoverNode && HoverPinKey.IsNone() && (Box.Kind == EBoxKind::Authored || HoverBoxIsThis(Box));
			const double Band = TitleBand * Zoom;
			const double Edge = 1.5;

			// Shadow, selection ring, edge, body.
			Rect(Layer, TopLeft + FVector2D(3.0, 4.0) * FMath::Max(Zoom, 0.5f), BoxSize, Colors::Shadow, &RoundBrush);
			if (bSelected)
			{
				const double Ring = bPrimary ? 3.0 : 2.0;
				Rect(Layer, TopLeft - FVector2D(Ring), BoxSize + FVector2D(Ring * 2.0), Colors::Selected, &RoundBrush);
			}
			FLinearColor EdgeColor = Box.Kind == EBoxKind::Pool ? FLinearColor::Transparent : SeverityColor(Box.Severity, bHover ? Colors::Hovered : Colors::Edge);
			if (Box.Kind == EBoxKind::Pool)
			{
				Rect(Layer + 1, TopLeft, BoxSize, Colors::PoolFill, &RoundBrush);
				const FLinearColor PoolEdge = bHover ? Colors::Hovered : Colors::Side * 0.8f;
				const FVector2D C[] = { TopLeft, TopLeft + FVector2D(BoxSize.X, 0.0), TopLeft + BoxSize, TopLeft + FVector2D(0.0, BoxSize.Y) };
				for (int32 K = 0; K < 4; ++K)
				{
					Dashed(Layer + 2, C[K], C[(K + 1) % 4], PoolEdge, 1.5f);
				}
			}
			else
			{
				Rect(Layer + 1, TopLeft, BoxSize, EdgeColor, &RoundBrush);
				Rect(Layer + 2, TopLeft + FVector2D(Edge), BoxSize - FVector2D(Edge * 2.0), Colors::Body, &RoundBrush);
			}

			// Title band.
			const FLinearColor BandColor = Box.Kind == EBoxKind::Authored ? (Box.bStart ? Colors::BandStart : Colors::BandMap)
				: (Box.Kind == EBoxKind::Rolled ? Colors::BandRolled : Colors::Side * 0.25f);
			Rect(Layer + 3, TopLeft + FVector2D(Edge), FVector2D(BoxSize.X - Edge * 2.0, Band - Edge), BandColor, &BandBrush);

			// Text, clipped to the box.
			Out.PushClip(FSlateClippingZone(Geometry.ToPaintGeometry(FVector2f(BoxSize), FSlateLayoutTransform(FVector2f(TopLeft)))));
			const FVector2D TitleSize = Measure->Measure(Box.Title, Bold);
			Text(Layer + 4, TopLeft + FVector2D(8.0 * Zoom, (Band - TitleSize.Y) * 0.5), Box.Title, Bold, Colors::Text);

			// Badges right-aligned in the band: problems, start.
			double BadgeRight = TopLeft.X + BoxSize.X - 6.0 * Zoom;
			auto Badge = [&](const FString& String, const FLinearColor& Fill, const FLinearColor& Color)
			{
				const FVector2D TextSize = Measure->Measure(String, Font);
				const FVector2D Center(BadgeRight - TextSize.X * 0.5 - 5.0, TopLeft.Y + Band * 0.5);
				Chip(Layer + 4, Center, String, Font, Fill, Color);
				BadgeRight -= TextSize.X + 14.0;
			};
			if (Box.NumProblems > 0)
			{
				Badge(FString::Printf(TEXT("%d %s"), Box.NumProblems, Box.Severity == EMapForgeSeverity::Error ? TEXT("error") : TEXT("warning")),
					SeverityColor(Box.Severity, Colors::Edge) * FLinearColor(1.f, 1.f, 1.f, 0.9f), FLinearColor::Black);
			}
			if (Box.bStart)
			{
				Badge(TEXT("START"), FLinearColor(0.f, 0.f, 0.f, 0.35f), FLinearColor(0.6f, 1.f, 0.65f));
			}

			if (bDetailed)
			{
				const FVector2D LinePos = TopLeft + FVector2D(8.0, TitleBand + 4.0) * Zoom;
				const double Step = (Box.Kind == EBoxKind::Pool ? PinRow : InfoLine) * Zoom;
				for (int32 K = 0; K < Box.Lines.Num(); ++K)
				{
					Text(Layer + 4, LinePos + FVector2D(0.0, K * Step), Box.Lines[K], Font, K == 0 && Box.Kind == EBoxKind::Authored ? Colors::Text * 0.85f : Colors::TextDim);
				}
			}

			// Pins: one row per portal key with a dot on both edges (links attach to the nearer one).
			for (int32 K = 0; K < Box.Pins.Num(); ++K)
			{
				const FPin& Pin = Box.Pins[K];
				const double RowTop = TopLeft.Y + (HeaderHeight + K * PinRow) * Zoom;
				const double RowMid = RowTop + PinRow * 0.5 * Zoom;
				const bool bPinHover = Box.Id == HoverNode && Pin.Key == HoverPinKey;
				const FLinearColor PinColor = SeverityColor(Pin.Severity, Pin.bSideSlot ? Colors::Side : (Pin.bLinked ? Colors::PinLinked : Colors::PinOpen));
				if (bPinHover)
				{
					Rect(Layer + 3, FVector2D(TopLeft.X + Edge, RowTop), FVector2D(BoxSize.X - Edge * 2.0, PinRow * Zoom), FLinearColor(1.f, 1.f, 1.f, 0.06f));
				}
				if (bDetailed)
				{
					const FString Label = Pin.Key.ToString() + (Pin.bSideSlot ? TEXT("   side areas") : TEXT(""));
					const FVector2D LabelSize = Measure->Measure(Label, Font);
					Text(Layer + 4, FVector2D(TopLeft.X + 16.0 * Zoom, RowMid - LabelSize.Y * 0.5), Label, Font, bPinHover ? FLinearColor::White : PinColor);
				}
			}
			Out.PopClip();

			/**
			 * A portal has no direction: its dot is drawn on the edge its link (or side-area line) attaches to.
			 * Unused edges show while the map is hovered or a link is being dragged, so either edge can start or end a drag.
			 */
			const double Dot = FMath::Max(10.0 * Zoom, 5.0);
			const bool bShowAllEdges = Drag == EDrag::Link || (Box.Id == HoverNode && Box.Kind == EBoxKind::Authored);
			for (int32 K = 0; K < Box.Pins.Num(); ++K)
			{
				const FPin& Pin = Box.Pins[K];
				const double RowMid = TopLeft.Y + (HeaderHeight + (K + 0.5) * PinRow) * Zoom;
				const FLinearColor PinColor = SeverityColor(Pin.Severity, Pin.bSideSlot ? Colors::Side : (Pin.bLinked ? Colors::PinLinked : Colors::PinOpen));
				const uint8* Used = UsedEdges.Find(TPair<FName, FName>(Box.Id, Pin.Key));
				for (int32 Side = 0; Side < 2; ++Side)
				{
					const bool bUsed = Used && (*Used & (1 << Side));
					if (!bUsed && Used && !bShowAllEdges)
					{
						continue;
					}
					// Unlinked portals keep faint dots on both edges so they stay visible as link targets.
					const float Alpha = bUsed || bShowAllEdges ? 1.f : 0.35f;
					const double X = Side == 0 ? 0.0 : BoxSize.X;
					Rect(Layer + 5, FVector2D(TopLeft.X + X - Dot * 0.5, RowMid - Dot * 0.5), FVector2D(Dot), PinColor * FLinearColor(1.f, 1.f, 1.f, Alpha),
						bUsed ? PinLinkedBrush : PinOpenBrush);
				}
			}
			Layer += 6;
		}

		// Link being dragged.
		if (Drag == EDrag::Link)
		{
			bool bRight = true;
			FVector2D A;
			if (GetPinAnchor(DragNode, DragPin, ToGraph(MouseLocal), A, bRight))
			{
				const double T = FMath::Clamp(FMath::Abs(MouseLocal.X - A.X) * 0.75, 40.0, 300.0);
				FSlateDrawElement::MakeSpline(Out, Layer, Geometry.ToPaintGeometry(), A, FVector2D(bRight ? T : -T, 0.0), MouseLocal,
					FVector2D(MouseLocal.X >= A.X ? T : -T, 0.0), 2.5f, ESlateDrawEffect::None, FLinearColor(1.f, 0.85f, 0.3f));
			}
		}

		// Marquee.
		if (Drag == EDrag::Marquee)
		{
			const FVector2D Min = FVector2D::Min(DownLocal, MouseLocal);
			const FVector2D Max = FVector2D::Max(DownLocal, MouseLocal);
			Rect(Layer, Min, Max - Min, Colors::Marquee * FLinearColor(1.f, 1.f, 1.f, 0.12f));
			const FVector2D C[] = { Min, FVector2D(Max.X, Min.Y), Max, FVector2D(Min.X, Max.Y) };
			for (int32 K = 0; K < 4; ++K)
			{
				Segment(Layer + 1, C[K], C[(K + 1) % 4], Colors::Marquee, 1.f);
			}
		}

		// Overlays: empty hint, zoom.
		if (Boxes.IsEmpty())
		{
			const FString Hint = TEXT("Right-click to add a map");
			const FSlateFontInfo HintFont = FCoreStyle::GetDefaultFontStyle("Regular", 14);
			const FVector2D HintSize = Measure->Measure(Hint, HintFont);
			Text(Layer + 2, (Size - HintSize) * 0.5, Hint, HintFont, Colors::TextDim);
		}
		const FString ZoomText = FString::Printf(TEXT("Zoom %d%%"), FMath::RoundToInt(Zoom * 100.f));
		const FVector2D ZoomSize = Measure->Measure(ZoomText, UiFont);
		Text(Layer + 2, Size - ZoomSize - FVector2D(10.0, 8.0), ZoomText, UiFont, Colors::TextDim);

		// Hover tip: slot placement and problems.
		TArray<FString> Tip;
		if (Drag == EDrag::None && bHovered)
		{
			const FVector2D G = ToGraph(MouseLocal);
			FName PinNode, PinKey;
			if (const FPin* Pin = HitPin(G, PinNode, PinKey))
			{
				Tip = Pin->Tip;
			}
			else if (const FBox* Box = HitBox(G))
			{
				Tip = Box->Tip;
				if (Box->Kind == EBoxKind::Rolled || Box->Kind == EBoxKind::Authored)
				{
					Tip.Add(TEXT("Double-click: preview this map with its seed."));
				}
			}
		}
		if (!Tip.IsEmpty())
		{
			const FString TipText = FString::Join(Tip, TEXT("\n"));
			const FVector2D TipSize = Measure->Measure(TipText, UiFont);
			FVector2D Pos = MouseLocal + FVector2D(18.0, 18.0);
			Pos.X = FMath::Min(Pos.X, Size.X - TipSize.X - 12.0);
			Pos.Y = FMath::Min(Pos.Y, Size.Y - TipSize.Y - 12.0);
			Rect(Layer + 3, Pos - FVector2D(6.0, 4.0), TipSize + FVector2D(12.0, 8.0), FLinearColor(0.01f, 0.01f, 0.015f, 0.94f), &ChipBrush);
			Text(Layer + 4, Pos, TipText, UiFont, FLinearColor(0.95f, 0.95f, 0.88f));
		}
		return Layer + 5;
	}

	virtual void OnMouseEnter(const FGeometry& Geometry, const FPointerEvent& Event) override { bHovered = true; SLeafWidget::OnMouseEnter(Geometry, Event); }
	virtual void OnMouseLeave(const FPointerEvent& Event) override
	{
		bHovered = false;
		HoverNode = NAME_None;
		HoverPinKey = NAME_None;
		HoverBox = NAME_None;
		HoverLink = INDEX_NONE;
		SLeafWidget::OnMouseLeave(Event);
	}

	virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		MouseLocal = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
		DownLocal = MouseLocal;
		bMoved = false;
		const FVector2D G = ToGraph(MouseLocal);
		const FKey Button = Event.GetEffectingButton();
		if (Button == EKeys::RightMouseButton || Button == EKeys::MiddleMouseButton)
		{
			Drag = EDrag::Pan;
			bRightDown = Button == EKeys::RightMouseButton;
			return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this));
		}
		if (Button != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}
		const bool bAdditive = Event.IsControlDown() || Event.IsShiftDown();

		FName PinNode, PinKey;
		if (const FPin* Pin = HitPin(G, PinNode, PinKey))
		{
			View->SelectNode(PinNode);
			if (!Pin->bSideSlot)
			{
				Drag = EDrag::Link;
				DragNode = PinNode;
				DragPin = PinKey;
			}
		}
		else if (const FBox* Box = HitBox(G))
		{
			const FName Group = Box->Kind == EBoxKind::Authored ? Box->Id : Box->Owner;
			if (bAdditive)
			{
				View->ToggleNodeSelection(Group);
			}
			else
			{
				// Keep a multi-selection when dragging one of its maps; a click without drag selects just this one.
				if (!View->IsNodeSelected(Group))
				{
					View->SelectNode(Group);
				}
				bCollapseOnRelease = View->GetSelectedNodes().Num() > 1;
				if (Box->Kind == EBoxKind::Authored)
				{
					Drag = EDrag::Move;
					DragNode = Box->Id;
					DragStart = G;
					BoxOrigins.Reset(Boxes.Num());
					for (const FBox& B : Boxes)
					{
						BoxOrigins.Add(B.Pos);
					}
				}
			}
		}
		else if (const int32 LinkIndex = HitLink(MouseLocal); LinkIndex != INDEX_NONE)
		{
			View->SelectLink(LinkIndex);
		}
		else
		{
			if (!bAdditive)
			{
				View->ClearSelection();
			}
			Drag = EDrag::Marquee;
			bMarqueeAdd = bAdditive;
		}
		return FReply::Handled().CaptureMouse(SharedThis(this)).SetUserFocus(SharedThis(this));
	}

	virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		MouseLocal = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
		const FVector2D G = ToGraph(MouseLocal);
		const EDrag Was = Drag;
		Drag = EDrag::None;

		if (Event.GetEffectingButton() == EKeys::RightMouseButton && bRightDown)
		{
			bRightDown = false;
			if (FVector2D::Distance(MouseLocal, DownLocal) < 4.0)
			{
				FName Node;
				int32 LinkIndex = INDEX_NONE;
				FName PinNode, PinKey;
				if (HitPin(G, PinNode, PinKey))
				{
					Node = PinNode;
				}
				else if (const FBox* Box = HitBox(G))
				{
					Node = Box->Kind == EBoxKind::Authored ? Box->Id : Box->Owner;
				}
				else
				{
					LinkIndex = HitLink(MouseLocal);
				}
				if (!Node.IsNone() && !View->IsNodeSelected(Node)) { View->SelectNode(Node); }
				else if (LinkIndex != INDEX_NONE) { View->SelectLink(LinkIndex); }
				ContextMenuRequest = { Node, LinkIndex, G, Event.GetScreenSpacePosition() };
				bContextMenuPending = true;
			}
		}
		else if (Was == EDrag::Link)
		{
			FName PinNode, PinKey;
			if (const FPin* Pin = HitPin(G, PinNode, PinKey); Pin && !Pin->bSideSlot && !(PinNode == DragNode && PinKey == DragPin))
			{
				View->Connect(DragNode, DragPin, PinNode, PinKey);
			}
		}
		else if (Was == EDrag::Move)
		{
			if (bMoved)
			{
				View->MoveNodes(GetAuthoredPositions());
			}
			else if (bCollapseOnRelease)
			{
				View->SelectNode(DragNode);
			}
		}
		else if (Was == EDrag::Marquee)
		{
			const FVector2D A = ToGraph(FVector2D::Min(DownLocal, MouseLocal));
			const FVector2D B = ToGraph(FVector2D::Max(DownLocal, MouseLocal));
			TArray<FName> Hit;
			for (const FBox& Box : Boxes)
			{
				const FName Group = Box.Kind == EBoxKind::Authored ? Box.Id : Box.Owner;
				const bool bOverlaps = Box.Pos.X < B.X && Box.Pos.X + Box.Size.X > A.X && Box.Pos.Y < B.Y && Box.Pos.Y + Box.Size.Y > A.Y;
				if (bOverlaps)
				{
					Hit.AddUnique(Group);
				}
			}
			if (!Hit.IsEmpty())
			{
				View->SelectNodes(Hit, bMarqueeAdd);
			}
		}
		bMoved = false;
		bCollapseOnRelease = false;
		FReply Reply = FReply::Handled().ReleaseMouseCapture();
		if (bContextMenuPending)
		{
			bContextMenuPending = false;
			if (const TSharedPtr<SWidget> Menu = View->MakeContextMenu(ContextMenuRequest.Node, ContextMenuRequest.LinkIndex, ContextMenuRequest.GraphPos))
			{
				FSlateApplication::Get().PushMenu(AsShared(), FWidgetPath(), Menu.ToSharedRef(), ContextMenuRequest.ScreenPos, FPopupTransitionEffect::ContextMenu);
			}
		}
		return Reply;
	}

	virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		const FVector2D Mouse = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
		const FVector2D Delta = Mouse - MouseLocal;
		MouseLocal = Mouse;
		if (!HasMouseCapture())
		{
			UpdateHover();
			return FReply::Unhandled();
		}
		switch (Drag)
		{
		case EDrag::Pan:
			Offset += Delta / Zoom;
			break;
		case EDrag::Move:
			if (const int32 Primary = Boxes.IndexOfByPredicate([this](const FBox& B) { return B.Id == DragNode; });
				Primary != INDEX_NONE && BoxOrigins.Num() == Boxes.Num())
			{
				// The primary box snaps; the other selected maps, pools and rolled side areas keep their offsets to it.
				const FVector2D Target = BoxOrigins[Primary] + (ToGraph(Mouse) - DragStart);
				const FVector2D Shift = (View->IsSnapping() ? SnapToGrid(Target) : Target) - BoxOrigins[Primary];
				for (int32 I = 0; I < Boxes.Num(); ++I)
				{
					const FName Group = Boxes[I].Kind == EBoxKind::Authored ? Boxes[I].Id : Boxes[I].Owner;
					if (Group == DragNode || View->IsNodeSelected(Group))
					{
						Boxes[I].Pos = BoxOrigins[I] + Shift;
					}
				}
				bMoved |= FVector2D::Distance(Mouse, DownLocal) > 3.0;
			}
			break;
		default:
			break;
		}
		return FReply::Handled();
	}

	virtual FReply OnMouseWheel(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		const FVector2D Mouse = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
		const FVector2D Before = Mouse / Zoom - Offset;
		Zoom = FMath::Clamp(Zoom * (Event.GetWheelDelta() > 0.f ? 1.1f : 1.f / 1.1f), MinZoom, MaxZoom);
		Offset = Mouse / Zoom - Before;
		return FReply::Handled();
	}

	virtual FReply OnMouseButtonDoubleClick(const FGeometry& Geometry, const FPointerEvent& Event) override
	{
		const FVector2D G = ToGraph(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()));
		if (const FBox* Box = HitBox(G))
		{
			if (Box->Kind == EBoxKind::Rolled)
			{
				View->OpenPreview(Box->Rolled);
				return FReply::Handled();
			}
			if (Box->Kind == EBoxKind::Authored)
			{
				View->OpenPreview(Box->Id);
				return FReply::Handled();
			}
		}
		return FReply::Unhandled();
	}

	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override
	{
		const FKey Key = Event.GetKey();
		if (Key == EKeys::Delete || Key == EKeys::BackSpace)
		{
			View->DeleteSelection();
			return FReply::Handled();
		}
		if (Key == EKeys::F)
		{
			View->ZoomToFit();
			return FReply::Handled();
		}
		if (Key == EKeys::Home)
		{
			Frame(false);
			return FReply::Handled();
		}
		if (Key == EKeys::A && Event.IsControlDown())
		{
			View->SelectNodes(GetAuthoredIds(), false);
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	FVector2D ToGraph(const FVector2D& Local) const { return Local / Zoom - Offset; }

	static FVector2D SnapToGrid(const FVector2D& P)
	{
		return FVector2D(FMath::GridSnap(P.X, GridMinor), FMath::GridSnap(P.Y, GridMinor));
	}

private:
	enum class EDrag : uint8 { None, Pan, Move, Link, Marquee };

	/** Hermite curve of a link, in local space (as FSlateDrawElement::MakeSpline draws it). */
	struct FCurve
	{
		FVector2D A, TA, B, TB;
		FVector2D Eval(double T) const
		{
			const double T2 = T * T;
			const double T3 = T2 * T;
			return (2.0 * T3 - 3.0 * T2 + 1.0) * A + (T3 - 2.0 * T2 + T) * TA + (-2.0 * T3 + 3.0 * T2) * B + (T3 - T2) * TB;
		}
	};

	FVector2D ToLocal(const FVector2D& Graph) const { return (Graph + Offset) * Zoom; }

	FBox* FindBox(FName Id) { return Boxes.FindByPredicate([Id](const FBox& B) { return B.Id == Id; }); }
	const FBox* FindBox(FName Id) const { return Boxes.FindByPredicate([Id](const FBox& B) { return B.Id == Id; }); }

	bool HoverBoxIsThis(const FBox& Box) const { return Box.Id == HoverBox; }

	/** Width and height of a map with its pool and rolled side areas. */
	FVector2D GetGroupExtent(FName Node) const
	{
		const FBox* Main = FindBox(Node);
		if (!Main)
		{
			return FVector2D(NodeWidth, 120.0);
		}
		FVector2D Max = Main->Pos + Main->Size;
		for (const FBox& B : Boxes)
		{
			if (B.Owner == Node)
			{
				Max = FVector2D::Max(Max, B.Pos + B.Size);
			}
		}
		return Max - Main->Pos;
	}

	void UpdateHover()
	{
		const FVector2D G = ToGraph(MouseLocal);
		HoverNode = NAME_None;
		HoverPinKey = NAME_None;
		HoverBox = NAME_None;
		HoverLink = INDEX_NONE;
		FName PinNode, PinKey;
		if (HitPin(G, PinNode, PinKey))
		{
			HoverNode = PinNode;
			HoverPinKey = PinKey;
		}
		else if (const FBox* Box = HitBox(G))
		{
			HoverNode = Box->Kind == EBoxKind::Authored ? Box->Id : Box->Owner;
			HoverBox = Box->Id;
		}
		else
		{
			HoverLink = HitLink(MouseLocal);
		}
	}

	/** Top-most box under a graph position. */
	const FBox* HitBox(const FVector2D& G) const
	{
		for (int32 I = Boxes.Num() - 1; I >= 0; --I)
		{
			const FBox& B = Boxes[I];
			if (G.X >= B.Pos.X && G.Y >= B.Pos.Y && G.X <= B.Pos.X + B.Size.X && G.Y <= B.Pos.Y + B.Size.Y)
			{
				return &B;
			}
		}
		return nullptr;
	}

	/** Pin dot (or pin row) under a graph position. */
	const FPin* HitPin(const FVector2D& G, FName& OutNode, FName& OutKey) const
	{
		const double Reach = FMath::Max(8.0, 6.0 / Zoom);
		for (int32 I = Boxes.Num() - 1; I >= 0; --I)
		{
			const FBox& B = Boxes[I];
			if (B.Kind != EBoxKind::Authored || G.X < B.Pos.X - Reach || G.X > B.Pos.X + B.Size.X + Reach)
			{
				continue;
			}
			for (int32 K = 0; K < B.Pins.Num(); ++K)
			{
				const double Top = B.Pos.Y + HeaderHeight + K * PinRow;
				const bool bOnDot = FMath::Abs(G.X - B.Pos.X) < Reach || FMath::Abs(G.X - (B.Pos.X + B.Size.X)) < Reach;
				if (G.Y >= Top && G.Y < Top + PinRow && bOnDot)
				{
					OutNode = B.Id;
					OutKey = B.Pins[K].Key;
					return &B.Pins[K];
				}
			}
		}
		return nullptr;
	}

	/** Local-space end of a pin facing Toward (graph space): its left or right dot. */
	bool GetPinAnchor(FName Node, FName Pin, const FVector2D& Toward, FVector2D& OutLocal, bool& bOutRight) const
	{
		const FBox* B = FindBox(Node);
		if (!B)
		{
			return false;
		}
		const int32 K = B->Pins.IndexOfByPredicate([Pin](const FPin& P) { return P.Key == Pin; });
		if (K == INDEX_NONE)
		{
			return false;
		}
		bOutRight = Toward.X >= B->Pos.X + B->Size.X * 0.5;
		OutLocal = ToLocal(FVector2D(bOutRight ? B->Pos.X + B->Size.X : B->Pos.X, B->Pos.Y + HeaderHeight + (K + 0.5) * PinRow));
		return true;
	}

	/** (Node, Portal) -> edges its links and side-area lines attach to: bit 0 left, bit 1 right. */
	void CollectUsedEdges(TMap<TPair<FName, FName>, uint8>& Out) const
	{
		auto Mark = [&](FName Node, FName Pin, const FVector2D& Toward)
		{
			FVector2D Unused;
			bool bRight = false;
			if (!Pin.IsNone() && GetPinAnchor(Node, Pin, Toward, Unused, bRight))
			{
				Out.FindOrAdd(TPair<FName, FName>(Node, Pin)) |= bRight ? 2 : 1;
			}
		};
		for (const FLinkLine& L : LinkLines)
		{
			const FBox* BoxA = FindBox(L.NodeA);
			const FBox* BoxB = FindBox(L.NodeB);
			if (!BoxA || !BoxB)
			{
				continue;
			}
			// The same "toward" points GetCurve and GetHelperEnds use, so the dot sits where the line ends.
			Mark(L.NodeA, L.PinA, BoxB->Pos + BoxB->Size * 0.5);
			if (!L.bDashed)
			{
				Mark(L.NodeB, L.PinB, BoxA->Pos + BoxA->Size * 0.5);
			}
		}
	}

	/** Dashed helper: pin (or box bottom) straight down to the top of the box below. */
	bool GetHelperEnds(const FLinkLine& L, FVector2D& OutA, FVector2D& OutB) const
	{
		const FBox* BoxA = FindBox(L.NodeA);
		const FBox* BoxB = FindBox(L.NodeB);
		if (!BoxA || !BoxB)
		{
			return false;
		}
		const FVector2D CenterB = BoxB->Pos + BoxB->Size * 0.5;
		bool bRight = false;
		if (L.PinA.IsNone() || !GetPinAnchor(L.NodeA, L.PinA, CenterB, OutA, bRight))
		{
			OutA = ToLocal(FVector2D(BoxA->Pos.X + BoxA->Size.X * 0.5, BoxA->Pos.Y + BoxA->Size.Y));
		}
		OutB = ToLocal(FVector2D(CenterB.X, BoxB->Pos.Y));
		return true;
	}

	bool GetCurve(const FLinkLine& L, FCurve& Out) const
	{
		const FBox* BoxA = FindBox(L.NodeA);
		const FBox* BoxB = FindBox(L.NodeB);
		if (!BoxA || !BoxB)
		{
			return false;
		}
		const FVector2D CenterA = BoxA->Pos + BoxA->Size * 0.5;
		const FVector2D CenterB = BoxB->Pos + BoxB->Size * 0.5;
		bool bRightA = CenterB.X >= CenterA.X;
		bool bRightB = CenterA.X >= CenterB.X;
		if (!GetPinAnchor(L.NodeA, L.PinA, CenterB, Out.A, bRightA)) { Out.A = ToLocal(CenterA); }
		if (!GetPinAnchor(L.NodeB, L.PinB, CenterA, Out.B, bRightB)) { Out.B = ToLocal(CenterB); }
		const double T = FMath::Clamp(FMath::Abs(Out.B.X - Out.A.X) * 0.75, 60.0 * Zoom, 320.0 * Zoom);
		// Leave A outwards from its side; arrive at B moving into its side.
		Out.TA = FVector2D(bRightA ? T : -T, 0.0);
		Out.TB = FVector2D(bRightB ? -T : T, 0.0);
		return true;
	}

	int32 HitLink(const FVector2D& Local) const
	{
		double Best = 6.0;
		int32 Result = INDEX_NONE;
		for (const FLinkLine& L : LinkLines)
		{
			FCurve C;
			if (L.LinkIndex == INDEX_NONE || !GetCurve(L, C))
			{
				continue;
			}
			FVector2D Prev = C.A;
			for (int32 S = 1; S <= 24; ++S)
			{
				const FVector2D P = C.Eval(S / 24.0);
				const double D = FMath::Sqrt(FMath::PointDistToSegmentSquared(FVector(Local, 0.0), FVector(Prev, 0.0), FVector(P, 0.0)));
				if (D < Best)
				{
					Best = D;
					Result = L.LinkIndex;
				}
				Prev = P;
			}
		}
		return Result;
	}

	static constexpr double NodeWidth = 240.0;
	static constexpr double RolledWidth = 200.0;
	static constexpr double TitleBand = 24.0;
	static constexpr double InfoLine = 15.0;
	static constexpr double HeaderHeight = TitleBand + 4.0 + 2.0 * InfoLine + 6.0;
	static constexpr double PinRow = 18.0;
	static constexpr double GridMinor = 16.0;
	static constexpr double GridMajor = 128.0;
	static constexpr double GroupGap = 48.0;
	static constexpr double ColumnGap = 160.0;
	static constexpr float MinZoom = 0.2f;
	static constexpr float MaxZoom = 2.5f;

	SMapForgeWorldView* View = nullptr;
	TArray<FBox> Boxes;
	TArray<FLinkLine> LinkLines;
	FVector2D Offset = FVector2D(60.0, 60.0);
	float Zoom = 1.f;
	FVector2D LastSize = FVector2D::ZeroVector;
	bool bFramePending = true;
	bool bFrameSelectedOnly = false;

	FSlateRoundedBoxBrush RoundBrush = FSlateRoundedBoxBrush(FLinearColor::White, 6.f);
	FSlateRoundedBoxBrush BandBrush = FSlateRoundedBoxBrush(FLinearColor::White, FVector4(5.0, 5.0, 0.0, 0.0));
	FSlateRoundedBoxBrush ChipBrush = FSlateRoundedBoxBrush(FLinearColor::White, 4.f);

	bool bHovered = false;
	FName HoverNode;
	FName HoverPinKey;
	FName HoverBox;
	int32 HoverLink = INDEX_NONE;

	EDrag Drag = EDrag::None;
	bool bMoved = false;
	bool bRightDown = false;
	bool bMarqueeAdd = false;
	bool bCollapseOnRelease = false;
	FVector2D MouseLocal = FVector2D::ZeroVector;
	FVector2D DownLocal = FVector2D::ZeroVector;
	FName DragNode;
	FName DragPin;
	FVector2D DragStart = FVector2D::ZeroVector;
	TArray<FVector2D> BoxOrigins;

	struct FContextMenuRequest
	{
		FName Node;
		int32 LinkIndex = INDEX_NONE;
		FVector2D GraphPos = FVector2D::ZeroVector;
		FVector2D ScreenPos = FVector2D::ZeroVector;
	};
	FContextMenuRequest ContextMenuRequest;
	bool bContextMenuPending = false;
};

void SMapForgeWorldView::Construct(const FArguments& InArgs, UMapForgeWorldAsset* InAsset)
{
	Asset = InAsset;
	OnSelectionChanged = InArgs._OnSelectionChanged;
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SAssignNew(Canvas, SMapForgeWorldCanvas, this)
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBorder)
			.BorderImage(FAppStyle::GetBrush("Brushes.Panel"))
			.Padding(FMargin(8.f, 4.f))
			[
				SNew(SBox).MaxDesiredHeight(110.f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()
					[
						SAssignNew(Messages, STextBlock).AutoWrapText(true)
					]
				]
			]
		]
	];
	Refresh();
}

void SMapForgeWorldView::SetWorldSeed(int32 Seed)
{
	if (WorldSeed != Seed)
	{
		WorldSeed = Seed;
		Refresh();
	}
}

void SMapForgeWorldView::SetShowRolled(bool bShow)
{
	if (bShowRolled != bShow)
	{
		bShowRolled = bShow;
		Refresh();
	}
}

void SMapForgeWorldView::ZoomToFit()
{
	Canvas->Frame(/*bSelectedOnly*/ !SelectedNodes.IsEmpty());
}

void SMapForgeWorldView::AutoArrange()
{
	if (UMapForgeWorldAsset* World = Asset.Get())
	{
		MoveNodes(Canvas->ComputeArrangement(*World));
		Canvas->Frame(/*bSelectedOnly*/ false);
	}
}

void SMapForgeWorldView::FocusNextProblem()
{
	TArray<FName> Nodes;
	for (const EMapForgeSeverity Severity : { EMapForgeSeverity::Error, EMapForgeSeverity::Warning })
	{
		for (const FMapForgeWorldIssue& Issue : Issues)
		{
			if (Issue.Severity == Severity && !Issue.Node.IsNone() && Asset.IsValid() && Asset->FindNode(Issue.Node))
			{
				Nodes.AddUnique(Issue.Node);
			}
		}
	}
	if (Nodes.IsEmpty())
	{
		return;
	}
	NextProblem = NextProblem % Nodes.Num();
	SelectNode(Nodes[NextProblem++]);
	Canvas->Frame(/*bSelectedOnly*/ true);
}

void SMapForgeWorldView::Refresh()
{
	UMapForgeWorldAsset* World = Asset.Get();
	if (!World || !Canvas)
	{
		return;
	}
	SelectedNodes.RemoveAll([World](FName Id) { return !World->FindNode(Id); });
	if (!SelectedNode.IsNone() && !World->FindNode(SelectedNode))
	{
		SelectedNode = SelectedNodes.IsEmpty() ? NAME_None : SelectedNodes.Last();
	}
	if (SelectedLink != INDEX_NONE && !World->Links.IsValidIndex(SelectedLink))
	{
		SelectedLink = INDEX_NONE;
	}
	Rolled = World->Roll(WorldSeed);
	Issues.Reset();
	World->Validate(Issues);
	Canvas->SetData(World, Rolled, Issues, bShowRolled);

	NumErrors = 0;
	NumWarnings = 0;
	FString Text = FString::Printf(TEXT("World seed %d rolls %d maps (%d side areas), %d links."), WorldSeed, Rolled.Nodes.Num(),
		Rolled.Nodes.FilterByPredicate([](const FMapForgeRolledNode& N) { return N.IsSideArea(); }).Num(), Rolled.Links.Num() / 2);
	for (const EMapForgeSeverity Severity : { EMapForgeSeverity::Error, EMapForgeSeverity::Warning })
	{
		for (const FMapForgeWorldIssue& Issue : Issues)
		{
			if (Issue.Severity == Severity)
			{
				(Severity == EMapForgeSeverity::Error ? NumErrors : NumWarnings)++;
				Text += (Severity == EMapForgeSeverity::Error ? TEXT("\nError: ") : TEXT("\nWarning: ")) + Issue.Message;
			}
		}
	}
	if (Issues.IsEmpty())
	{
		Text += TEXT("  No problems found.");
	}
	Messages->SetText(FText::FromString(Text));
	Messages->SetColorAndOpacity(NumErrors > 0 ? FLinearColor(1.f, 0.45f, 0.35f) : (NumWarnings > 0 ? FLinearColor(1.f, 0.85f, 0.35f) : FLinearColor(0.7f, 0.9f, 0.7f)));
}

void SMapForgeWorldView::NotifySelection()
{
	OnSelectionChanged.ExecuteIfBound(SelectedNode, SelectedLink);
}

void SMapForgeWorldView::SelectNode(FName Node)
{
	const bool bSame = SelectedNode == Node && SelectedLink == INDEX_NONE && SelectedNodes.Num() == (Node.IsNone() ? 0 : 1);
	SelectedNodes.Reset();
	if (!Node.IsNone())
	{
		SelectedNodes.Add(Node);
	}
	if (!bSame)
	{
		SelectedNode = Node;
		SelectedLink = INDEX_NONE;
		NotifySelection();
	}
}

void SMapForgeWorldView::ToggleNodeSelection(FName Node)
{
	if (Node.IsNone())
	{
		return;
	}
	if (SelectedNodes.Remove(Node) == 0)
	{
		SelectedNodes.Add(Node);
	}
	const FName Primary = SelectedNodes.IsEmpty() ? NAME_None : SelectedNodes.Last();
	if (Primary != SelectedNode || SelectedLink != INDEX_NONE)
	{
		SelectedNode = Primary;
		SelectedLink = INDEX_NONE;
		NotifySelection();
	}
}

void SMapForgeWorldView::SelectNodes(const TArray<FName>& Nodes, bool bAdd)
{
	if (!bAdd)
	{
		SelectedNodes.Reset();
	}
	for (const FName Node : Nodes)
	{
		SelectedNodes.AddUnique(Node);
	}
	const FName Primary = SelectedNodes.IsEmpty() ? NAME_None : (SelectedNodes.Contains(SelectedNode) ? SelectedNode : SelectedNodes[0]);
	if (Primary != SelectedNode || SelectedLink != INDEX_NONE)
	{
		SelectedNode = Primary;
		SelectedLink = INDEX_NONE;
		NotifySelection();
	}
}

void SMapForgeWorldView::SelectLink(int32 LinkIndex)
{
	SelectedNodes.Reset();
	if (SelectedLink != LinkIndex || !SelectedNode.IsNone())
	{
		SelectedNode = NAME_None;
		SelectedLink = LinkIndex;
		NotifySelection();
	}
}

void SMapForgeWorldView::ClearSelection()
{
	SelectedNodes.Reset();
	if (!SelectedNode.IsNone() || SelectedLink != INDEX_NONE)
	{
		SelectedNode = NAME_None;
		SelectedLink = INDEX_NONE;
		NotifySelection();
	}
}

namespace UE::MapForge::Editor::WorldViewPrivate
{
	/** Opens a transaction on the asset; the destructor broadcasts the change (refreshing the editor). */
	struct FAssetEdit
	{
		FAssetEdit(UMapForgeWorldAsset& InAsset, const FText& Description)
			: Transaction(Description), Asset(InAsset)
		{
			Asset.Modify();
		}
		~FAssetEdit()
		{
			Asset.PostEditChange();
		}
		FScopedTransaction Transaction;
		UMapForgeWorldAsset& Asset;
	};
}

void SMapForgeWorldView::AddMap(UMapForgeMapType* MapType, const FVector2D& GraphPosition)
{
	UMapForgeWorldAsset* World = Asset.Get();
	if (!World)
	{
		return;
	}
	FName NewId;
	{
		UE::MapForge::Editor::WorldViewPrivate::FAssetEdit Edit(*World, LOCTEXT("AddMap", "Add Map"));
		// Keep auto-placed maps where they are drawn now.
		for (const TPair<FName, FVector2D>& Pair : Canvas->GetAuthoredPositions())
		{
			if (FMapForgeWorldNode* Node = World->Nodes.FindByPredicate([&](const FMapForgeWorldNode& N) { return N.Id == Pair.Key; }))
			{
				Node->EditorPosition = Pair.Value;
			}
		}
		FString Base = MapType ? MapType->GetName() : TEXT("Map");
		Base.RemoveFromStart(TEXT("MFMT_"));
		Base.RemoveFromStart(TEXT("Example_"));
		const FVector2D Position = bSnapToGrid ? SMapForgeWorldCanvas::SnapToGrid(GraphPosition) : GraphPosition;
		const int32 Index = World->AddNode(FName(*Base), MapType, Position.IsNearlyZero() ? FVector2D(1.0, 1.0) : Position);
		NewId = World->Nodes[Index].Id;
	}
	Refresh();
	SelectNode(NewId);
}

void SMapForgeWorldView::DeleteSelection()
{
	if (!SelectedNodes.IsEmpty())
	{
		DeleteNodes(TArray<FName>(SelectedNodes));
	}
	else if (SelectedLink != INDEX_NONE)
	{
		DeleteLink(SelectedLink);
	}
}

void SMapForgeWorldView::DeleteNodes(const TArray<FName>& Nodes)
{
	UMapForgeWorldAsset* World = Asset.Get();
	if (!World || Nodes.IsEmpty())
	{
		return;
	}
	{
		UE::MapForge::Editor::WorldViewPrivate::FAssetEdit Edit(*World, Nodes.Num() == 1 ? LOCTEXT("DeleteMap", "Delete Map") : LOCTEXT("DeleteMaps", "Delete Maps"));
		for (const FName Node : Nodes)
		{
			World->RemoveNode(Node);
		}
	}
	ClearSelection();
	Refresh();
}

void SMapForgeWorldView::DeleteLink(int32 LinkIndex)
{
	UMapForgeWorldAsset* World = Asset.Get();
	if (World && World->Links.IsValidIndex(LinkIndex))
	{
		{
			UE::MapForge::Editor::WorldViewPrivate::FAssetEdit Edit(*World, LOCTEXT("DeleteLink", "Delete Link"));
			World->Links.RemoveAt(LinkIndex);
		}
		ClearSelection();
		Refresh();
	}
}

void SMapForgeWorldView::SetStartNode(FName Node)
{
	if (UMapForgeWorldAsset* World = Asset.Get())
	{
		{
			UE::MapForge::Editor::WorldViewPrivate::FAssetEdit Edit(*World, LOCTEXT("SetStart", "Set Start Map"));
			World->StartNode = Node;
		}
		Refresh();
	}
}

void SMapForgeWorldView::AddSideAreaRule(FName Node)
{
	UMapForgeWorldAsset* World = Asset.Get();
	if (!World || !World->FindNode(Node))
	{
		return;
	}
	{
		UE::MapForge::Editor::WorldViewPrivate::FAssetEdit Edit(*World, LOCTEXT("AddSideRule", "Add Side-Area Rule"));
		FMapForgeSideAreaRules* Rules = World->FindSideAreaRules(Node);
		if (!Rules)
		{
			Rules = &World->SideAreas.AddDefaulted_GetRef();
			Rules->Node = Node;
		}
		FMapForgeSideAreaRule& Rule = Rules->Rules.AddDefaulted_GetRef();
		// Default to the first slot of the map whose count the rule can set and that no rule uses yet.
		TArray<FMapForgePortalSlotInfo> Slots;
		if (const FMapForgeWorldNode* Parent = World->FindNode(Node); Parent && Parent->MapType)
		{
			Parent->MapType->GetPortalSlots(Slots);
		}
		for (const FMapForgePortalSlotInfo& Slot : Slots)
		{
			const bool bUsed = Rules->Rules.ContainsByPredicate([&](const FMapForgeSideAreaRule& R) { return &R != &Rule && R.PortalSlot == Slot.Key; });
			if (Slot.CountVariable.IsValid() && !bUsed)
			{
				Rule.PortalSlot = Slot.Key;
				break;
			}
		}
	}
	Refresh();
	SelectNode(NAME_None);
	SelectNode(Node);
}

void SMapForgeWorldView::Connect(FName FromNode, FName FromPortal, FName ToNode, FName ToPortal)
{
	if (UMapForgeWorldAsset* World = Asset.Get())
	{
		int32 Index = INDEX_NONE;
		{
			UE::MapForge::Editor::WorldViewPrivate::FAssetEdit Edit(*World, LOCTEXT("Connect", "Link Portals"));
			Index = World->ConnectPortals(FromNode, FromPortal, ToNode, ToPortal);
		}
		Refresh();
		if (Index != INDEX_NONE)
		{
			SelectLink(Index);
		}
	}
}

void SMapForgeWorldView::Disconnect(FName Node, FName Portal)
{
	if (UMapForgeWorldAsset* World = Asset.Get())
	{
		{
			UE::MapForge::Editor::WorldViewPrivate::FAssetEdit Edit(*World, LOCTEXT("Disconnect", "Unlink Portal"));
			World->DisconnectPortal(Node, Portal);
		}
		ClearSelection();
		Refresh();
	}
}

void SMapForgeWorldView::MoveNodes(const TMap<FName, FVector2D>& Positions)
{
	if (UMapForgeWorldAsset* World = Asset.Get())
	{
		{
			UE::MapForge::Editor::WorldViewPrivate::FAssetEdit Edit(*World, LOCTEXT("MoveMaps", "Move Maps"));
			for (FMapForgeWorldNode& Node : World->Nodes)
			{
				if (const FVector2D* P = Positions.Find(Node.Id))
				{
					// (0, 0) means "not placed yet": nudge it.
					Node.EditorPosition = P->IsNearlyZero() ? FVector2D(1.0, 1.0) : *P;
				}
			}
		}
		Refresh();
	}
}

TSharedPtr<SWidget> SMapForgeWorldView::MakeContextMenu(FName Node, int32 LinkIndex, const FVector2D& GraphPosition)
{
	UMapForgeWorldAsset* World = Asset.Get();
	if (!World)
	{
		return nullptr;
	}
	FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
	const FName Style = FAppStyle::GetAppStyleSetName();
	if (!Node.IsNone() && SelectedNodes.Num() > 1 && IsNodeSelected(Node))
	{
		Menu.BeginSection(NAME_None, FText::Format(LOCTEXT("MultiSection", "{0} Maps"), SelectedNodes.Num()));
		Menu.AddMenuEntry(LOCTEXT("FrameSelected", "Frame Selected"), FText::GetEmpty(), FSlateIcon(Style, "Icons.Fullscreen"),
			FUIAction(FExecuteAction::CreateLambda([this] { ZoomToFit(); })));
		Menu.AddMenuEntry(FText::Format(LOCTEXT("DeleteMapsEntry", "Delete {0} Maps"), SelectedNodes.Num()),
			LOCTEXT("DeleteMapsTip", "Removes the maps with their links and side-area rules."), FSlateIcon(Style, "Icons.Delete"),
			FUIAction(FExecuteAction::CreateLambda([this] { DeleteNodes(TArray<FName>(SelectedNodes)); })));
		Menu.EndSection();
	}
	else if (!Node.IsNone())
	{
		Menu.BeginSection(NAME_None, FText::FromName(Node));
		Menu.AddMenuEntry(LOCTEXT("SetStartEntry", "Set As Start Map"), LOCTEXT("SetStartTip", "Sessions start here."), FSlateIcon(Style, "Icons.Play"),
			FUIAction(FExecuteAction::CreateLambda([this, Node] { SetStartNode(Node); }), FCanExecuteAction::CreateLambda([World, Node] { return World->GetStartNode() != Node; })));
		Menu.AddMenuEntry(LOCTEXT("AddRuleEntry", "Add Side-Area Rule"), LOCTEXT("AddRuleTip", "Optional side areas rolled per world seed (edit them in the Selection panel)."),
			FSlateIcon(Style, "Icons.Plus"), FUIAction(FExecuteAction::CreateLambda([this, Node] { AddSideAreaRule(Node); })));
		Menu.AddMenuEntry(LOCTEXT("PreviewEntry", "Preview With This Seed"), LOCTEXT("PreviewTip", "Generate this map in the level's preview actor and move the viewport to it."),
			FSlateIcon(Style, "PlayWorld.PlayInViewport"), FUIAction(FExecuteAction::CreateLambda([this, Node] { OpenPreview(Node); })));
		Menu.EndSection();

		TArray<FName> LinkedPortals;
		for (const FMapForgeWorldLink& Link : World->Links)
		{
			if (Link.FromNode == Node) { LinkedPortals.AddUnique(Link.FromPortal); }
			if (Link.ToNode == Node) { LinkedPortals.AddUnique(Link.ToPortal); }
		}
		if (!LinkedPortals.IsEmpty())
		{
			Menu.BeginSection(NAME_None, LOCTEXT("LinksSection", "Links"));
			for (const FName Portal : LinkedPortals)
			{
				Menu.AddMenuEntry(FText::Format(LOCTEXT("UnlinkEntry", "Unlink Portal {0}"), FText::FromName(Portal)), FText::GetEmpty(), FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([this, Node, Portal] { Disconnect(Node, Portal); })));
			}
			Menu.EndSection();
		}

		Menu.BeginSection(NAME_None);
		Menu.AddMenuEntry(LOCTEXT("DeleteMapEntry", "Delete Map"), LOCTEXT("DeleteMapTip", "Removes the map with its links and side-area rules."),
			FSlateIcon(Style, "Icons.Delete"), FUIAction(FExecuteAction::CreateLambda([this, Node] { DeleteNodes({ Node }); })));
		Menu.EndSection();
	}
	else if (LinkIndex != INDEX_NONE)
	{
		Menu.AddMenuEntry(LOCTEXT("DeleteLinkEntry", "Delete Link"), FText::GetEmpty(), FSlateIcon(Style, "Icons.Delete"),
			FUIAction(FExecuteAction::CreateLambda([this, LinkIndex] { DeleteLink(LinkIndex); })));
	}
	else
	{
		Menu.BeginSection(NAME_None, LOCTEXT("ViewSection", "View"));
		Menu.AddMenuEntry(LOCTEXT("ArrangeEntry", "Auto Arrange"), LOCTEXT("ArrangeTip", "Place the maps in columns by link distance from the start map."),
			FSlateIcon(Style, "Icons.Layout"), FUIAction(FExecuteAction::CreateLambda([this] { AutoArrange(); })));
		Menu.AddMenuEntry(LOCTEXT("FitEntry", "Zoom to Fit"), FText::GetEmpty(), FSlateIcon(Style, "Icons.Fullscreen"),
			FUIAction(FExecuteAction::CreateLambda([this] { Canvas->Frame(false); })));
		Menu.EndSection();

		Menu.BeginSection(NAME_None, LOCTEXT("AddMapSection", "Add Map (pick its Map Type)"));
		FAssetPickerConfig Picker;
		Picker.Filter.ClassPaths.Add(UMapForgeMapType::StaticClass()->GetClassPathName());
		Picker.Filter.bRecursiveClasses = true;
		Picker.InitialAssetViewType = EAssetViewType::List;
		Picker.bAllowNullSelection = false;
		Picker.bFocusSearchBoxWhenOpened = true;
		Picker.OnAssetSelected = FOnAssetSelected::CreateLambda([this, GraphPosition](const FAssetData& AssetData)
		{
			FSlateApplication::Get().DismissAllMenus();
			AddMap(Cast<UMapForgeMapType>(AssetData.GetAsset()), GraphPosition);
		});
		FContentBrowserModule& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser"));
		Menu.AddWidget(SNew(SBox).WidthOverride(320.f).HeightOverride(360.f)[ContentBrowser.Get().CreateAssetPicker(Picker)], FText::GetEmpty(), /*bNoIndent*/ true);
		Menu.EndSection();
	}
	return Menu.MakeWidget();
}

void SMapForgeWorldView::OpenPreview(FName AuthoredNode) const
{
	if (const FMapForgeRolledNode* Node = Rolled.FindNode(AuthoredNode))
	{
		OpenPreview(*Node);
	}
}

void SMapForgeWorldView::OpenPreview(const FMapForgeRolledNode& Node) const
{
	UWorld* EditorWorld = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
	if (!EditorWorld || !Node.MapType)
	{
		return;
	}
	static const FName PreviewName(TEXT("MapForgeNetworkPreview"));
	AMapForgePreviewActor* Preview = nullptr;
	for (TActorIterator<AMapForgePreviewActor> It(EditorWorld); It; ++It)
	{
		if (It->GetFName() == PreviewName)
		{
			Preview = *It;
			break;
		}
	}
	if (!Preview)
	{
		FActorSpawnParameters Params;
		Params.Name = PreviewName;
		// Not saved with the level: it only shows what a world seed produces.
		Params.ObjectFlags = RF_Transient;
		Preview = EditorWorld->SpawnActor<AMapForgePreviewActor>(AMapForgePreviewActor::StaticClass(), FTransform::Identity, Params);
		if (!Preview)
		{
			return;
		}
		Preview->SetActorLabel(TEXT("MapForge Network Preview"), /*bMarkDirty*/ false);
		Preview->bGenerateOnBeginPlay = false;
	}
	Preview->MapType = Node.MapType;
	Preview->Seed = Node.Seed;
	Preview->VariableOverrides = Node.VariableOverrides;
	Preview->Stage = EMapForgePreviewStage::Full;
	Preview->Generate();

	GEditor->SelectNone(/*bNoteSelectionChange*/ false, /*bDeselectBSPSurfs*/ true);
	GEditor->SelectActor(Preview, /*bInSelected*/ true, /*bNotify*/ true);
	GEditor->MoveViewportCamerasToActor(*Preview, /*bActiveViewportOnly*/ false);
}

#undef LOCTEXT_NAMESPACE
