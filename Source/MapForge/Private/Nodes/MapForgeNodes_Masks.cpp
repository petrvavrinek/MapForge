#include "Nodes/MapForgeNodes_Masks.h"

#include "Async/ParallelFor.h"
#include "Graph/MapForgeNodeContext.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgeNoise.h"
#include "Util/MapForgeRaster.h"

namespace UE::MapForge::MaskNodes
{
	/** Seeds from paths (with half width), POI footprints, portals and tagged regions. */
	void RasterizeSources(
		const FMapForgeGrid& Grid,
		TArray<uint8>& Seeds,
		const TArray<TSharedRef<const FMapForgePathsData>>& Paths,
		const FGameplayTagContainer& PathTypes,
		bool bPathWidth,
		const FMapForgePOIsData* POIs,
		const FMapForgePortalsData* Portals,
		double PortalRadius,
		const FMapForgeRegionsData* Regions,
		const FGameplayTagContainer& RegionTags,
		double ExtraRadius)
	{
		const float MinHalf = float(Grid.CellSize * 0.5);
		for (const TSharedRef<const FMapForgePathsData>& In : Paths)
		{
			for (const FMapPath& Path : In->Paths)
			{
				if (!NodeUtil::PassesTagFilter(Path.Type, PathTypes, FGameplayTagContainer()))
				{
					continue;
				}
				const NodeUtil::FPathShape Shape = NodeUtil::MakePathShape(Path);
				TArray<float> Half;
				for (const float H : Shape.HalfWidths) { Half.Add((bPathWidth ? FMath::Max(H, MinHalf) : MinHalf) + float(ExtraRadius)); }
				Raster::FillPolyline(Grid, Shape.Points, Half, Path.bClosed, Seeds);
				if (Path.bClosed)
				{
					Raster::FillPolygon(Grid, Shape.Points, Seeds);
				}
			}
		}
		if (POIs)
		{
			for (const FMapPOI& POI : POIs->POIs)
			{
				if (POI.Footprint.Shape == EMapFootprintShape::Polygon && POI.Footprint.Polygon.Num() >= 3)
				{
					TArray<FVector2D> World;
					for (const FVector2D& L : POI.Footprint.Polygon)
					{
						const FVector W = POI.Transform.TransformPosition(FVector(L.X, L.Y, 0.0));
						World.Add(FVector2D(W.X, W.Y));
					}
					Raster::FillPolygon(Grid, World, Seeds);
					const TArray<float> Extra = { float(ExtraRadius) };
					Raster::FillPolyline(Grid, World, Extra, true, Seeds);
				}
				else
				{
					Raster::FillCircle(Grid, NodeUtil::Pos2D(POI.Transform), POI.Footprint.Radius + ExtraRadius, Seeds);
				}
			}
		}
		if (Portals)
		{
			for (const FMapPortal& Portal : Portals->Portals)
			{
				Raster::FillCircle(Grid, NodeUtil::Pos2D(Portal.Transform), PortalRadius + ExtraRadius, Seeds);
			}
		}
		if (Regions && !RegionTags.IsEmpty())
		{
			for (const FMapRegion& Region : Regions->Regions)
			{
				if (Region.Tags.HasAny(RegionTags))
				{
					Raster::FillPolygon(Grid, Region.Polygon, Seeds);
				}
			}
		}
	}

	TSharedRef<FMapForgeMaskData> MakeMaskData(FName Name, const FMapForgeGrid& Grid, TArray<float>&& Values)
	{
		TSharedRef<FMapForgeMaskData> Out = MakeShared<FMapForgeMaskData>();
		Out->Mask = Raster::MakeMask(Name, Grid, MoveTemp(Values));
		return Out;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Distance To

void UMapForgeNode_DistanceTo::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths, /*bOptional*/ true, /*bMulti*/ true);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, true);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, true);
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions, true);
	Pins.AddOutput(TEXT("Mask"), EMapForgeDataType::Mask);
}

