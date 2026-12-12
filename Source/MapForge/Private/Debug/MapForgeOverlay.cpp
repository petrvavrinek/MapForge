#include "Debug/MapForgeOverlay.h"

#include "MapForgeGameplayTags.h"
#include "Util/MapForgeNodeUtil.h"

uint32 FMapForgeOverlayOptions::GetSignature() const
{
	const uint32 Flags = uint32(bBounds) | uint32(bRegions) << 1 | uint32(bHeightField) << 2 | uint32(bPaths) << 3
		| uint32(bPOIs) << 4 | uint32(bPortals) << 5 | uint32(bAnchors) << 6 | uint32(bLabels) << 7;
	uint32 Hash = HashCombine(Flags, GetTypeHash(Mask));
	Hash = HashCombine(Hash, GetTypeHash(HeightFieldResolution));
	Hash = HashCombine(Hash, GetTypeHash(HeightOffset));
	Hash = HashCombine(Hash, GetTypeHash(Thickness));
	return HashCombine(Hash, GetTypeHash(DepthPriority));
}

FMapForgeOverlayBuilder::FMapForgeOverlayBuilder(const FMapLayout& InLayout, const FTransform& InTransform, const FMapForgeOverlayOptions& InOptions)
	: Layout(InLayout)
	, Transform(InTransform)
	, Options(InOptions)
{
	const FMapHeightField& HF = Layout.HeightField;
	Step = HF.IsValid() ? FMath::Max(HF.CellSize * 2.0, 200.0) : TNumericLimits<double>::Max();
}

FVector FMapForgeOverlayBuilder::ToWorld(const FVector2D& P, float ZOffset) const
{
	return Transform.TransformPosition(FVector(P.X, P.Y, Layout.HeightField.SampleHeight(P) + ZOffset));
}

void FMapForgeOverlayBuilder::AddStrip(TConstArrayView<FVector2D> Points, bool bClosed, const FLinearColor& Color)
{
	const int32 Num = Points.Num();
	if (Num < 2)
	{
		return;
	}
	const int32 NumSegments = bClosed ? Num : Num - 1;
	for (int32 I = 0; I < NumSegments; ++I)
	{
		const FVector2D A = Points[I];
		const FVector2D B = Points[(I + 1) % Num];
		const int32 Subdiv = FMath::Clamp(FMath::CeilToInt32(FVector2D::Distance(A, B) / Step), 1, 64);
		FVector Prev = ToWorld(A, Options.HeightOffset);
		for (int32 S = 1; S <= Subdiv; ++S)
		{
			const FVector Next = ToWorld(FMath::Lerp(A, B, double(S) / Subdiv), Options.HeightOffset);
			Lines.Emplace(Prev, Next, Color, 0.f, Options.Thickness, Options.DepthPriority);
			Prev = Next;
		}
	}
}

void FMapForgeOverlayBuilder::AddLabel(const FVector2D& P, const FString& Text, const FLinearColor& Color)
{
	if (Options.bLabels)
	{
		Labels.Add({ ToWorld(P, Options.HeightOffset * 4.f), Text, Color.ToFColor(true) });
	}
}

void FMapForgeOverlayBuilder::AddCross(const FVector2D& P, double Size, const FLinearColor& Color)
{
	AddStrip({ P - FVector2D(Size, 0.0), P + FVector2D(Size, 0.0) }, false, Color);
	AddStrip({ P - FVector2D(0.0, Size), P + FVector2D(0.0, Size) }, false, Color);
}

void FMapForgeOverlayBuilder::AddHeightField()
{
	const FMapHeightField& HF = Layout.HeightField;
	const FMapMask* ColorMask = Options.Mask.IsNone() ? nullptr : Layout.FindMask(Options.Mask);
	if ((!Options.bHeightField && !ColorMask) || !HF.IsValid())
	{
		return;
	}
	const int32 Stride = FMath::Max(1, FMath::DivideAndRoundUp(FMath::Max(HF.NumVertsX, HF.NumVertsY), FMath::Max(Options.HeightFieldResolution, 2)));
	const FVector2f Range = HF.GetHeightRange();
	const float InvRange = Range.Y > Range.X ? 1.f / (Range.Y - Range.X) : 0.f;
	// A mask over realized terrain must float above it to be seen.
	const float ZOffset = ColorMask ? Options.HeightOffset * 0.5f : 0.f;
	auto Vertex = [&](int32 X, int32 Y)
	{
		const FVector2D P = HF.GetVertexPosition(X, Y);
		return Transform.TransformPosition(FVector(P.X, P.Y, HF.GetHeight(X, Y) + ZOffset));
	};
	auto Color = [&](int32 X, int32 Y)
	{
		return ColorMask ? MaskColor(ColorMask->Sample(HF.GetVertexPosition(X, Y))) : HeightColor((HF.GetHeight(X, Y) - Range.X) * InvRange);
	};
	for (int32 Y = 0; Y < HF.NumVertsY; Y += Stride)
	{
		for (int32 X = 0; X < HF.NumVertsX; X += Stride)
		{
			const FVector P = Vertex(X, Y);
			const FLinearColor C = Color(X, Y);
			if (X + Stride < HF.NumVertsX) { Lines.Emplace(P, Vertex(X + Stride, Y), C, 0.f, 0.f, Options.DepthPriority); }
			if (Y + Stride < HF.NumVertsY) { Lines.Emplace(P, Vertex(X, Y + Stride), C, 0.f, 0.f, Options.DepthPriority); }
		}
	}
}

