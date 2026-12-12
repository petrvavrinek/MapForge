#include "Graph/MapForgeDataTypes.h"

#include "Graph/MapForgeDiagnostics.h"
#include "MapForgeModule.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeRaster.h"

FString UE::MapForge::DataTypeToString(EMapForgeDataType Type)
{
	return StaticEnum<EMapForgeDataType>()->GetNameStringByValue(int64(Type));
}

const FName UE::MapForge::WallSDFMaskName(TEXT("WallSDF"));

bool FMapForgeDomainData::IsInside(const FVector2D& Point) const
{
	if (!Bounds.bIsValid || !Bounds.IsInside(Point))
	{
		return false;
	}
	if (HasWalls() && WallSDF.Sample(Point) > 0.f)
	{
		return false;
	}
	return Boundary.Num() < 3 || UE::MapForge::Geometry::IsPointInPolygon(Boundary, Point);
}

double FMapForgeDomainData::GetWallDistance(const FVector2D& Point) const
{
	return HasWalls() ? -double(WallSDF.Sample(Point)) : UE_BIG_NUMBER;
}

double FMapForgeDomainData::GetClearance(const FVector2D& Point) const
{
	if (!IsInside(Point))
	{
		return 0.0;
	}
	double Clearance = UE_BIG_NUMBER;
	if (Boundary.Num() >= 3)
	{
		Clearance = UE::MapForge::Geometry::DistanceToPolyline(Boundary, Point, /*bClosed*/ true);
	}
	if (HasWalls())
	{
		Clearance = FMath::Min(Clearance, FMath::Max(GetWallDistance(Point), 0.0));
	}
	return Clearance;
}

FVector2D FMapForgeDomainData::GetWallNormal(const FVector2D& Point) const
{
	if (!HasWalls())
	{
		return FVector2D::ZeroVector;
	}
	const double H = WallSDF.CellSize;
	const FVector2D Gradient(
		WallSDF.Sample(Point + FVector2D(H, 0.0)) - WallSDF.Sample(Point - FVector2D(H, 0.0)),
		WallSDF.Sample(Point + FVector2D(0.0, H)) - WallSDF.Sample(Point - FVector2D(0.0, H)));
	return (-Gradient).GetSafeNormal();
}

double FMapForgeDomainData::GetPlayableArea() const
{
	if (!Bounds.bIsValid)
	{
		return 0.0;
	}
	if (!HasWalls())
	{
		return Boundary.Num() >= 3 ? FMath::Abs(UE::MapForge::Geometry::SignedArea(Boundary)) : Bounds.GetArea();
	}
	// Count wall-grid samples that are inside (each stands for one cell of area).
	const FMapForgeGrid Grid = FMapForgeGrid::FromMask(WallSDF);
	TArray<uint8> Inside;
	RasterizeInside(Grid, Inside);
	int64 Count = 0;
	for (const uint8 V : Inside)
	{
		Count += V;
	}
	return double(Count) * Grid.CellSize * Grid.CellSize;
}

void FMapForgeDomainData::RasterizeInside(const FMapForgeGrid& Grid, TArray<uint8>& Values) const
{
	using namespace UE::MapForge;
	Values.Reset();
	Values.SetNumZeroed(Grid.Num());
	if (!Bounds.bIsValid)
	{
		return;
	}
	Raster::FillPolygon(Grid, Boundary.Num() >= 3 ? TArray<FVector2D>(Boundary) : Geometry::MakeBoxPolygon(Bounds), Values);
	if (HasWalls())
	{
		for (int32 I = 0; I < Values.Num(); ++I)
		{
			if (Values[I] && WallSDF.Sample(Grid.Position(I)) > 0.f)
			{
				Values[I] = 0;
			}
		}
	}
}

FString FMapForgeDiagnostic::ToString() const
{
	FString Out;
	if (!NodeTitle.IsEmpty())
	{
		Out += FString::Printf(TEXT("[%s] "), *NodeTitle);
	}
	if (Attempt != INDEX_NONE)
	{
		Out += FString::Printf(TEXT("(attempt %d) "), Attempt);
	}
	return Out + Message;
}

bool UE::MapForge::HasErrors(TConstArrayView<FMapForgeDiagnostic> Diagnostics)
{
	for (const FMapForgeDiagnostic& D : Diagnostics)
	{
		if (D.Severity == EMapForgeSeverity::Error)
		{
			return true;
		}
	}
	return false;
}

void UE::MapForge::LogDiagnostics(TConstArrayView<FMapForgeDiagnostic> Diagnostics, const FString& Prefix)
{
	for (const FMapForgeDiagnostic& D : Diagnostics)
	{
		switch (D.Severity)
		{
		case EMapForgeSeverity::Error:
			UE_LOG(LogMapForge, Error, TEXT("%s%s"), *Prefix, *D.ToString());
			break;
		case EMapForgeSeverity::Warning:
			UE_LOG(LogMapForge, Warning, TEXT("%s%s"), *Prefix, *D.ToString());
			break;
		default:
			UE_LOG(LogMapForge, Log, TEXT("%s%s"), *Prefix, *D.ToString());
			break;
		}
	}
}
