#include "Util/MapForgePathfinding.h"

#include "Algo/Reverse.h"

namespace UE::MapForge::Pathfinding::Private
{
	struct FOpenEntry
	{
		double F;
		int32 Index;
	};

	struct FOpenLess
	{
		bool operator()(const FOpenEntry& A, const FOpenEntry& B) const
		{
			return A.F != B.F ? A.F < B.F : A.Index < B.Index;
		}
	};

	double Octile(int32 DX, int32 DY, bool bDiagonals)
	{
		DX = FMath::Abs(DX);
		DY = FMath::Abs(DY);
		if (!bDiagonals)
		{
			return double(DX + DY);
		}
		return double(FMath::Max(DX, DY)) + (UE_DOUBLE_SQRT_2 - 1.0) * double(FMath::Min(DX, DY));
	}
}

bool UE::MapForge::Pathfinding::FindPath(
	int32 SizeX,
	int32 SizeY,
	TConstArrayView<float> Cost,
	const FIntPoint& Start,
	const FIntPoint& Goal,
	TArray<FIntPoint>& OutPath,
	const FAStarSettings& Settings,
	double* OutPathCost)
{
	using namespace Private;
	OutPath.Reset();

	const int32 Num = SizeX * SizeY;
	auto InGrid = [&](const FIntPoint& P) { return P.X >= 0 && P.Y >= 0 && P.X < SizeX && P.Y < SizeY; };
	if (Cost.Num() != Num || !InGrid(Start) || !InGrid(Goal))
	{
		return false;
	}
	const int32 StartIndex = Start.Y * SizeX + Start.X;
	const int32 GoalIndex = Goal.Y * SizeX + Goal.X;
	if (Cost[StartIndex] < 0.f || Cost[GoalIndex] < 0.f)
	{
		return false;
	}

	TArray<double> G;
	G.Init(TNumericLimits<double>::Max(), Num);
	TArray<int32> Parent;
	Parent.Init(INDEX_NONE, Num);
	TArray<uint8> Closed;
	Closed.SetNumZeroed(Num);

	TArray<FOpenEntry> Open;
	G[StartIndex] = 0.0;
	Open.HeapPush({ Octile(Goal.X - Start.X, Goal.Y - Start.Y, Settings.bAllowDiagonals), StartIndex }, FOpenLess());

	static const FIntPoint Offsets[8] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 } };
	const int32 NumDirections = Settings.bAllowDiagonals ? 8 : 4;
	int32 Expansions = 0;
	bool bFound = false;

	while (Open.Num() > 0)
	{
		FOpenEntry Top;
		Open.HeapPop(Top, FOpenLess(), EAllowShrinking::No);
		const int32 Current = Top.Index;
		if (Closed[Current])
		{
			continue; // Stale entry.
		}
		Closed[Current] = 1;
		if (Current == GoalIndex)
		{
			bFound = true;
			break;
		}
		if (Settings.MaxExpansions > 0 && ++Expansions > Settings.MaxExpansions)
		{
			break;
		}

		const int32 CX = Current % SizeX;
		const int32 CY = Current / SizeX;
		const double CurrentCost = Cost[Current];
		for (int32 D = 0; D < NumDirections; ++D)
		{
			const int32 NX = CX + Offsets[D].X;
			const int32 NY = CY + Offsets[D].Y;
			if (NX < 0 || NY < 0 || NX >= SizeX || NY >= SizeY)
			{
				continue;
			}
			const int32 Next = NY * SizeX + NX;
			if (Closed[Next] || Cost[Next] < 0.f)
			{
				continue;
			}
			const bool bDiagonal = D >= 4;
			if (bDiagonal && (Cost[CY * SizeX + NX] < 0.f || Cost[NY * SizeX + CX] < 0.f))
			{
				continue; // No corner cutting.
			}
			const double Step = (bDiagonal ? UE_DOUBLE_SQRT_2 : 1.0) * 0.5 * (CurrentCost + double(Cost[Next]));
			const double NewG = G[Current] + Step;
			if (NewG < G[Next])
			{
				G[Next] = NewG;
				Parent[Next] = Current;
				Open.HeapPush({ NewG + Octile(Goal.X - NX, Goal.Y - NY, Settings.bAllowDiagonals), Next }, FOpenLess());
			}
		}
	}

	if (!bFound)
	{
		return false;
	}

	for (int32 Index = GoalIndex; Index != INDEX_NONE; Index = Parent[Index])
	{
		OutPath.Add(FIntPoint(Index % SizeX, Index / SizeX));
	}
	Algo::Reverse(OutPath);
	if (OutPathCost)
	{
		*OutPathCost = G[GoalIndex];
	}
	return true;
}
