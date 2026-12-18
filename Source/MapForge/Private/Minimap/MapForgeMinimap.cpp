#include "Minimap/MapForgeMinimap.h"

#include "Layout/MapForgeLayout.h"
#include "MapForgeGameplayTags.h"
#include "Realization/MapForgeTheme.h"
#include "Util/MapForgeNodeUtil.h"

namespace UE::MapForge::MinimapPrivate
{
	const FName WallMaskName = TEXT("WallSDF");
	const FName CliffMaskName = TEXT("Cliff");
	constexpr uint8 RoadValue = 255;
	constexpr uint8 TrailValue = 160;

	void FillPath(const FMapForgeGrid& Grid, const FMapPath& Path, TArray<uint8>& Values, const uint8 Value)
	{
		TArray<FVector2D> Points;
		TArray<float> HalfWidths;
		for (const FMapPathPoint& Point : Path.Points)
		{
			Points.Add(Point.Pos);
			// Never thinner than a pixel, or the line would have gaps.
			HalfWidths.Add(FMath::Max(Point.Width * 0.5f, float(Grid.CellSize) * 0.75f));
		}
		Raster::FillPolyline(Grid, Points, HalfWidths, Path.bClosed, Values, Value);
	}

	uint8 MoveTowards(const uint8 Value, const uint8 Target, const int32 Amount)
	{
		return uint8(Value < Target ? FMath::Min<int32>(Value + Amount, Target) : FMath::Max<int32>(Value - Amount, Target));
	}

	/** Value of a fog grid at a place, 0 outside of it. */
	uint8 ReadCell(const FMapForgeGrid& Grid, const TArray<uint8>& Values, const FVector2D& Position)
	{
		const int32 X = FMath::RoundToInt32((Position.X - Grid.Origin.X) / Grid.CellSize);
		const int32 Y = FMath::RoundToInt32((Position.Y - Grid.Origin.Y) / Grid.CellSize);
		return Grid.Contains(X, Y) ? Values[Grid.Index(X, Y)] : 0;
	}

	/** Cells of CellSize, or larger ones where the map would be more than MaxSize pixels wide. Invalid if the layout has no bounds. */
	FMapForgeGrid MakeGrid(const FMapLayout& Layout, const double CellSize, const int32 MaxSize)
	{
		const FBox2D& Bounds = Layout.Header.Bounds;
		if (!Bounds.bIsValid || Bounds.GetSize().GetMin() <= 0.0)
		{
			return FMapForgeGrid();
		}
		return FMapForgeGrid::FromBounds(Bounds, FMath::Max3(CellSize, 1.0, Bounds.GetSize().GetMax() / FMath::Max(MaxSize - 2, 1)));
	}

