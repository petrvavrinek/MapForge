#include "MapForgePCGSource.h"

#include "Misc/ScopeRWLock.h"
#include "PCGComponent.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"

bool FMapForgePCGSource::InRegionFilter(const FVector2D& P) const
{
	if (RegionFilter.IsEmpty() || !Layout)
	{
		return true;
	}
	for (const int32 Index : RegionFilter)
	{
		if (UE::MapForge::Geometry::IsPointInPolygon(Layout->Regions[Index].Polygon, P))
		{
			return true;
		}
	}
	return false;
}

bool FMapForgePCGSource::InFootprint(const FVector2D& P) const
{
	const FMapPOI* POI = GetPOI();
	return !POI || UE::MapForge::NodeUtil::DistanceToFootprint(*POI, P) <= 0.0;
}

float FMapForgePCGSource::FootprintDistance(const FVector2D& P) const
{
	const FMapPOI* POI = GetPOI();
	if (!POI)
	{
		return 0.f;
	}
	const double Radius = FMath::Max(UE::MapForge::NodeUtil::FootprintRadius(POI->Footprint), 1.0);
	return float(FMath::Clamp(FVector2D::Distance(UE::MapForge::NodeUtil::Pos2D(POI->Transform), P) / Radius, 0.0, 1.0));
}

FVector FMapForgePCGSource::ToWorld(const FVector2D& P) const
{
	const double Z = Layout ? Layout->HeightField.SampleHeight(P) : 0.0;
	return InstanceTransform.TransformPosition(FVector(P.X, P.Y, Z));
}

namespace UE::MapForge::PCG
{
	namespace
	{
		FRWLock RegistryLock;
		TMap<const UObject*, TSharedRef<const FMapForgePCGSource>> Registry;
	}

	void RegisterSource(const UPCGComponent* Component, TSharedRef<const FMapForgePCGSource> Source)
	{
		FWriteScopeLock Lock(RegistryLock);
		Registry.Add(Component, MoveTemp(Source));
	}

	void UnregisterSource(const UPCGComponent* Component)
	{
		FWriteScopeLock Lock(RegistryLock);
		Registry.Remove(Component);
	}

	TSharedPtr<const FMapForgePCGSource> FindSource(const UObject* ExecutionSource)
	{
		FReadScopeLock Lock(RegistryLock);
		const TSharedRef<const FMapForgePCGSource>* Found = Registry.Find(ExecutionSource);
		return Found ? TSharedPtr<const FMapForgePCGSource>(*Found) : nullptr;
	}
}
