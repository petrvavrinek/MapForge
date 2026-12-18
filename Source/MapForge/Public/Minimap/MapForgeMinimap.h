#pragma once

#include "CoreMinimal.h"
#include "Util/MapForgeRaster.h"

#include "MapForgeMinimap.generated.h"

struct FMapForgeThemeMinimapColor;
struct FMapLayout;

/** What was explored of one world node. Part of FMapForgeSessionSave. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeSavedExploration
{
	GENERATED_BODY()

	UPROPERTY(SaveGame, VisibleAnywhere, BlueprintReadOnly, Category = "MapForge|Minimap")
	FName WorldNode;

	/** The layout it belongs to. With another layout (the graph or the seed changed) it is dropped. */
	UPROPERTY(SaveGame, VisibleAnywhere, Category = "MapForge|Minimap")
	uint64 LayoutHash = 0;

	UPROPERTY(SaveGame, VisibleAnywhere, Category = "MapForge|Minimap")
	int32 SizeX = 0;

	UPROPERTY(SaveGame, VisibleAnywhere, Category = "MapForge|Minimap")
	int32 SizeY = 0;

	/** One bit per fog cell, row-major. */
	UPROPERTY(SaveGame)
	TArray<uint8> Bits;
};

/**
 * A layout as a picture for maps: plain data, no look.
 * Red: the floor (inside the boundary and not in a wall), 128 is its edge.
 * Green: 255 = road, 160 = trail.
 * Blue: rivers and lakes.
 * Alpha: cliffs.
 */
struct MAPFORGE_API FMapForgeMinimapImage
{
	FMapForgeGrid Grid;
	TArray<FColor> Pixels;

	/** Pure and thread-safe. The cells grow if the map would be more than MaxSize pixels wide. */
	static FMapForgeMinimapImage Build(const FMapLayout& Layout, double CellSize, int32 MaxSize);

	/** False inside walls and outside the map. */
	bool IsFloor(const FVector2D& LocalPosition) const;
};

/** The ground of a layout as a picture: the theme's colour of every region (UMapForgeTheme::MinimapGroundColors). */
struct MAPFORGE_API FMapForgeMinimapGround
{
	FMapForgeGrid Grid;

	/** sRGB. Alpha: 255 where the theme has a colour. Everything else is black with alpha 0, so blended colours stay correct (premultiplied). */
	TArray<FColor> Pixels;

	/** Pure and thread-safe. */
	static FMapForgeMinimapGround Build(const FMapLayout& Layout, TConstArrayView<FMapForgeThemeMinimapColor> Colors, double CellSize, int32 MaxSize);
};

/**
 * Fog of war over one map: which cells were ever seen, and which are seen now.
 * Walls block the view, so a room stays hidden until somebody looks into it.
 */
class MAPFORGE_API FMapForgeMinimapFog
{
public:
	/** Everything hidden. */
	void Init(const FMapForgeGrid& InGrid);

	/** Looks around from a place in the layout. Replaces what was visible before; explored cells stay explored. */
	void Look(const FMapForgeMinimapImage& Image, const FVector2D& LocalPosition, double Radius);

	/** Moves the shown pixels towards the state. Returns false if nothing changed, else the changed rectangle. */
	bool Step(float DeltaTime, float FadeSeconds, FIntRect& OutChanged);

	const FMapForgeGrid& GetGrid() const { return Grid; }

	/** Red: explored. Green: visible now, fading out towards the view radius. */
	const TArray<FColor>& GetPixels() const { return Pixels; }

	bool IsExplored(const FVector2D& LocalPosition) const;

	/** True where the last Look reached. */
	bool IsVisible(const FVector2D& LocalPosition) const;

	void Save(FMapForgeSavedExploration& Out) const;

	/** Shows the saved cells at once. False if the save has another size. */
	bool Restore(const FMapForgeSavedExploration& Saved);

private:
	void Reveal(int32 X, int32 Y, uint8 Strength);

	FMapForgeGrid Grid;
	TArray<uint8> Explored;
	TArray<uint8> Visible;
	TArray<FColor> Pixels;
	/** The cells visible now, and the cells whose pixels are still changing. Max is exclusive. */
	FIntRect VisibleRect;
	FIntRect ChangingRect;
};
