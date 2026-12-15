#include "Util/MapForgeNodeUtil.h"

#include "Util/MapForgeGeometry.h"

FTransform UE::MapForge::NodeUtil::MakePlanarTransform(const FVector2D& Position, const FVector2D& Direction)
{
	const double Yaw = Direction.IsNearlyZero() ? 0.0 : FMath::RadiansToDegrees(FMath::Atan2(Direction.Y, Direction.X));
	return FTransform(FRotator(0.0, Yaw, 0.0), FVector(Position.X, Position.Y, 0.0));
}

const FMapPortal* UE::MapForge::NodeUtil::FindPortal(TConstArrayView<FMapPortal> Portals, FName Key)
{
	for (const FMapPortal& Portal : Portals)
	{
		if (Portal.Key == Key)
		{
			return &Portal;
		}
	}
	return nullptr;
}

bool UE::MapForge::NodeUtil::PassesTagFilter(const FGameplayTagContainer& Tags, const FGameplayTagContainer& AnyOf, const FGameplayTagContainer& NoneOf)
{
	if (!AnyOf.IsEmpty() && !Tags.HasAny(AnyOf))
	{
		return false;
	}
	return NoneOf.IsEmpty() || !Tags.HasAny(NoneOf);
}

bool UE::MapForge::NodeUtil::PassesTagFilter(const FGameplayTag& Tag, const FGameplayTagContainer& AnyOf, const FGameplayTagContainer& NoneOf)
{
	if (!AnyOf.IsEmpty() && !Tag.MatchesAny(AnyOf))
	{
		return false;
	}
	return NoneOf.IsEmpty() || !Tag.MatchesAny(NoneOf);
}

UE::MapForge::NodeUtil::FRegionLookup::FRegionLookup(TConstArrayView<FMapRegion> InRegions)
	: Regions(InRegions)
{
	Boxes.Reserve(Regions.Num());
	for (const FMapRegion& Region : Regions)
	{
		Boxes.Add(Geometry::PolygonBounds(Region.Polygon));
	}
}

