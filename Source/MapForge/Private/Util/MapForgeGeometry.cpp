#include "Util/MapForgeGeometry.h"

#include "Algo/Reverse.h"
#include "Async/ParallelFor.h"

bool UE::MapForge::Geometry::IsPointInPolygon(TConstArrayView<FVector2D> Polygon, const FVector2D& Point)
{
	bool bInside = false;
	const int32 Num = Polygon.Num();
	for (int32 I = 0, J = Num - 1; I < Num; J = I++)
	{
		const FVector2D& A = Polygon[I];
		const FVector2D& B = Polygon[J];
		if ((A.Y > Point.Y) != (B.Y > Point.Y))
		{
			const double XCross = A.X + (Point.Y - A.Y) * (B.X - A.X) / (B.Y - A.Y);
			if (Point.X < XCross)
			{
				bInside = !bInside;
			}
		}
	}
	return bInside;
}

double UE::MapForge::Geometry::SignedArea(TConstArrayView<FVector2D> Polygon)
{
	double Area2 = 0.0;
	const int32 Num = Polygon.Num();
	for (int32 I = 0, J = Num - 1; I < Num; J = I++)
	{
		Area2 += Polygon[J].X * Polygon[I].Y - Polygon[I].X * Polygon[J].Y;
	}
	return Area2 * 0.5;
}

FVector2D UE::MapForge::Geometry::Centroid(TConstArrayView<FVector2D> Polygon)
{
	const int32 Num = Polygon.Num();
	if (Num == 0)
	{
		return FVector2D::ZeroVector;
	}

	// Relative to the first vertex for precision.
	const FVector2D Base = Polygon[0];
	double Area2 = 0.0;
	FVector2D Sum = FVector2D::ZeroVector;
	for (int32 I = 0, J = Num - 1; I < Num; J = I++)
	{
		const FVector2D P = Polygon[J] - Base;
		const FVector2D Q = Polygon[I] - Base;
		const double Cross = P.X * Q.Y - Q.X * P.Y;
		Area2 += Cross;
		Sum += (P + Q) * Cross;
	}

	if (FMath::Abs(Area2) < UE_KINDA_SMALL_NUMBER)
	{
		FVector2D Avg = FVector2D::ZeroVector;
		for (const FVector2D& P : Polygon)
		{
			Avg += P;
		}
		return Avg / double(Num);
	}
	return Base + Sum / (3.0 * Area2);
}

TArray<FVector2D> UE::MapForge::Geometry::MakeBoxPolygon(const FBox2D& Box)
{
	return { Box.Min, FVector2D(Box.Max.X, Box.Min.Y), Box.Max, FVector2D(Box.Min.X, Box.Max.Y) };
}

void UE::MapForge::Geometry::ClipPolygonByHalfPlane(TArray<FVector2D>& Polygon, const FVector2D& PlanePoint, const FVector2D& PlaneNormal)
{
	const int32 Num = Polygon.Num();
	if (Num == 0)
	{
		return;
	}

	TArray<FVector2D, TInlineAllocator<16>> Out;
	for (int32 I = 0; I < Num; ++I)
	{
		const FVector2D& Cur = Polygon[I];
		const FVector2D& Next = Polygon[(I + 1) % Num];
		const double DCur = FVector2D::DotProduct(Cur - PlanePoint, PlaneNormal);
		const double DNext = FVector2D::DotProduct(Next - PlanePoint, PlaneNormal);

		if (DCur <= 0.0)
		{
			Out.Add(Cur);
		}
		if ((DCur <= 0.0) != (DNext <= 0.0))
		{
			const double T = DCur / (DCur - DNext);
			Out.Add(Cur + (Next - Cur) * T);
		}
	}
	Polygon = Out;
}

FBox2D UE::MapForge::Geometry::PolygonBounds(TConstArrayView<FVector2D> Polygon)
{
	FBox2D Box(ForceInit);
	for (const FVector2D& P : Polygon)
	{
		Box += P;
	}
	return Box;
}