EMapForgeNodeResult UMapForgeNode_DistanceTo::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!Domain || !Domain->Bounds.bIsValid)
	{
		Ctx.Error(TEXT("Missing or empty Domain."));
		return EMapForgeNodeResult::Error;
	}
	const TSharedPtr<const FMapForgePOIsData> POIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	const TSharedPtr<const FMapForgeRegionsData> Regions = Ctx.GetInput<FMapForgeRegionsData>(TEXT("Regions"));

	const double Cell = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CellSize), CellSize), 25.0);
	const double MaxDist = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaxDistance), MaxDistance), 1.0);
	const bool bNorm = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, bNormalize), bNormalize);

	const FMapForgeGrid Grid = FMapForgeGrid::FromBounds(Domain->Bounds, Cell);
	TArray<uint8> Seeds;
	Seeds.SetNumZeroed(Grid.Num());
	MaskNodes::RasterizeSources(Grid, Seeds, Ctx.GetInputs<FMapForgePathsData>(TEXT("Paths")), PathTypes, bFromPathEdge,
		POIs.Get(), Portals.Get(), PortalRadius, Regions.Get(), RegionTags, 0.0);

	TArray<float> Values = Raster::DistanceTransform(Grid, Seeds);
	for (float& V : Values)
	{
		V = bNorm ? float(FMath::Min(V / MaxDist, 1.0)) : V;
	}
	Ctx.SetOutput(TEXT("Mask"), MaskNodes::MakeMaskData(MaskName, Grid, MoveTemp(Values)));
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Slope

void UMapForgeNode_SlopeMask::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("HeightField"), EMapForgeDataType::HeightField);
	Pins.AddOutput(TEXT("Mask"), EMapForgeDataType::Mask);
}

EMapForgeNodeResult UMapForgeNode_SlopeMask::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeHeightFieldData> In = Ctx.GetInput<FMapForgeHeightFieldData>(TEXT("HeightField"));
	if (!In || !In->HeightField.IsValid())
	{
		Ctx.Error(TEXT("Missing or empty HeightField."));
		return EMapForgeNodeResult::Error;
	}
	const double Range = FMath::Clamp<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, RangeDegrees), RangeDegrees), 1.0, 90.0);

	const FMapForgeGrid Grid = FMapForgeGrid::FromHeightField(In->HeightField);
	TArray<float> Heights;
	In->HeightField.CopyToArray(Heights);
	TArray<float> Values;
	Values.SetNumUninitialized(Grid.Num());
	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const int32 X0 = FMath::Max(X - 1, 0), X1 = FMath::Min(X + 1, Grid.SizeX - 1);
			const int32 Y0 = FMath::Max(Y - 1, 0), Y1 = FMath::Min(Y + 1, Grid.SizeY - 1);
			const double DX = (Heights[Grid.Index(X1, Y)] - Heights[Grid.Index(X0, Y)]) / (double(X1 - X0) * Grid.CellSize);
			const double DY = (Heights[Grid.Index(X, Y1)] - Heights[Grid.Index(X, Y0)]) / (double(Y1 - Y0) * Grid.CellSize);
			const double Degrees = FMath::RadiansToDegrees(FMath::Atan(FMath::Sqrt(DX * DX + DY * DY)));
			Values[Grid.Index(X, Y)] = float(FMath::Min(Degrees / Range, 1.0));
		}
	});
	Ctx.SetOutput(TEXT("Mask"), MaskNodes::MakeMaskData(MaskName, Grid, MoveTemp(Values)));
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Noise Mask

void UMapForgeNode_NoiseMask::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddOutput(TEXT("Mask"), EMapForgeDataType::Mask);
}

EMapForgeNodeResult UMapForgeNode_NoiseMask::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!Domain || !Domain->Bounds.bIsValid)
	{
		Ctx.Error(TEXT("Missing or empty Domain."));
		return EMapForgeNodeResult::Error;
	}
	const double Cell = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CellSize), CellSize), 25.0);
	const double Frequency = 1.0 / FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Wavelength), Wavelength), 100.0);
	const double C = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Contrast), Contrast);
	const double B = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Bias), Bias);
	Noise::FFbmSettings Fbm;
	Fbm.Octaves = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Octaves), Octaves), 1, 8);

	const FMapForgeGrid Grid = FMapForgeGrid::FromBounds(Domain->Bounds, Cell);
	const uint32 Seed = Ctx.GetRandom().GetUnsignedInt();
	TArray<float> Values;
	Values.SetNumUninitialized(Grid.Num());
	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const FVector2D P = Grid.Position(X, Y);
			const double N = Noise::Fbm2D(P.X * Frequency, P.Y * Frequency, Seed, Fbm);
			Values[Grid.Index(X, Y)] = float(FMath::Clamp(0.5 + 0.5 * N * C + B, 0.0, 1.0));
		}
	});
	Ctx.SetOutput(TEXT("Mask"), MaskNodes::MakeMaskData(MaskName, Grid, MoveTemp(Values)));
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Combine Masks

