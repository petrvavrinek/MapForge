#include "Util/MapForgeRaster.h"

#include "Async/ParallelFor.h"
#include "Layout/MapForgeLayout.h"
#include "Util/MapForgeGeometry.h"

FMapForgeGrid FMapForgeGrid::FromBounds(const FBox2D& Bounds, double InCellSize)
{
	FMapForgeGrid Grid;
	Grid.CellSize = FMath::Max(InCellSize, 1.0);
	Grid.Origin = Bounds.Min;
	const FVector2D Size = Bounds.GetSize();
	Grid.SizeX = FMath::FloorToInt32(Size.X / Grid.CellSize) + 1;
	Grid.SizeY = FMath::FloorToInt32(Size.Y / Grid.CellSize) + 1;
	return Grid;
}

FMapForgeGrid FMapForgeGrid::FromHeightField(const FMapHeightField& HeightField)
{
	FMapForgeGrid Grid;
	Grid.Origin = HeightField.Origin;
	Grid.CellSize = HeightField.CellSize;
	Grid.SizeX = HeightField.NumVertsX;
	Grid.SizeY = HeightField.NumVertsY;
	return Grid;
}

FMapForgeGrid FMapForgeGrid::FromMask(const FMapMask& Mask)
{
	FMapForgeGrid Grid;
	Grid.Origin = Mask.Origin;
	Grid.CellSize = Mask.CellSize;
	Grid.SizeX = Mask.SizeX;
	Grid.SizeY = Mask.SizeY;
	return Grid;
}

bool FMapForgeGrid::CellRange(const FBox2D& Box, FIntPoint& OutMin, FIntPoint& OutMax) const
{
	OutMin.X = FMath::Max(FMath::CeilToInt32((Box.Min.X - Origin.X) / CellSize), 0);
	OutMin.Y = FMath::Max(FMath::CeilToInt32((Box.Min.Y - Origin.Y) / CellSize), 0);
	OutMax.X = FMath::Min(FMath::FloorToInt32((Box.Max.X - Origin.X) / CellSize), SizeX - 1);
	OutMax.Y = FMath::Min(FMath::FloorToInt32((Box.Max.Y - Origin.Y) / CellSize), SizeY - 1);
	return OutMin.X <= OutMax.X && OutMin.Y <= OutMax.Y;
}

void UE::MapForge::Raster::FillPolygon(const FMapForgeGrid& Grid, TConstArrayView<FVector2D> Polygon, TArray<uint8>& Values, uint8 Value)
{
	check(Values.Num() == Grid.Num());
	const int32 Num = Polygon.Num();
	if (Num < 3)
	{
		return;
	}

	FIntPoint Min, Max;
	if (!Grid.CellRange(Geometry::PolygonBounds(Polygon), Min, Max))
	{
		return;
	}

	TArray<double> Crossings;
	for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
	{
		const double PY = Grid.Origin.Y + Y * Grid.CellSize;
		Crossings.Reset();
		for (int32 I = 0, J = Num - 1; I < Num; J = I++)
		{
			const FVector2D& A = Polygon[I];
			const FVector2D& B = Polygon[J];
			if ((A.Y > PY) != (B.Y > PY))
			{
				Crossings.Add(A.X + (PY - A.Y) * (B.X - A.X) / (B.Y - A.Y));
			}
		}
		Crossings.Sort();
		for (int32 C = 0; C + 1 < Crossings.Num(); C += 2)
		{
			// Samples strictly left of a crossing are outside, matching IsPointInPolygon.
			const int32 X0 = FMath::Max(FMath::CeilToInt32((Crossings[C] - Grid.Origin.X) / Grid.CellSize), 0);
			const int32 X1 = FMath::Min(FMath::CeilToInt32((Crossings[C + 1] - Grid.Origin.X) / Grid.CellSize) - 1, Grid.SizeX - 1);
			for (int32 X = X0; X <= X1; ++X)
			{
				Values[Grid.Index(X, Y)] = Value;
			}
		}
	}
}

void UE::MapForge::Raster::FillCircle(const FMapForgeGrid& Grid, const FVector2D& Center, double Radius, TArray<uint8>& Values, uint8 Value)
{
	check(Values.Num() == Grid.Num());
	FIntPoint Min, Max;
	if (Radius < 0.0 || !Grid.CellRange(FBox2D(Center - FVector2D(Radius), Center + FVector2D(Radius)), Min, Max))
	{
		return;
	}
	const double RadiusSq = Radius * Radius;
	for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
	{
		for (int32 X = Min.X; X <= Max.X; ++X)
		{
			if (FVector2D::DistSquared(Grid.Position(X, Y), Center) <= RadiusSq)
			{
				Values[Grid.Index(X, Y)] = Value;
			}
		}
	}
}