void FMapForgeOverlayBuilder::BuildLayout()
{
	using UE::MapForge::NodeUtil::Pos2D;

	AddHeightField();

	if (Options.bRegions)
	{
		for (const FMapRegion& Region : Layout.Regions)
		{
			AddStrip(Region.Polygon, true, RegionColor(Region));
		}
	}

	if (Options.bBounds && Layout.Header.Bounds.bIsValid)
	{
		const FBox2D& B = Layout.Header.Bounds;
		const TArray<FVector2D> Rect = { B.Min, FVector2D(B.Max.X, B.Min.Y), B.Max, FVector2D(B.Min.X, B.Max.Y) };
		AddStrip(Rect, true, FLinearColor(1.f, 0.2f, 0.1f));
		if (Layout.Header.Boundary.Num() >= 3)
		{
			AddStrip(Layout.Header.Boundary, true, FLinearColor(1.f, 0.85f, 0.1f));
		}
	}

	if (Options.bPaths)
	{
		for (const FMapPath& Path : Layout.Paths)
		{
			const FLinearColor Color = PathColor(Path.Type);
			const int32 Num = Path.Points.Num();
			TArray<FVector2D> Center, Left, Right;
			for (int32 I = 0; I < Num; ++I)
			{
				const FVector2D Prev = Path.Points[Path.bClosed ? (I + Num - 1) % Num : FMath::Max(I - 1, 0)].Pos;
				const FVector2D Next = Path.Points[Path.bClosed ? (I + 1) % Num : FMath::Min(I + 1, Num - 1)].Pos;
				const FVector2D Tangent = (Next - Prev).GetSafeNormal();
				const FVector2D Normal(-Tangent.Y, Tangent.X);
				const FVector2D P = Path.Points[I].Pos;
				Center.Add(P);
				Left.Add(P + Normal * Path.Points[I].Width * 0.5);
				Right.Add(P - Normal * Path.Points[I].Width * 0.5);
			}
			AddStrip(Center, Path.bClosed, Color);
			if (!Path.bClosed)
			{
				AddStrip(Left, false, Color * 0.6f);
				AddStrip(Right, false, Color * 0.6f);
			}
		}
	}

	if (Options.bPOIs)
	{
		for (const FMapPOI& POI : Layout.POIs)
		{
			const FVector2D P = Pos2D(POI.Transform);
			const FLinearColor Color = TagColor(POI.Type, 160);
			if (POI.Footprint.Shape == EMapFootprintShape::Polygon && POI.Footprint.Polygon.Num() >= 3)
			{
				TArray<FVector2D> World;
				for (const FVector2D& L : POI.Footprint.Polygon)
				{
					const FVector W = POI.Transform.TransformPosition(FVector(L.X, L.Y, 0.0));
					World.Add(FVector2D(W.X, W.Y));
				}
				AddStrip(World, true, Color);
			}
			else
			{
				AddStrip(MakeCircle(P, POI.Footprint.Radius), true, Color);
			}
			AddCross(P, 300.0, Color);
			AddLabel(P, FString::Printf(TEXT("%s L%d"), *TagLeaf(POI.Type), POI.AreaLevel), Color);
		}
	}

	if (Options.bPortals)
	{
		const FLinearColor Color(0.2f, 1.f, 0.9f);
		for (const FMapPortal& Portal : Layout.Portals)
		{
			const FVector2D P = Pos2D(Portal.Transform);
			const FVector2D F = UE::MapForge::NodeUtil::Forward2D(Portal.Transform);
			const FVector2D S(-F.Y, F.X);
			AddStrip(MakeCircle(P, 900.0), true, Color);
			const FVector2D Tip = P + F * 2000.0;
			AddStrip({ P, Tip }, false, Color);
			AddStrip({ Tip - F * 500.0 + S * 350.0, Tip, Tip - F * 500.0 - S * 350.0 }, false, Color);
			AddLabel(P - F * 900.0, Portal.Key.ToString(), Color);
		}
	}

	if (Options.bAnchors)
	{
		const TArray<FMapAnchor>& Anchors = Options.AnchorsOverride ? *Options.AnchorsOverride : Layout.Anchors;
		for (const FMapAnchor& Anchor : Anchors)
		{
			const FVector2D P = Pos2D(Anchor.Transform);
			const FLinearColor Color = Anchor.Tag.MatchesTag(MapForgeTags::Anchor_EnemyCamp) ? FLinearColor(1.f, 0.15f, 0.15f) : TagColor(Anchor.Tag, 120);
			if (Anchor.Radius > 0.f)
			{
				AddStrip(MakeCircle(P, Anchor.Radius, 24), true, Color);
			}
			AddCross(P, 150.0, Color);
			const bool bMinor = Anchor.Tag.MatchesTag(MapForgeTags::Anchor_PlayerStart) || Anchor.Tag.MatchesTag(MapForgeTags::Anchor_PortalArrival);
			if (!bMinor)
			{
				AddLabel(P + FVector2D(0.0, Anchor.Radius + 200.0), FString::Printf(TEXT("%s L%d"), *TagLeaf(Anchor.Tag), Anchor.AreaLevel), Color);
			}
		}
	}
}

