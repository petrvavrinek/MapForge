#include "MapForgeRealizeUtil.h"

#include "Materials/MaterialInterface.h"
#include "Realization/MapForgeTheme.h"
#include "Util/MapForgeGeometry.h"

namespace UE::MapForge::Realize
{
	FHeightGrid::FHeightGrid(const FMapHeightField& HeightField)
	{
		if (!HeightField.IsValid())
		{
			return;
		}
		Grid = FMapForgeGrid::FromHeightField(HeightField);
		HeightField.CopyToArray(Heights);

		bool bAnyHoles = false;
		for (const FMapHeightFieldChunk& Chunk : HeightField.Chunks)
		{
			bAnyHoles |= !Chunk.HoleMask.IsEmpty();
		}
		if (bAnyHoles)
		{
			Holes.SetNumZeroed(Grid.Num());
			for (int32 CY = 0; CY < HeightField.NumChunksY; ++CY)
			{
				for (int32 CX = 0; CX < HeightField.NumChunksX; ++CX)
				{
					const FMapHeightFieldChunk& Chunk = HeightField.Chunks[CY * HeightField.NumChunksX + CX];
					if (Chunk.HoleMask.IsEmpty())
					{
						continue;
					}
					const int32 W = HeightField.GetChunkWidth(CX);
					const int32 H = HeightField.GetChunkHeight(CY);
					for (int32 Y = 0; Y < H; ++Y)
					{
						for (int32 X = 0; X < W; ++X)
						{
							Holes[Grid.Index(CX * HeightField.ChunkCells + X, CY * HeightField.ChunkCells + Y)] = Chunk.HoleMask[Y * W + X];
						}
					}
				}
			}
		}
	}

	double FHeightGrid::Sample(const FVector2D& P) const
	{
		if (!IsValid())
		{
			return 0.0;
		}
		const double FX = FMath::Clamp((P.X - Grid.Origin.X) / Grid.CellSize, 0.0, double(Grid.SizeX - 1));
		const double FY = FMath::Clamp((P.Y - Grid.Origin.Y) / Grid.CellSize, 0.0, double(Grid.SizeY - 1));
		const int32 X0 = FMath::Min(FMath::FloorToInt32(FX), Grid.SizeX - 2 < 0 ? 0 : Grid.SizeX - 2);
		const int32 Y0 = FMath::Min(FMath::FloorToInt32(FY), Grid.SizeY - 2 < 0 ? 0 : Grid.SizeY - 2);
		const double TX = FX - X0;
		const double TY = FY - Y0;
		const double H00 = At(X0, Y0), H10 = At(X0 + 1, Y0), H01 = At(X0, Y0 + 1), H11 = At(X0 + 1, Y0 + 1);
		return FMath::Lerp(FMath::Lerp(H00, H10, TX), FMath::Lerp(H01, H11, TX), TY);
	}

	FVector2D FHeightGrid::GradientAt(int32 X, int32 Y) const
	{
		const int32 X0 = FMath::Max(X - 1, 0), X1 = FMath::Min(X + 1, Grid.SizeX - 1);
		const int32 Y0 = FMath::Max(Y - 1, 0), Y1 = FMath::Min(Y + 1, Grid.SizeY - 1);
		const double DX = X1 > X0 ? (double(At(X1, Y)) - At(X0, Y)) / ((X1 - X0) * Grid.CellSize) : 0.0;
		const double DY = Y1 > Y0 ? (double(At(X, Y1)) - At(X, Y0)) / ((Y1 - Y0) * Grid.CellSize) : 0.0;
		return FVector2D(DX, DY);
	}

	FVector2D FHeightGrid::Gradient(const FVector2D& P) const
	{
		const double E = Grid.CellSize;
		return FVector2D(
			(Sample(P + FVector2D(E, 0.0)) - Sample(P - FVector2D(E, 0.0))) / (2.0 * E),
			(Sample(P + FVector2D(0.0, E)) - Sample(P - FVector2D(0.0, E))) / (2.0 * E));
	}

	uint32 MakeSeed(const FMapLayout& Layout, const TCHAR* Salt)
	{
		return HashCombineFast(GetTypeHash(Layout.Header.Seed) * 0x9e3779b9u, FCrc::StrCrc32(Salt));
	}

	FSoftObjectPath FindMaterialPath(const UMapForgeTheme* Theme, const FGameplayTag& Tag, const TSoftObjectPtr<UMaterialInterface>& Fallback)
	{
		if (Theme && Tag.IsValid())
		{
			if (const FMapForgeThemeMaterial* Entry = Theme->FindMaterial(Tag))
			{
				return Entry->Material.ToSoftObjectPath();
			}
		}
		return Fallback.ToSoftObjectPath();
	}

	TArray<FVector2D> GetPlayableOutline(const FMapLayout& Layout)
	{
		if (Layout.Header.Boundary.Num() >= 3)
		{
			return Layout.Header.Boundary;
		}
		return Layout.Header.Bounds.bIsValid ? Geometry::MakeBoxPolygon(Layout.Header.Bounds) : TArray<FVector2D>();
	}

	void ResamplePath(const FMapPath& Path, double Step, TArray<FVector2D>& OutPoints, TArray<float>& OutWidths)
	{
		OutPoints.Reset();
		OutWidths.Reset();
		const int32 Num = Path.Points.Num();
		if (Num == 0)
		{
			return;
		}
		const int32 NumSegments = Path.bClosed ? Num : Num - 1;
		for (int32 I = 0; I < NumSegments; ++I)
		{
			const FMapPathPoint& A = Path.Points[I];
			const FMapPathPoint& B = Path.Points[(I + 1) % Num];
			const int32 Sub = FMath::Clamp(FMath::CeilToInt32(FVector2D::Distance(A.Pos, B.Pos) / FMath::Max(Step, 1.0)), 1, 4096);
			for (int32 S = 0; S < Sub; ++S)
			{
				const double T = double(S) / Sub;
				OutPoints.Add(FMath::Lerp(A.Pos, B.Pos, T));
				OutWidths.Add(FMath::Lerp(A.Width, B.Width, float(T)));
			}
		}
		if (!Path.bClosed)
		{
			OutPoints.Add(Path.Points.Last().Pos);
			OutWidths.Add(Path.Points.Last().Width);
		}
	}

	TArray<FVector2D> PolylineNormals(TConstArrayView<FVector2D> Points)
	{
		TArray<FVector2D> Normals;
		const int32 Num = Points.Num();
		Normals.SetNum(Num);
		for (int32 I = 0; I < Num; ++I)
		{
			const FVector2D Prev = Points[FMath::Max(I - 1, 0)];
			const FVector2D Next = Points[FMath::Min(I + 1, Num - 1)];
			const FVector2D T = (Next - Prev).GetSafeNormal();
			Normals[I] = FVector2D(-T.Y, T.X);
		}
		return Normals;
	}
}