void UMapForgeNode_CombineMasks::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("A"), EMapForgeDataType::Mask);
	Pins.AddInput(TEXT("B"), EMapForgeDataType::Mask, true);
	Pins.AddOutput(TEXT("Mask"), EMapForgeDataType::Mask);
}

EMapForgeNodeResult UMapForgeNode_CombineMasks::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeMaskData> A = Ctx.GetInput<FMapForgeMaskData>(TEXT("A"));
	const TSharedPtr<const FMapForgeMaskData> B = Ctx.GetInput<FMapForgeMaskData>(TEXT("B"));
	if (!A)
	{
		Ctx.Error(TEXT("Missing A."));
		return EMapForgeNodeResult::Error;
	}
	const bool bBinary = Operation != EMapForgeMaskOp::Remap && Operation != EMapForgeMaskOp::Invert;
	if (bBinary && !B)
	{
		Ctx.Error(TEXT("This operation needs input B."));
		return EMapForgeNodeResult::Error;
	}

	const FMapForgeGrid Grid = FMapForgeGrid::FromMask(A->Mask);
	TArray<float> Values = A->Mask.Values;
	const double InRange = FMath::Max<double>(InMax - InMin, UE_DOUBLE_SMALL_NUMBER);
	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const int32 I = Grid.Index(X, Y);
			const double VA = Values[I];
			double VB = B ? B->Mask.Sample(Grid.Position(X, Y)) : 0.0;
			if (bInvertB) { VB = 1.0 - VB; }
			double R = VA;
			switch (Operation)
			{
			case EMapForgeMaskOp::Add: R = VA + VB; break;
			case EMapForgeMaskOp::Subtract: R = VA - VB; break;
			case EMapForgeMaskOp::Multiply: R = VA * VB; break;
			case EMapForgeMaskOp::Min: R = FMath::Min(VA, VB); break;
			case EMapForgeMaskOp::Max: R = FMath::Max(VA, VB); break;
			case EMapForgeMaskOp::Remap: R = FMath::Lerp(double(OutMin), double(OutMax), FMath::Clamp((VA - InMin) / InRange, 0.0, 1.0)); break;
			case EMapForgeMaskOp::Invert: R = 1.0 - VA; break;
			}
			Values[I] = float(bClamp01 ? FMath::Clamp(R, 0.0, 1.0) : R);
		}
	});
	Ctx.SetOutput(TEXT("Mask"), MaskNodes::MakeMaskData(OutputName.IsNone() ? A->Mask.Name : OutputName, Grid, MoveTemp(Values)));
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Exclusion Mask

void UMapForgeNode_ExclusionMask::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths, true, true);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, true);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, true);
	Pins.AddInput(TEXT("Anchors"), EMapForgeDataType::Anchors, true, true);
	Pins.AddOutput(TEXT("Mask"), EMapForgeDataType::Mask);
}

EMapForgeNodeResult UMapForgeNode_ExclusionMask::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!Domain || !Domain->Bounds.bIsValid)
	{
		Ctx.Error(TEXT("Missing or empty Domain."));
		return EMapForgeNodeResult::Error;
	}
	const TSharedPtr<const FMapForgePOIsData> POIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	const double Cell = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CellSize), CellSize), 25.0);
	const double M = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Margin), Margin);
	const double F = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Falloff), Falloff);

	const FMapForgeGrid Grid = FMapForgeGrid::FromBounds(Domain->Bounds, Cell);
	TArray<uint8> Seeds;
	Seeds.SetNumZeroed(Grid.Num());
	MaskNodes::RasterizeSources(Grid, Seeds, Ctx.GetInputs<FMapForgePathsData>(TEXT("Paths")), FGameplayTagContainer(), true,
		POIs.Get(), Portals.Get(), PortalRadius, nullptr, FGameplayTagContainer(), 0.0);
	for (const TSharedRef<const FMapForgeAnchorsData>& Anchors : Ctx.GetInputs<FMapForgeAnchorsData>(TEXT("Anchors")))
	{
		for (const FMapAnchor& Anchor : Anchors->Anchors)
		{
			if (Anchor.Radius > 0.f)
			{
				Raster::FillCircle(Grid, NodeUtil::Pos2D(Anchor.Transform), Anchor.Radius, Seeds);
			}
		}
	}

	TArray<float> Values = Raster::DistanceTransform(Grid, Seeds);
	for (float& V : Values)
	{
		V = float(1.0 - Raster::SmoothStep(M, M + F, V));
	}
	Ctx.SetOutput(TEXT("Mask"), MaskNodes::MakeMaskData(MaskName, Grid, MoveTemp(Values)));
	return EMapForgeNodeResult::Success;
}
