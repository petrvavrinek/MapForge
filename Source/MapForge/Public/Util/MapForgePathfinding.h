#pragma once

#include "CoreMinimal.h"

/** Grid A* used by Route Paths (and its unit tests). Deterministic: ties break on the lower cell index. */
namespace UE::MapForge::Pathfinding
{
	struct FAStarSettings
	{
		/** Diagonal steps (8-connected). Diagonals never cut the corner of a blocked cell. */
		bool bAllowDiagonals = true;
		/** Stop after this many expanded cells (0 = no limit). */
		int32 MaxExpansions = 0;
	};

	/**
	 * Cheapest path between two cells of a SizeX * SizeY cost grid (row-major).
	 * Cost is per cell and must be >= 1 for walkable cells (it scales the heuristic); a negative cost blocks the cell.
	 * A step costs its length in cells times the mean cost of the two cells.
	 * Returns false if no path exists (or the expansion limit was hit).
	 * OutPath runs from Start to Goal inclusive.
	 */
	MAPFORGE_API bool FindPath(
		int32 SizeX,
		int32 SizeY,
		TConstArrayView<float> Cost,
		const FIntPoint& Start,
		const FIntPoint& Goal,
		TArray<FIntPoint>& OutPath,
		const FAStarSettings& Settings = FAStarSettings(),
		double* OutPathCost = nullptr);
}
