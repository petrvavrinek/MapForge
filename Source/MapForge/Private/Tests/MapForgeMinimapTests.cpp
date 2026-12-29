#include "Layout/MapForgeLayout.h"
#include "MapForgeGameplayTags.h"
#include "Minimap/MapForgeMinimap.h"
#include "Misc/AutomationTest.h"
#include "Realization/MapForgeTheme.h"

#if WITH_DEV_AUTOMATION_TESTS

namespace UE::MapForge::MinimapTests
{
	constexpr EAutomationTestFlags TestFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter;

	/** 40 x 40 m of floor, cut in two by a wall at X = 0 with a doorway at Y = 1500, and a road along Y = -1000. */
	FMapLayout MakeLayout()
	{
		FMapLayout Layout;
		Layout.Header.Bounds = FBox2D(FVector2D(-2000.0), FVector2D(2000.0));
		const FMapForgeGrid Grid = FMapForgeGrid::FromBounds(Layout.Header.Bounds, 50.0);
		TArray<float> Walls;
		for (int32 Index = 0; Index < Grid.Num(); ++Index)
		{
			const FVector2D P = Grid.Position(Index);
			const bool bWall = FMath::Abs(P.X) <= 100.0 && FMath::Abs(P.Y - 1500.0) > 150.0;
			Walls.Add(bWall ? 100.f : -100.f);
		}
		Layout.Masks.Add(Raster::MakeMask(TEXT("WallSDF"), Grid, MoveTemp(Walls)));

		FMapPath& Road = Layout.Paths.AddDefaulted_GetRef();
		Road.Type = MapForgeTags::Path_Road;
		for (const double X : { -1800.0, -400.0 })
		{
			FMapPathPoint& Point = Road.Points.AddDefaulted_GetRef();
			Point.Pos = FVector2D(X, -1000.0);
			Point.Width = 300.f;
		}
		return Layout;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeMinimapImageTest, "MapForge.Minimap.Image", UE::MapForge::MinimapTests::TestFlags)
bool FMapForgeMinimapImageTest::RunTest(const FString& Parameters)
{
	const FMapLayout Layout = UE::MapForge::MinimapTests::MakeLayout();
	const FMapForgeMinimapImage Image = FMapForgeMinimapImage::Build(Layout, 50.0, 1024);
	TestTrue(TEXT("Floor"), Image.IsFloor(FVector2D(-1000.0, 0.0)));
	TestFalse(TEXT("Wall"), Image.IsFloor(FVector2D(0.0, 0.0)));
	TestTrue(TEXT("Doorway"), Image.IsFloor(FVector2D(0.0, 1500.0)));
	TestFalse(TEXT("Outside of the map"), Image.IsFloor(FVector2D(3000.0, 0.0)));

	auto Pixel = [&Image](const FVector2D& P)
	{
		const FIntPoint Cell = Image.Grid.NearestCell(P);
		return Image.Pixels[Image.Grid.Index(Cell.X, Cell.Y)];
	};
	TestEqual(TEXT("Road"), int32(Pixel(FVector2D(-1000.0, -1000.0)).G), 255);
	TestEqual(TEXT("Beside the road"), int32(Pixel(FVector2D(-1000.0, -500.0)).G), 0);

	const FMapForgeMinimapImage Small = FMapForgeMinimapImage::Build(Layout, 50.0, 32);
	TestTrue(TEXT("The size limit holds"), Small.Grid.SizeX <= 32 && Small.Grid.SizeY <= 32);
	TestFalse(TEXT("A layout without bounds gives no picture"), FMapForgeMinimapImage::Build(FMapLayout(), 50.0, 1024).Grid.IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeMinimapGroundTest, "MapForge.Minimap.Ground", UE::MapForge::MinimapTests::TestFlags)
bool FMapForgeMinimapGroundTest::RunTest(const FString& Parameters)
{
	// Swamp on the left, a region without a colour on the right.
	FMapLayout Layout = UE::MapForge::MinimapTests::MakeLayout();
	auto AddRegion = [&Layout](const double Left, const double Right, const FGameplayTag& Tag)
	{
		FMapRegion& Region = Layout.Regions.AddDefaulted_GetRef();
		Region.Polygon = { FVector2D(Left, -2000.0), FVector2D(Right, -2000.0), FVector2D(Right, 2000.0), FVector2D(Left, 2000.0) };
		Region.Tags.AddTag(MapForgeTags::Region_Interior);
		Region.Tags.AddTag(Tag);
	};
	AddRegion(-2000.0, 0.0, MapForgeTags::Region_Swamp);
	AddRegion(0.0, 2000.0, MapForgeTags::Region_Clearing);

	FMapForgeThemeMinimapColor Swamp;
	Swamp.Tag = MapForgeTags::Region_Swamp;
	Swamp.Color = FLinearColor(0.f, 1.f, 0.f);
	FMapForgeThemeMinimapColor SwampAgain = Swamp;
	SwampAgain.Color = FLinearColor(1.f, 0.f, 0.f);

	const FMapForgeMinimapGround Ground = FMapForgeMinimapGround::Build(Layout, { Swamp, SwampAgain }, 200.0, 1024);
	auto Pixel = [](const FMapForgeMinimapGround& Picture, const FVector2D& P)
	{
		const FIntPoint Cell = Picture.Grid.NearestCell(P);
		return Picture.Pixels[Picture.Grid.Index(Cell.X, Cell.Y)];
	};
	TestEqual(TEXT("The first entry of the region's tags"), Pixel(Ground, FVector2D(-1000.0, 0.0)), FColor(0, 255, 0, 255));
	TestEqual(TEXT("A region without an entry"), Pixel(Ground, FVector2D(1000.0, 0.0)), FColor(0, 0, 0, 0));

	const FMapForgeMinimapGround Empty = FMapForgeMinimapGround::Build(Layout, {}, 200.0, 1024);
	TestEqual(TEXT("A theme without colours"), Pixel(Empty, FVector2D(-1000.0, 0.0)), FColor(0, 0, 0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapForgeMinimapFogTest, "MapForge.Minimap.Fog", UE::MapForge::MinimapTests::TestFlags)
bool FMapForgeMinimapFogTest::RunTest(const FString& Parameters)
{
	const FMapLayout Layout = UE::MapForge::MinimapTests::MakeLayout();
	const FMapForgeMinimapImage Image = FMapForgeMinimapImage::Build(Layout, 50.0, 1024);
	const FMapForgeGrid FogGrid = FMapForgeGrid::FromBounds(Layout.Header.Bounds, 100.0);
	FMapForgeMinimapFog Fog;
	Fog.Init(FogGrid);

	const FVector2D Left(-600.0, 0.0);
	const FVector2D BehindWall(500.0, 0.0);
	FIntRect Changed;
	TestFalse(TEXT("Nothing to show before the first look"), Fog.Step(0.1f, 0.5f, Changed));
	TestFalse(TEXT("Hidden at first"), Fog.IsExplored(Left));

	Fog.Look(Image, Left, 1500.0);
	TestTrue(TEXT("The place itself"), Fog.IsExplored(Left));
	TestTrue(TEXT("Open ground in range"), Fog.IsExplored(FVector2D(-1500.0, 500.0)));
	TestTrue(TEXT("The near side of the wall"), Fog.IsExplored(FVector2D(-100.0, 0.0)));
	TestFalse(TEXT("Not through the wall"), Fog.IsExplored(BehindWall));
	TestTrue(TEXT("In sight"), Fog.IsVisible(Left));
	TestFalse(TEXT("Not beyond the radius"), Fog.IsExplored(FVector2D(-600.0, 1900.0)));

	// No gaps between the rays.
	int32 Missing = 0;
	for (int32 Index = 0; Index < FogGrid.Num(); ++Index)
	{
		const FVector2D P = FogGrid.Position(Index);
		Missing += P.X < -200.0 && FVector2D::Distance(P, Left) < 1400.0 && !Fog.IsExplored(P) ? 1 : 0;
	}
	TestEqual(TEXT("Cells missed in the open"), Missing, 0);

	for (int32 I = 0; I < 20; ++I)
	{
		Fog.Step(0.1f, 0.5f, Changed);
	}
	TestFalse(TEXT("The fade ends"), Fog.Step(0.1f, 0.5f, Changed));
	const FIntPoint LeftCell = FogGrid.NearestCell(Left);
	const int32 LeftIndex = FogGrid.Index(LeftCell.X, LeftCell.Y);
	TestEqual(TEXT("Shown as visible"), int32(Fog.GetPixels()[LeftIndex].G), 255);

	// From the other side: the first place stays explored and is no longer visible.
	Fog.Look(Image, FVector2D(1000.0, 0.0), 800.0);
	Fog.Step(1.f, 0.f, Changed);
	TestTrue(TEXT("Now the other side"), Fog.IsExplored(BehindWall));
	TestFalse(TEXT("No longer in sight"), Fog.IsVisible(Left));
	TestEqual(TEXT("Still explored"), int32(Fog.GetPixels()[LeftIndex].R), 255);
	TestEqual(TEXT("No longer visible"), int32(Fog.GetPixels()[LeftIndex].G), 0);

	FMapForgeSavedExploration Saved;
	Fog.Save(Saved);
	FMapForgeMinimapFog Restored;
	Restored.Init(FogGrid);
	TestTrue(TEXT("Restores"), Restored.Restore(Saved));
	int32 Different = 0;
	for (int32 Index = 0; Index < FogGrid.Num(); ++Index)
	{
		Different += Restored.IsExplored(FogGrid.Position(Index)) != Fog.IsExplored(FogGrid.Position(Index)) ? 1 : 0;
	}
	TestEqual(TEXT("The same cells after restoring"), Different, 0);

	// What a pause of the exploration does.
	Fog.Look(Image, FVector2D(1000.0, 0.0), 0.0);
	TestFalse(TEXT("A look with no radius sees nothing"), Fog.IsVisible(FVector2D(1000.0, 0.0)));
	TestTrue(TEXT("... and forgets nothing"), Fog.IsExplored(FVector2D(1000.0, 0.0)) && Fog.IsExplored(Left));

	FMapForgeMinimapFog OtherSize;
	OtherSize.Init(FMapForgeGrid::FromBounds(Layout.Header.Bounds, 200.0));
	TestFalse(TEXT("A save of another size is refused"), OtherSize.Restore(Saved));
	return true;
}

#endif