double UE::MapForge::Geometry::DistanceToSegmentSquared(const FVector2D& P, const FVector2D& A, const FVector2D& B, double* OutT)
{
	const FVector2D AB = B - A;
	const double LenSq = AB.SizeSquared();
	double T = 0.0;
	if (LenSq > UE_DOUBLE_SMALL_NUMBER)
	{
		T = FMath::Clamp(FVector2D::DotProduct(P - A, AB) / LenSq, 0.0, 1.0);
	}
	if (OutT)
	{
		*OutT = T;
	}
	return FVector2D::DistSquared(P, A + AB * T);
}

double UE::MapForge::Geometry::DistanceToPolyline(TConstArrayView<FVector2D> Points, const FVector2D& P, bool bClosed)
{
	const int32 Num = Points.Num();
	if (Num == 0)
	{
		return UE_BIG_NUMBER;
	}
	if (Num == 1)
	{
		return FVector2D::Distance(Points[0], P);
	}
	double Best = UE_BIG_NUMBER;
	const int32 NumSegments = bClosed ? Num : Num - 1;
	for (int32 I = 0; I < NumSegments; ++I)
	{
		Best = FMath::Min(Best, DistanceToSegmentSquared(P, Points[I], Points[(I + 1) % Num]));
	}
	return FMath::Sqrt(Best);
}

bool UE::MapForge::Geometry::SegmentIntersection(const FVector2D& A, const FVector2D& B, const FVector2D& C, const FVector2D& D, FVector2D& OutPoint, double& OutT, double& OutU)
{
	const FVector2D R = B - A;
	const FVector2D S = D - C;
	const double Denom = FVector2D::CrossProduct(R, S);
	if (FMath::Abs(Denom) < UE_DOUBLE_SMALL_NUMBER)
	{
		return false; // Parallel or degenerate; collinear overlaps are not reported.
	}
	const FVector2D AC = C - A;
	const double T = FVector2D::CrossProduct(AC, S) / Denom;
	const double U = FVector2D::CrossProduct(AC, R) / Denom;
	if (T < 0.0 || T > 1.0 || U < 0.0 || U > 1.0)
	{
		return false;
	}
	OutT = T;
	OutU = U;
	OutPoint = A + R * T;
	return true;
}

TArray<int32> UE::MapForge::Geometry::SimplifyPolyline(TConstArrayView<FVector2D> Points, double Tolerance)
{
	const int32 Num = Points.Num();
	TArray<int32> Kept;
	if (Num <= 2)
	{
		for (int32 I = 0; I < Num; ++I) { Kept.Add(I); }
		return Kept;
	}

	TArray<bool> Keep;
	Keep.SetNumZeroed(Num);
	Keep[0] = Keep[Num - 1] = true;
	const double TolSq = Tolerance * Tolerance;

	TArray<TPair<int32, int32>> Stack = { { 0, Num - 1 } };
	while (Stack.Num() > 0)
	{
		const TPair<int32, int32> Range = Stack.Pop(EAllowShrinking::No);
		double MaxDistSq = -1.0;
		int32 MaxIndex = INDEX_NONE;
		for (int32 I = Range.Key + 1; I < Range.Value; ++I)
		{
			const double DistSq = DistanceToSegmentSquared(Points[I], Points[Range.Key], Points[Range.Value]);
			if (DistSq > MaxDistSq)
			{
				MaxDistSq = DistSq;
				MaxIndex = I;
			}
		}
		if (MaxIndex != INDEX_NONE && MaxDistSq > TolSq)
		{
			Keep[MaxIndex] = true;
			Stack.Emplace(Range.Key, MaxIndex);
			Stack.Emplace(MaxIndex, Range.Value);
		}
	}

	for (int32 I = 0; I < Num; ++I)
	{
		if (Keep[I]) { Kept.Add(I); }
	}
	return Kept;
}