TArray<FVector2D> FMapForgeOverlayBuilder::MakeCircle(const FVector2D& Center, double Radius, int32 Segments)
{
	TArray<FVector2D> Out;
	Out.Reserve(Segments);
	for (int32 I = 0; I < Segments; ++I)
	{
		const double A = UE_DOUBLE_TWO_PI * I / Segments;
		Out.Add(Center + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Radius);
	}
	return Out;
}

FLinearColor FMapForgeOverlayBuilder::HeightColor(float T)
{
	static const FLinearColor Stops[] = {
		FLinearColor(0.05f, 0.15f, 0.55f),
		FLinearColor(0.15f, 0.55f, 0.2f),
		FLinearColor(0.5f, 0.35f, 0.18f),
		FLinearColor(0.95f, 0.95f, 0.95f)
	};
	const float Scaled = FMath::Clamp(T, 0.f, 1.f) * 3.f;
	const int32 Index = FMath::Min(FMath::FloorToInt32(Scaled), 2);
	return FMath::Lerp(Stops[Index], Stops[Index + 1], Scaled - float(Index));
}

FLinearColor FMapForgeOverlayBuilder::MaskColor(float T)
{
	// Blue -> green -> yellow -> red.
	static const FLinearColor Stops[] = {
		FLinearColor(0.1f, 0.1f, 0.5f),
		FLinearColor(0.1f, 0.6f, 0.6f),
		FLinearColor(0.4f, 0.85f, 0.2f),
		FLinearColor(1.f, 0.85f, 0.1f),
		FLinearColor(0.9f, 0.15f, 0.1f)
	};
	const float Scaled = FMath::Clamp(T, 0.f, 1.f) * 4.f;
	const int32 Index = FMath::Min(FMath::FloorToInt32(Scaled), 3);
	return FMath::Lerp(Stops[Index], Stops[Index + 1], Scaled - float(Index));
}

FLinearColor FMapForgeOverlayBuilder::TagColor(const FGameplayTag& Tag, uint8 Saturation)
{
	const uint32 Hash = GetTypeHash(Tag.GetTagName().ToString());
	return FLinearColor::MakeFromHSV8(uint8(Hash & 0xff), Saturation, 255);
}

FLinearColor FMapForgeOverlayBuilder::PathColor(const FGameplayTag& Type)
{
	if (Type.MatchesTag(MapForgeTags::Path_Road)) { return FLinearColor(0.95f, 0.5f, 0.15f); }
	if (Type.MatchesTag(MapForgeTags::Path_Trail)) { return FLinearColor(0.95f, 0.85f, 0.45f); }
	if (Type.MatchesTag(MapForgeTags::Path_River) || Type.MatchesTag(MapForgeTags::Path_Lake)) { return FLinearColor(0.15f, 0.45f, 1.f); }
	return TagColor(Type);
}

FLinearColor FMapForgeOverlayBuilder::RegionColor(const FMapRegion& Region)
{
	if (Region.Tags.IsEmpty())
	{
		return FLinearColor(0.7f, 0.7f, 0.7f);
	}
	const uint32 Hash = GetTypeHash(Region.Tags.First().GetTagName().ToString());
	// Slight brightness variation per region so neighbouring cells with the same tag stay distinguishable.
	const uint8 Value = uint8(200 + (Region.Id.Value % 56));
	return FLinearColor::MakeFromHSV8(uint8(Hash & 0xff), 190, Value);
}

FString FMapForgeOverlayBuilder::TagLeaf(const FGameplayTag& Tag)
{
	FString Name = Tag.GetTagName().ToString();
	int32 Dot;
	return Name.FindLastChar(TEXT('.'), Dot) ? Name.RightChop(Dot + 1) : Name;
}