void UE::MapForge::Raster::FillPolyline(const FMapForgeGrid& Grid, TConstArrayView<FVector2D> Points, TConstArrayView<float> HalfWidths, bool bClosed, TArray<uint8>& Values, uint8 Value)
{
	check(Values.Num() == Grid.Num());
	const int32 Num = Points.Num();
	if (Num == 0 || HalfWidths.Num() == 0)
	{
		return;
	}
	auto HalfWidth = [&](int32 I) { return double(HalfWidths.Num() == 1 ? HalfWidths[0] : HalfWidths[FMath::Min(I, HalfWidths.Num() - 1)]); };

	if (Num == 1)
	{
		FillCircle(Grid, Points[0], HalfWidth(0), Values, Value);
		return;
	}

	const int32 NumSegments = bClosed ? Num : Num - 1;
	for (int32 I = 0; I < NumSegments; ++I)
	{
		const int32 J = (I + 1) % Num;
		const FVector2D A = Points[I];
		const FVector2D B = Points[J];
		const double RA = HalfWidth(I);
		const double RB = HalfWidth(J);
		const double R = FMath::Max(RA, RB);
		FBox2D Box(ForceInit);
		Box += A;
		Box += B;
		FIntPoint Min, Max;
		if (!Grid.CellRange(Box.ExpandBy(R), Min, Max))
		{
			continue;
		}
		for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
		{
			for (int32 X = Min.X; X <= Max.X; ++X)
			{
				double T = 0.0;
				const double DistSq = Geometry::DistanceToSegmentSquared(Grid.Position(X, Y), A, B, &T);
				const double Rad = FMath::Lerp(RA, RB, T);
				if (DistSq <= Rad * Rad)
				{
					Values[Grid.Index(X, Y)] = Value;
				}
			}
		}
	}
}

namespace UE::MapForge::Raster::Private
{
	constexpr double Inf = 1e20;

	/** 1D squared distance transform of F (length N) into D. V and Z are scratch buffers of N and N + 1. */
	void Edt1D(const double* F, int32 N, double* D, int32* V, double* Z)
	{
		int32 K = 0;
		V[0] = 0;
		Z[0] = -Inf;
		Z[1] = Inf;
		for (int32 Q = 1; Q < N; ++Q)
		{
			double S = ((F[Q] + double(Q) * Q) - (F[V[K]] + double(V[K]) * V[K])) / (2.0 * Q - 2.0 * V[K]);
			while (S <= Z[K])
			{
				--K;
				S = ((F[Q] + double(Q) * Q) - (F[V[K]] + double(V[K]) * V[K])) / (2.0 * Q - 2.0 * V[K]);
			}
			++K;
			V[K] = Q;
			Z[K] = S;
			Z[K + 1] = Inf;
		}
		K = 0;
		for (int32 Q = 0; Q < N; ++Q)
		{
			while (Z[K + 1] < Q)
			{
				++K;
			}
			D[Q] = double(Q - V[K]) * (Q - V[K]) + F[V[K]];
		}
	}
}

TArray<float> UE::MapForge::Raster::DistanceTransform(const FMapForgeGrid& Grid, TConstArrayView<uint8> Seeds)
{
	using namespace Private;
	check(Seeds.Num() == Grid.Num());
	const int32 W = Grid.SizeX;
	const int32 H = Grid.SizeY;

	TArray<double> Squared;
	Squared.SetNumUninitialized(W * H);
	bool bAnySeed = false;
	for (int32 I = 0; I < W * H; ++I)
	{
		Squared[I] = Seeds[I] ? 0.0 : Inf;
		bAnySeed |= Seeds[I] != 0;
	}

	TArray<float> Out;
	Out.SetNumUninitialized(W * H);
	if (!bAnySeed)
	{
		for (float& V : Out) { V = float(UE_BIG_NUMBER); }
		return Out;
	}

	// Columns, then rows. Each line is independent, so parallelism cannot change the result.
	ParallelFor(W, [&](int32 X)
	{
		TArray<double> F, D, Z;
		TArray<int32> V;
		F.SetNumUninitialized(H); D.SetNumUninitialized(H); Z.SetNumUninitialized(H + 1); V.SetNumUninitialized(H);
		for (int32 Y = 0; Y < H; ++Y) { F[Y] = Squared[Y * W + X]; }
		Edt1D(F.GetData(), H, D.GetData(), V.GetData(), Z.GetData());
		for (int32 Y = 0; Y < H; ++Y) { Squared[Y * W + X] = D[Y]; }
	});
	ParallelFor(H, [&](int32 Y)
	{
		TArray<double> D, Z;
		TArray<int32> V;
		D.SetNumUninitialized(W); Z.SetNumUninitialized(W + 1); V.SetNumUninitialized(W);
		Edt1D(&Squared[Y * W], W, D.GetData(), V.GetData(), Z.GetData());
		for (int32 X = 0; X < W; ++X)
		{
			Out[Y * W + X] = float(FMath::Sqrt(D[X]) * Grid.CellSize);
		}
	});
	return Out;
}

FMapMask UE::MapForge::Raster::MakeMask(FName Name, const FMapForgeGrid& Grid, TArray<float>&& Values)
{
	check(Values.Num() == Grid.Num());
	FMapMask Mask;
	Mask.Name = Name;
	Mask.Origin = Grid.Origin;
	Mask.CellSize = float(Grid.CellSize);
	Mask.SizeX = Grid.SizeX;
	Mask.SizeY = Grid.SizeY;
	Mask.Values = MoveTemp(Values);
	return Mask;
}