namespace UE::MapForge::Geometry::Private
{
	TArray<FVector2D> ComputeVoronoiCell(TConstArrayView<FVector2D> Sites, int32 Index, const FBox2D& Bounds)
	{
		const FVector2D Site = Sites[Index];

		TArray<TPair<double, int32>> Neighbours;
		Neighbours.Reserve(Sites.Num() - 1);
		for (int32 Other = 0; Other < Sites.Num(); ++Other)
		{
			if (Other != Index)
			{
				Neighbours.Emplace(FVector2D::DistSquared(Site, Sites[Other]), Other);
			}
		}
		Neighbours.Sort([](const TPair<double, int32>& A, const TPair<double, int32>& B)
		{
			return A.Key != B.Key ? A.Key < B.Key : A.Value < B.Value;
		});

		TArray<FVector2D> Cell = MakeBoxPolygon(Bounds);
		for (const TPair<double, int32>& Neighbour : Neighbours)
		{
			if (Neighbour.Key < 1e-6)
			{
				continue; // Coincident site: ignore rather than produce an empty cell.
			}

			// A site farther than twice the cell's radius cannot cut it.
			double MaxRadiusSq = 0.0;
			for (const FVector2D& V : Cell)
			{
				MaxRadiusSq = FMath::Max(MaxRadiusSq, FVector2D::DistSquared(V, Site));
			}
			if (Neighbour.Key > 4.0 * MaxRadiusSq)
			{
				break;
			}

			const FVector2D Other = Sites[Neighbour.Value];
			ClipPolygonByHalfPlane(Cell, (Site + Other) * 0.5, Other - Site);
			if (Cell.Num() < 3)
			{
				break;
			}
		}
		return Cell;
	}

	/** Spatial hash of points with tolerance lookups. */
	class FPointBuckets
	{
	public:
		explicit FPointBuckets(double InBucketSize) : BucketSize(InBucketSize) {}

		FIntPoint Key(const FVector2D& P) const { return FIntPoint(FMath::FloorToInt32(P.X / BucketSize), FMath::FloorToInt32(P.Y / BucketSize)); }

		void Add(const FVector2D& P, int32 Value) { Buckets.FindOrAdd(Key(P)).Add(Value); }

		/** Values in the 3x3 buckets around P, ascending (stable, independent of hash order). */
		void Query(const FVector2D& P, TArray<int32>& Out) const
		{
			Out.Reset();
			const FIntPoint K = Key(P);
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					if (const TArray<int32>* Values = Buckets.Find(K + FIntPoint(DX, DY)))
					{
						Out.Append(*Values);
					}
				}
			}
			Out.Sort();
		}

	private:
		double BucketSize;
		TMap<FIntPoint, TArray<int32>> Buckets;
	};
}

void UE::MapForge::Geometry::ComputeVoronoiCells(TConstArrayView<FVector2D> Sites, const FBox2D& Bounds, TArray<TArray<FVector2D>>& OutCells)
{
	OutCells.Reset();
	OutCells.SetNum(Sites.Num());
	ParallelFor(Sites.Num(), [&](int32 Index)
	{
		OutCells[Index] = Private::ComputeVoronoiCell(Sites, Index, Bounds);
	});
}

TArray<TArray<int32>> UE::MapForge::Geometry::ComputeEdgeAdjacency(TConstArrayView<TArray<FVector2D>> Polygons, double Tolerance)
{
	struct FEdge
	{
		int32 Polygon;
		FVector2D A;
		FVector2D B;
	};

	TArray<FEdge> Edges;
	Private::FPointBuckets Buckets(FMath::Max(Tolerance * 8.0, 50.0));
	for (int32 PolyIndex = 0; PolyIndex < Polygons.Num(); ++PolyIndex)
	{
		const TArray<FVector2D>& Poly = Polygons[PolyIndex];
		for (int32 I = 0; I < Poly.Num(); ++I)
		{
			const FVector2D A = Poly[I];
			const FVector2D B = Poly[(I + 1) % Poly.Num()];
			if (FVector2D::DistSquared(A, B) <= Tolerance * Tolerance)
			{
				continue;
			}
			Buckets.Add((A + B) * 0.5, Edges.Num());
			Edges.Add({ PolyIndex, A, B });
		}
	}

	const double TolSq = Tolerance * Tolerance;
	TArray<TArray<int32>> Adjacency;
	Adjacency.SetNum(Polygons.Num());
	TArray<int32> Candidates;
	for (const FEdge& E : Edges)
	{
		Buckets.Query((E.A + E.B) * 0.5, Candidates);
		for (const int32 C : Candidates)
		{
			const FEdge& O = Edges[C];
			if (O.Polygon == E.Polygon)
			{
				continue;
			}
			const bool bOpposite = FVector2D::DistSquared(E.A, O.B) <= TolSq && FVector2D::DistSquared(E.B, O.A) <= TolSq;
			const bool bSame = FVector2D::DistSquared(E.A, O.A) <= TolSq && FVector2D::DistSquared(E.B, O.B) <= TolSq;
			if (bOpposite || bSame)
			{
				Adjacency[E.Polygon].AddUnique(O.Polygon);
			}
		}
	}
	for (TArray<int32>& List : Adjacency)
	{
		List.Sort();
	}
	return Adjacency;
}