int32 UE::MapForge::NodeUtil::FRegionLookup::Find(const FVector2D& P) const
{
	for (int32 Index = 0; Index < Regions.Num(); ++Index)
	{
		if (Boxes[Index].bIsValid && Boxes[Index].IsInside(P) && Geometry::IsPointInPolygon(Regions[Index].Polygon, P))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

UE::MapForge::NodeUtil::FPathShape UE::MapForge::NodeUtil::MakePathShape(const FMapPath& Path)
{
	FPathShape Shape;
	Shape.Path = &Path;
	Shape.Points.Reserve(Path.Points.Num());
	Shape.HalfWidths.Reserve(Path.Points.Num());
	for (const FMapPathPoint& P : Path.Points)
	{
		Shape.Points.Add(P.Pos);
		Shape.HalfWidths.Add(P.Width * 0.5f);
		Shape.Box += P.Pos;
	}
	return Shape;
}

double UE::MapForge::NodeUtil::DistanceToPathEdges(TConstArrayView<FPathShape> Shapes, const FVector2D& P, const FMapPath** OutPath)
{
	double Best = UE_BIG_NUMBER;
	for (const FPathShape& Shape : Shapes)
	{
		const int32 Num = Shape.Points.Num();
		if (Num == 0)
		{
			continue;
		}
		const bool bClosed = Shape.Path && Shape.Path->bClosed;
		const int32 NumSegments = Num == 1 ? 1 : (bClosed ? Num : Num - 1);
		for (int32 I = 0; I < NumSegments; ++I)
		{
			const int32 J = Num == 1 ? 0 : (I + 1) % Num;
			double T = 0.0;
			const double Dist = FMath::Sqrt(Geometry::DistanceToSegmentSquared(P, Shape.Points[I], Shape.Points[J], &T))
				- FMath::Lerp(double(Shape.HalfWidths[I]), double(Shape.HalfWidths[J]), T);
			if (Dist < Best)
			{
				Best = Dist;
				if (OutPath)
				{
					*OutPath = Shape.Path;
				}
			}
		}
		if (bClosed && Num >= 3 && Geometry::IsPointInPolygon(Shape.Points, P))
		{
			Best = FMath::Min(Best, -1.0); // Inside a lake.
			if (OutPath) { *OutPath = Shape.Path; }
		}
	}
	return Best;
}

FVector2D UE::MapForge::NodeUtil::RandomPointInPolygon(TConstArrayView<FVector2D> Polygon, FRandomStream& Random, int32 MaxTries)
{
	const FBox2D Box = Geometry::PolygonBounds(Polygon);
	if (!Box.bIsValid)
	{
		return FVector2D::ZeroVector;
	}
	const FVector2D Size = Box.GetSize();
	for (int32 Try = 0; Try < MaxTries; ++Try)
	{
		const FVector2D P(Box.Min.X + Random.GetFraction() * Size.X, Box.Min.Y + Random.GetFraction() * Size.Y);
		if (Geometry::IsPointInPolygon(Polygon, P))
		{
			return P;
		}
	}
	return Geometry::Centroid(Polygon);
}

double UE::MapForge::NodeUtil::FootprintRadius(const FMapFootprint& Footprint)
{
	if (Footprint.Shape == EMapFootprintShape::Circle || Footprint.Polygon.Num() < 3)
	{
		return Footprint.Radius;
	}
	double MaxSq = 0.0;
	for (const FVector2D& P : Footprint.Polygon)
	{
		MaxSq = FMath::Max(MaxSq, P.SizeSquared());
	}
	return FMath::Sqrt(MaxSq);
}

double UE::MapForge::NodeUtil::DistanceToFootprint(const FMapPOI& POI, const FVector2D& P)
{
	return FMath::Max(SignedDistanceToFootprint(POI, P), 0.0);
}

double UE::MapForge::NodeUtil::SignedDistanceToFootprint(const FMapPOI& POI, const FVector2D& P)
{
	const FMapFootprint& F = POI.Footprint;
	if (F.Shape == EMapFootprintShape::Circle || F.Polygon.Num() < 3)
	{
		return FVector2D::Distance(Pos2D(POI.Transform), P) - F.Radius;
	}
	const FVector Local3 = POI.Transform.InverseTransformPosition(FVector(P.X, P.Y, POI.Transform.GetLocation().Z));
	const FVector2D Local(Local3.X, Local3.Y);
	const double Distance = Geometry::DistanceToPolyline(F.Polygon, Local, true);
	return Geometry::IsPointInPolygon(F.Polygon, Local) ? -Distance : Distance;
}

double UE::MapForge::NodeUtil::LowestShoreHeight(TConstArrayView<FVector2D> Outline, TConstArrayView<FPathShape> Rivers, double Step, double RiverMargin, TFunctionRef<double(const FVector2D&)> Height)
{
	double Lowest = UE_BIG_NUMBER;
	double LowestAnywhere = UE_BIG_NUMBER;
	for (int32 I = 0; I < Outline.Num(); ++I)
	{
		const FVector2D& A = Outline[I];
		const FVector2D& B = Outline[(I + 1) % Outline.Num()];
		const int32 Sub = FMath::Max(1, FMath::CeilToInt32(FVector2D::Distance(A, B) / FMath::Max(Step, 1.0)));
		for (int32 S = 0; S < Sub; ++S)
		{
			const FVector2D P = FMath::Lerp(A, B, double(S) / Sub);
			const double H = Height(P);
			LowestAnywhere = FMath::Min(LowestAnywhere, H);
			if (Rivers.IsEmpty() || DistanceToPathEdges(Rivers, P) > RiverMargin)
			{
				Lowest = FMath::Min(Lowest, H);
			}
		}
	}
	return Lowest < UE_BIG_NUMBER ? Lowest : LowestAnywhere;
}