	void Include(FIntRect& Rect, const FIntRect& Other)
	{
		if (Other.Area() <= 0)
		{
			return;
		}
		if (Rect.Area() <= 0)
		{
			Rect = Other;
			return;
		}
		Rect.Union(Other);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Image

FMapForgeMinimapImage FMapForgeMinimapImage::Build(const FMapLayout& Layout, const double CellSize, const int32 MaxSize)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::MinimapPrivate;

	FMapForgeMinimapImage Image;
	Image.Grid = MakeGrid(Layout, CellSize, MaxSize);
	const FMapForgeGrid& Grid = Image.Grid;
	if (!Grid.IsValid())
	{
		return Image;
	}

	TArray<uint8> Inside;
	Inside.Init(Layout.Header.Boundary.IsEmpty() ? 255 : 0, Grid.Num());
	if (!Layout.Header.Boundary.IsEmpty())
	{
		Raster::FillPolygon(Grid, Layout.Header.Boundary, Inside, 255);
	}

	TArray<uint8> Paths;
	TArray<uint8> Water;
	Paths.SetNumZeroed(Grid.Num());
	Water.SetNumZeroed(Grid.Num());
	for (const FMapPath& Path : Layout.Paths)
	{
		if (Path.Type.MatchesTag(MapForgeTags::Path_Trail))
		{
			FillPath(Grid, Path, Paths, TrailValue);
		}
		else if (Path.Type.MatchesTag(MapForgeTags::Path_River))
		{
			FillPath(Grid, Path, Water, 255);
		}
		else if (Path.Type.MatchesTag(MapForgeTags::Path_Lake))
		{
			TArray<FVector2D> Shore;
			for (const FMapPathPoint& Point : Path.Points)
			{
				Shore.Add(Point.Pos);
			}
			Raster::FillPolygon(Grid, Shore, Water, 255);
		}
	}
	// Over the trails, whatever their order in the layout is.
	for (const FMapPath& Path : Layout.Paths)
	{
		if (Path.Type.MatchesTag(MapForgeTags::Path_Road))
		{
			FillPath(Grid, Path, Paths, RoadValue);
		}
	}

	const FMapMask* Walls = Layout.FindMask(WallMaskName);
	const FMapMask* Cliffs = Layout.FindMask(CliffMaskName);
	Image.Pixels.SetNumUninitialized(Grid.Num());
	for (int32 Index = 0; Index < Grid.Num(); ++Index)
	{
		const FVector2D Position = Grid.Position(Index);
		uint8 Floor = Inside[Index];
		if (Walls && Floor)
		{
			// The wall distance is negative on the floor. The edge is spread over two pixels, so it stays smooth when the picture is enlarged.
			Floor = uint8(FMath::RoundToInt32(255.0 * FMath::Clamp(0.5 - Walls->Sample(Position) / (2.0 * Grid.CellSize), 0.0, 1.0)));
		}
		const uint8 Cliff = Cliffs ? uint8(FMath::RoundToInt32(255.f * FMath::Clamp(Cliffs->Sample(Position), 0.f, 1.f))) : 0;
		Image.Pixels[Index] = FColor(Floor, Paths[Index], Water[Index], Cliff);
	}
	return Image;
}

bool FMapForgeMinimapImage::IsFloor(const FVector2D& LocalPosition) const
{
	if (!Grid.IsValid())
	{
		return false;
	}
	const int32 X = FMath::RoundToInt32((LocalPosition.X - Grid.Origin.X) / Grid.CellSize);
	const int32 Y = FMath::RoundToInt32((LocalPosition.Y - Grid.Origin.Y) / Grid.CellSize);
	return Grid.Contains(X, Y) && Pixels[Grid.Index(X, Y)].R >= 128;
}

// ---------------------------------------------------------------------------------------------------------------------
// Ground

FMapForgeMinimapGround FMapForgeMinimapGround::Build(const FMapLayout& Layout, const TConstArrayView<FMapForgeThemeMinimapColor> Colors, const double CellSize, const int32 MaxSize)
{
	FMapForgeMinimapGround Ground;
	Ground.Grid = UE::MapForge::MinimapPrivate::MakeGrid(Layout, CellSize, MaxSize);
	if (!Ground.Grid.IsValid())
	{
		return Ground;
	}
	Ground.Pixels.Init(FColor(0, 0, 0, 0), Ground.Grid.Num());
	if (Colors.IsEmpty())
	{
		return Ground;
	}

	TArray<FColor> RegionColors;
	for (const FMapRegion& Region : Layout.Regions)
	{
		const FMapForgeThemeMinimapColor* Entry = Colors.FindByPredicate([&Region](const FMapForgeThemeMinimapColor& Color)
		{
			return Color.Tag.IsValid() && Region.Tags.HasTag(Color.Tag);
		});
		FColor& Color = RegionColors.Add_GetRef(Entry ? Entry->Color.ToFColorSRGB() : FColor(0, 0, 0, 0));
		Color.A = Entry ? 255 : 0;
	}
	const UE::MapForge::NodeUtil::FRegionLookup Lookup(Layout.Regions);
	for (int32 Index = 0; Index < Ground.Grid.Num(); ++Index)
	{
		if (const int32 Region = Lookup.Find(Ground.Grid.Position(Index)); Region != INDEX_NONE)
		{
			Ground.Pixels[Index] = RegionColors[Region];
		}
	}
	return Ground;
}

// ---------------------------------------------------------------------------------------------------------------------
// Fog

void FMapForgeMinimapFog::Init(const FMapForgeGrid& InGrid)
{
	Grid = InGrid;
	Explored.Reset();
	Visible.Reset();
	Explored.SetNumZeroed(Grid.Num());
	Visible.SetNumZeroed(Grid.Num());
	Pixels.Init(FColor(0, 0, 0, 255), Grid.Num());
	VisibleRect = FIntRect();
	ChangingRect = FIntRect();
}

void FMapForgeMinimapFog::Reveal(const int32 X, const int32 Y, const uint8 Strength)
{
	if (Grid.Contains(X, Y))
	{
		const int32 Index = Grid.Index(X, Y);
		Explored[Index] = 255;
		Visible[Index] = FMath::Max(Visible[Index], Strength);
	}
}

void FMapForgeMinimapFog::Look(const FMapForgeMinimapImage& Image, const FVector2D& LocalPosition, const double Radius)
{
	using namespace UE::MapForge;

	for (int32 Y = VisibleRect.Min.Y; Y < VisibleRect.Max.Y; ++Y)
	{
		FMemory::Memzero(&Visible[Grid.Index(VisibleRect.Min.X, Y)], VisibleRect.Width());
	}
	MinimapPrivate::Include(ChangingRect, VisibleRect);
	VisibleRect = FIntRect();

	// One cell more than the radius: a wall is shown one cell deep.
	FIntPoint Min, Max;
	if (Radius <= 0.0 || !Grid.IsValid() || !Image.Grid.IsValid()
		|| !Grid.CellRange(FBox2D(LocalPosition, LocalPosition).ExpandBy(Radius + Grid.CellSize * 2.0), Min, Max))
	{
		return;
	}
	VisibleRect = FIntRect(Min, Max + FIntPoint(1, 1));
	MinimapPrivate::Include(ChangingRect, VisibleRect);

	// Close enough together that neighbouring rays never skip a cell at the radius.
	const int32 Rays = FMath::CeilToInt32(UE_DOUBLE_TWO_PI * Radius / Grid.CellSize * 1.5);
	const double StepLength = FMath::Min(Image.Grid.CellSize, Grid.CellSize * 0.5);
	const int32 Steps = FMath::CeilToInt32(Radius / StepLength);
	// Somebody who stands against a wall can be in a wall pixel: the first cells never block.
	const double FreeDistance = Image.Grid.CellSize * 2.0;
	for (int32 Ray = 0; Ray < Rays; ++Ray)
	{
		const double Angle = UE_DOUBLE_TWO_PI * Ray / Rays;
		const FVector2D Direction(FMath::Cos(Angle), FMath::Sin(Angle));
		for (int32 Step = 0; Step <= Steps; ++Step)
		{
			const double Distance = Step * StepLength;
			const FVector2D Position = LocalPosition + Direction * Distance;
			const int32 X = FMath::RoundToInt32((Position.X - Grid.Origin.X) / Grid.CellSize);
			const int32 Y = FMath::RoundToInt32((Position.Y - Grid.Origin.Y) / Grid.CellSize);
			const uint8 Strength = uint8(FMath::RoundToInt32(255.0 * (1.0 - Raster::SmoothStep(Radius * 0.75, Radius, Distance))));
			Reveal(X, Y, Strength);
			if (Distance > FreeDistance && !Image.IsFloor(Position))
			{
				// The cells around the hit too, so the outline of the wall is complete.
				for (int32 Offset = 0; Offset < 9; ++Offset)
				{
					Reveal(X + Offset % 3 - 1, Y + Offset / 3 - 1, Strength);
				}
				break;
			}
		}
	}
}

bool FMapForgeMinimapFog::Step(const float DeltaTime, const float FadeSeconds, FIntRect& OutChanged)
{
	using namespace UE::MapForge;

	if (ChangingRect.Area() <= 0)
	{
		return false;
	}
	const int32 Amount = FadeSeconds > 0.f ? FMath::Clamp(FMath::CeilToInt32(255.f * DeltaTime / FadeSeconds), 1, 255) : 255;
	OutChanged = ChangingRect;
	bool bDone = true;
	for (int32 Y = ChangingRect.Min.Y; Y < ChangingRect.Max.Y; ++Y)
	{
		for (int32 X = ChangingRect.Min.X; X < ChangingRect.Max.X; ++X)
		{
			const int32 Index = Grid.Index(X, Y);
			FColor& Pixel = Pixels[Index];
			Pixel.R = MinimapPrivate::MoveTowards(Pixel.R, Explored[Index], Amount);
			Pixel.G = MinimapPrivate::MoveTowards(Pixel.G, Visible[Index], Amount);
			bDone &= Pixel.R == Explored[Index] && Pixel.G == Visible[Index];
		}
	}
	if (bDone)
	{
		ChangingRect = FIntRect();
	}
	return true;
}

bool FMapForgeMinimapFog::IsExplored(const FVector2D& LocalPosition) const
{
	return UE::MapForge::MinimapPrivate::ReadCell(Grid, Explored, LocalPosition) != 0;
}

bool FMapForgeMinimapFog::IsVisible(const FVector2D& LocalPosition) const
{
	return UE::MapForge::MinimapPrivate::ReadCell(Grid, Visible, LocalPosition) != 0;
}

void FMapForgeMinimapFog::Save(FMapForgeSavedExploration& Out) const
{
	Out.SizeX = Grid.SizeX;
	Out.SizeY = Grid.SizeY;
	Out.Bits.Reset();
	Out.Bits.SetNumZeroed(FMath::DivideAndRoundUp(Explored.Num(), 8));
	for (int32 Index = 0; Index < Explored.Num(); ++Index)
	{
		if (Explored[Index])
		{
			Out.Bits[Index / 8] |= uint8(1 << (Index % 8));
		}
	}
}

bool FMapForgeMinimapFog::Restore(const FMapForgeSavedExploration& Saved)
{
	if (Saved.SizeX != Grid.SizeX || Saved.SizeY != Grid.SizeY || Saved.Bits.Num() != FMath::DivideAndRoundUp(Explored.Num(), 8))
	{
		return false;
	}
	for (int32 Index = 0; Index < Explored.Num(); ++Index)
	{
		Explored[Index] = Saved.Bits[Index / 8] & (1 << (Index % 8)) ? 255 : 0;
		Pixels[Index].R = Explored[Index];
	}
	return true;
}