bool UE::MapForge::Geometry::MergeAdjacentPolygons(TConstArrayView<const TArray<FVector2D>*> Polygons, double Tolerance, TArray<FVector2D>& OutPolygon)
{
	OutPolygon.Reset();
	if (Polygons.Num() == 1)
	{
		OutPolygon = *Polygons[0];
		return OutPolygon.Num() >= 3;
	}

	struct FEdge
	{
		FVector2D A;
		FVector2D B;
		bool bRemoved = false;
	};
	TArray<FEdge> Edges;
	for (const TArray<FVector2D>* Poly : Polygons)
	{
		for (int32 I = 0; I < Poly->Num(); ++I)
		{
			const FVector2D A = (*Poly)[I];
			const FVector2D B = (*Poly)[(I + 1) % Poly->Num()];
			if (FVector2D::DistSquared(A, B) > Tolerance * Tolerance)
			{
				Edges.Add({ A, B });
			}
		}
	}

	const double TolSq = Tolerance * Tolerance;
	const double BucketSize = FMath::Max(Tolerance * 8.0, 50.0);
	TArray<int32> Candidates;

	// Cancel shared (opposite) edges.
	{
		Private::FPointBuckets Mid(BucketSize);
		for (int32 I = 0; I < Edges.Num(); ++I)
		{
			Mid.Add((Edges[I].A + Edges[I].B) * 0.5, I);
		}
		for (int32 I = 0; I < Edges.Num(); ++I)
		{
			if (Edges[I].bRemoved)
			{
				continue;
			}
			Mid.Query((Edges[I].A + Edges[I].B) * 0.5, Candidates);
			for (const int32 C : Candidates)
			{
				if (C != I && !Edges[C].bRemoved
					&& FVector2D::DistSquared(Edges[I].A, Edges[C].B) <= TolSq && FVector2D::DistSquared(Edges[I].B, Edges[C].A) <= TolSq)
				{
					Edges[I].bRemoved = Edges[C].bRemoved = true;
					break;
				}
			}
		}
	}

	// Chain the remaining edges into loops.
	Private::FPointBuckets Starts(BucketSize);
	int32 Remaining = 0;
	int32 First = INDEX_NONE;
	for (int32 I = 0; I < Edges.Num(); ++I)
	{
		if (!Edges[I].bRemoved)
		{
			Starts.Add(Edges[I].A, I);
			++Remaining;
			First = First == INDEX_NONE ? I : First;
		}
	}
	if (First == INDEX_NONE)
	{
		return false;
	}

	TArray<bool> Used;
	Used.SetNumZeroed(Edges.Num());
	int32 Current = First;
	int32 Steps = 0;
	while (Current != INDEX_NONE && !Used[Current])
	{
		Used[Current] = true;
		OutPolygon.Add(Edges[Current].A);
		++Steps;
		Starts.Query(Edges[Current].B, Candidates);
		int32 Next = INDEX_NONE;
		for (const int32 C : Candidates)
		{
			if (!Edges[C].bRemoved && !Used[C] && FVector2D::DistSquared(Edges[C].A, Edges[Current].B) <= TolSq)
			{
				Next = C;
				break;
			}
		}
		if (Next == INDEX_NONE && FVector2D::DistSquared(Edges[First].A, Edges[Current].B) > TolSq)
		{
			OutPolygon.Reset();
			return false; // Open chain: inputs were not edge-adjacent.
		}
		Current = Next;
	}

	if (Steps != Remaining || OutPolygon.Num() < 3)
	{
		OutPolygon.Reset();
		return false; // More than one loop (hole or disconnected pieces).
	}
	if (SignedArea(OutPolygon) < 0.0)
	{
		Algo::Reverse(OutPolygon);
	}
	return true;
}
