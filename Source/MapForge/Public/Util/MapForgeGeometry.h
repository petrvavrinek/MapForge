#pragma once

#include "CoreMinimal.h"

/** Small deterministic 2D geometry helpers shared by nodes and the preview. */
namespace UE::MapForge::Geometry
{
	/** Even-odd point-in-polygon test. The polygon is implicitly closed. */
	MAPFORGE_API bool IsPointInPolygon(TConstArrayView<FVector2D> Polygon, const FVector2D& Point);

	/** Positive for counter-clockwise polygons. */
	MAPFORGE_API double SignedArea(TConstArrayView<FVector2D> Polygon);

	/** Area centroid; falls back to the vertex average for degenerate polygons. */
	MAPFORGE_API FVector2D Centroid(TConstArrayView<FVector2D> Polygon);

	/** Counter-clockwise rectangle. */
	MAPFORGE_API TArray<FVector2D> MakeBoxPolygon(const FBox2D& Box);

	/**
	 * Sutherland-Hodgman clip of a convex or concave polygon against one half-plane.
	 * Keeps the points X with Dot(X - PlanePoint, PlaneNormal) <= 0.
	 */
	MAPFORGE_API void ClipPolygonByHalfPlane(TArray<FVector2D>& Polygon, const FVector2D& PlanePoint, const FVector2D& PlaneNormal);

	MAPFORGE_API FBox2D PolygonBounds(TConstArrayView<FVector2D> Polygon);

	/** Squared distance from P to segment AB. OutT receives the closest point's parameter in [0, 1]. */
	MAPFORGE_API double DistanceToSegmentSquared(const FVector2D& P, const FVector2D& A, const FVector2D& B, double* OutT = nullptr);

	/** Distance from P to a polyline (or to the outline of a polygon when bClosed). Large value for empty input. */
	MAPFORGE_API double DistanceToPolyline(TConstArrayView<FVector2D> Points, const FVector2D& P, bool bClosed = false);

	/** Proper or touching intersection of segments AB and CD. OutT/OutU are the parameters on AB/CD. */
	MAPFORGE_API bool SegmentIntersection(const FVector2D& A, const FVector2D& B, const FVector2D& C, const FVector2D& D, FVector2D& OutPoint, double& OutT, double& OutU);

	/** Douglas-Peucker. Returns the indices of the kept points (always the first and the last). */
	MAPFORGE_API TArray<int32> SimplifyPolyline(TConstArrayView<FVector2D> Points, double Tolerance);

	/**
	 * Voronoi cell of every site, clipped to Bounds.
	 * Each cell is the bounds rectangle clipped by the bisectors of the other sites (nearest first).
	 * Deterministic, cells are counter-clockwise.
	 * Coincident sites (< 1e-3 cm) do not clip each other, so they receive the same cell: callers should remove duplicates first.
	 */
	MAPFORGE_API void ComputeVoronoiCells(TConstArrayView<FVector2D> Sites, const FBox2D& Bounds, TArray<TArray<FVector2D>>& OutCells);

	/**
	 * Neighbours of every polygon: polygons that share an edge (both endpoints within Tolerance, either direction).
	 * Lists are sorted ascending.
	 * Meant for Voronoi-like tilings without T-junctions.
	 */
	MAPFORGE_API TArray<TArray<int32>> ComputeEdgeAdjacency(TConstArrayView<TArray<FVector2D>> Polygons, double Tolerance = 1.0);

	/**
	 * Union of edge-adjacent counter-clockwise polygons by cancelling shared edges.
	 * Returns false (and leaves OutPolygon empty) if the union is not a single simple loop (e.g. it has a hole).
	 */
	MAPFORGE_API bool MergeAdjacentPolygons(TConstArrayView<const TArray<FVector2D>*> Polygons, double Tolerance, TArray<FVector2D>& OutPolygon);
}
