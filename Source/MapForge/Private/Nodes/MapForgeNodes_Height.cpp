#include "Nodes/MapForgeNodes_Height.h"

#include "Async/ParallelFor.h"
#include "Graph/MapForgeNodeContext.h"
#include "MapForgeGameplayTags.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgeNoise.h"
#include "Util/MapForgeRaster.h"

namespace UE::MapForge::HeightNodes
{
	/** Bilinear sample of a vertex-aligned flat array, clamped. */
	double SampleFlat(const FMapForgeGrid& Grid, TConstArrayView<float> Values, const FVector2D& P)
	{
		const double FX = FMath::Clamp((P.X - Grid.Origin.X) / Grid.CellSize, 0.0, double(Grid.SizeX - 1));
		const double FY = FMath::Clamp((P.Y - Grid.Origin.Y) / Grid.CellSize, 0.0, double(Grid.SizeY - 1));
		const int32 X0 = FMath::Min(FMath::FloorToInt32(FX), Grid.SizeX - 2);
		const int32 Y0 = FMath::Min(FMath::FloorToInt32(FY), Grid.SizeY - 2);
		const double TX = FX - X0;
		const double TY = FY - Y0;
		const double H00 = Values[Grid.Index(X0, Y0)];
		const double H10 = Values[Grid.Index(X0 + 1, Y0)];
		const double H01 = Values[Grid.Index(X0, Y0 + 1)];
		const double H11 = Values[Grid.Index(X0 + 1, Y0 + 1)];
		return FMath::Lerp(FMath::Lerp(H00, H10, TX), FMath::Lerp(H01, H11, TX), TY);
	}

	/** Centred moving average with a window of 2 * Radius + 1 samples (clamped at the ends). */
	void MovingAverage(TArray<double>& Values, int32 Radius)
	{
		const int32 Num = Values.Num();
		if (Radius <= 0 || Num < 3)
		{
			return;
		}
		TArray<double> Prefix;
		Prefix.SetNumUninitialized(Num + 1);
		Prefix[0] = 0.0;
		for (int32 I = 0; I < Num; ++I) { Prefix[I + 1] = Prefix[I] + Values[I]; }
		for (int32 I = 0; I < Num; ++I)
		{
			const int32 Lo = FMath::Max(I - Radius, 0);
			const int32 Hi = FMath::Min(I + Radius, Num - 1);
			Values[I] = (Prefix[Hi + 1] - Prefix[Lo]) / double(Hi - Lo + 1);
		}
	}

	TSharedPtr<const FMapForgeHeightFieldData> GetHeight(FMapForgeNodeContext& Ctx)
	{
		const TSharedPtr<const FMapForgeHeightFieldData> In = Ctx.GetInput<FMapForgeHeightFieldData>(TEXT("HeightField"));
		if (!In || !In->HeightField.IsValid())
		{
			Ctx.Error(TEXT("Missing or empty HeightField."));
			return nullptr;
		}
		return In;
	}

	TSharedRef<FMapForgeHeightFieldData> MakeOutput(const FMapForgeHeightFieldData& In, TConstArrayView<float> Heights)
	{
		TSharedRef<FMapForgeHeightFieldData> Out = MakeShared<FMapForgeHeightFieldData>(In);
		Out->HeightField.SetFromArray(Heights);
		return Out;
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Plateaus / Cliffs

void UMapForgeNode_Plateaus::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("HeightField"), EMapForgeDataType::HeightField);
	Pins.AddOutput(TEXT("HeightField"), EMapForgeDataType::HeightField);
	Pins.AddOutput(TEXT("CliffMask"), EMapForgeDataType::Mask);
}

EMapForgeNodeResult UMapForgeNode_Plateaus::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeHeightFieldData> In = HeightNodes::GetHeight(Ctx);
	if (!In)
	{
		return EMapForgeNodeResult::Error;
	}

	const double Step = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, StepHeight), StepHeight), 10.0);
	const double Riser = FMath::Clamp<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, RiserFraction), RiserFraction), 0.01, 1.0);
	const double Amount = FMath::Clamp<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Strength), Strength), 0.0, 1.0);
	const double Threshold = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CoverageThreshold), CoverageThreshold);
	const double Blend = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CoverageBlend), CoverageBlend), 0.001);
	const double Frequency = 1.0 / FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CoverageWavelength), CoverageWavelength), 100.0);
	const double Cliff = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CliffSlope), CliffSlope), 0.05);

	const FMapHeightField& HF = In->HeightField;
	const FMapForgeGrid Grid = FMapForgeGrid::FromHeightField(HF);
	TArray<float> Heights;
	HF.CopyToArray(Heights);

	const uint32 CoverageSeed = Ctx.GetRandom().GetUnsignedInt();
	const Noise::FFbmSettings Fbm{ 3, 2.0, 0.5, false };
	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const FVector2D P = Grid.Position(X, Y);
			const double Coverage = 0.5 + 0.5 * Noise::Fbm2D(P.X * Frequency, P.Y * Frequency, CoverageSeed, Fbm);
			const double W = Amount * Raster::SmoothStep(Threshold, Threshold + Blend, Coverage);
			if (W <= 0.0)
			{
				continue;
			}
			float& H = Heights[Grid.Index(X, Y)];
			const double Level = H / Step;
			const double K = FMath::FloorToDouble(Level);
			const double F = Level - K;
			const double G = Raster::SmoothStep(1.0 - Riser, 1.0, F);
			H = float(FMath::Lerp(double(H), (K + G) * Step, W));
		}
	});

	// Cliff mask from the terraced slope.
	TArray<float> CliffValues;
	CliffValues.SetNumZeroed(Grid.Num());
	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const int32 X0 = FMath::Max(X - 1, 0), X1 = FMath::Min(X + 1, Grid.SizeX - 1);
			const int32 Y0 = FMath::Max(Y - 1, 0), Y1 = FMath::Min(Y + 1, Grid.SizeY - 1);
			const double DX = (Heights[Grid.Index(X1, Y)] - Heights[Grid.Index(X0, Y)]) / (double(X1 - X0) * Grid.CellSize);
			const double DY = (Heights[Grid.Index(X, Y1)] - Heights[Grid.Index(X, Y0)]) / (double(Y1 - Y0) * Grid.CellSize);
			CliffValues[Grid.Index(X, Y)] = float(Raster::SmoothStep(Cliff * 0.7, Cliff, FMath::Sqrt(DX * DX + DY * DY)));
		}
	});

	TSharedRef<FMapForgeMaskData> Mask = MakeShared<FMapForgeMaskData>();
	Mask->Mask = Raster::MakeMask(CliffMaskName, Grid, MoveTemp(CliffValues));
	Ctx.SetOutput(TEXT("HeightField"), HeightNodes::MakeOutput(*In, Heights));
	Ctx.SetOutput(TEXT("CliffMask"), Mask);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Carve Paths

UMapForgeNode_CarvePaths::UMapForgeNode_CarvePaths()
{
	FMapForgeCarveProfile& Road = Profiles.AddDefaulted_GetRef();
	Road.Type = MapForgeTags::Path_Road;
	Road.BlendDistance = 900.f;

	FMapForgeCarveProfile& Trail = Profiles.AddDefaulted_GetRef();
	Trail.Type = MapForgeTags::Path_Trail;
	Trail.BlendDistance = 600.f;

	FMapForgeCarveProfile& River = Profiles.AddDefaulted_GetRef();
	River.Type = MapForgeTags::Path_River;
	River.Mode = EMapForgeCarveMode::Channel;
	River.BlendDistance = 700.f;
	River.Depth = 250.f;
	River.ProfileSmoothing = 4000.f;
	River.Priority = 10;

	FMapForgeCarveProfile& Lake = Profiles.AddDefaulted_GetRef();
	Lake.Type = MapForgeTags::Path_Lake;
	Lake.Mode = EMapForgeCarveMode::Channel;
	Lake.BlendDistance = 1200.f;
	Lake.Depth = 350.f;
	Lake.Priority = 11;
}

void UMapForgeNode_CarvePaths::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("HeightField"), EMapForgeDataType::HeightField);
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths, /*bOptional*/ false, /*bMulti*/ true);
	Pins.AddOutput(TEXT("HeightField"), EMapForgeDataType::HeightField);
}

EMapForgeNodeResult UMapForgeNode_CarvePaths::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeHeightFieldData> In = HeightNodes::GetHeight(Ctx);
	if (!In)
	{
		return EMapForgeNodeResult::Error;
	}

	const FMapForgeGrid Grid = FMapForgeGrid::FromHeightField(In->HeightField);
	TArray<float> Heights;
	In->HeightField.CopyToArray(Heights);

	// (Priority, input order) so carving order is stable.
	struct FJob
	{
		const FMapPath* Path;
		const FMapForgeCarveProfile* Profile;
		int32 Order;
	};
	TArray<FJob> Jobs;
	for (const TSharedRef<const FMapForgePathsData>& Input : Ctx.GetInputs<FMapForgePathsData>(TEXT("Paths")))
	{
		for (const FMapPath& Path : Input->Paths)
		{
			if (const FMapForgeCarveProfile* Profile = Profiles.FindByPredicate([&Path](const FMapForgeCarveProfile& P) { return P.Type == Path.Type; }))
			{
				if (Path.Points.Num() >= 2)
				{
					Jobs.Add({ &Path, Profile, Jobs.Num() });
				}
			}
		}
	}
	Jobs.StableSort([](const FJob& A, const FJob& B) { return A.Profile->Priority != B.Profile->Priority ? A.Profile->Priority < B.Profile->Priority : A.Order < B.Order; });

	// Per-path scratch: nearest distance, target height and half width per touched vertex.
	TArray<float> BestDist;
	BestDist.Init(TNumericLimits<float>::Max(), Grid.Num());
	TArray<float> Target;
	Target.SetNumUninitialized(Grid.Num());
	TArray<float> HalfWidth;
	HalfWidth.SetNumUninitialized(Grid.Num());
	TArray<int32> Touched;

	// Rivers: a lake's surface does not follow the bed of the river running into it.
	TArray<NodeUtil::FPathShape> Rivers;
	// Lakes whose water line a river has to meet (carved after it): found before the first river is carved.
	struct FLake
	{
		const FMapPath* Path = nullptr;
		TArray<FVector2D> Outline;
		double Surface = 0.0;
		double Blend = 0.0;
	};
	TArray<FLake> Lakes;
	bool bLakesFound = false;
	for (const FJob& Job : Jobs)
	{
		if (!Job.Path->bClosed && Job.Profile->Mode == EMapForgeCarveMode::Channel)
		{
			Rivers.Add(NodeUtil::MakePathShape(*Job.Path));
		}
	}

	for (const FJob& Job : Jobs)
	{
		if (Ctx.IsCancelled())
		{
			return EMapForgeNodeResult::Error;
		}

		const FMapPath& Path = *Job.Path;
		const FMapForgeCarveProfile& Profile = *Job.Profile;
		const bool bChannel = Profile.Mode == EMapForgeCarveMode::Channel;
		const double Blend = Profile.BlendDistance;
		Touched.Reset();

		if (Path.bClosed)
		{
			// Lake / closed area: flat bed inside the outline, bank outside.
			TArray<FVector2D> Outline;
			for (const FMapPathPoint& P : Path.Points) { Outline.Add(P.Pos); }
			double Surface = NodeUtil::LowestShoreHeight(Outline, Rivers, Grid.CellSize, Grid.CellSize,
				[&Grid, &Heights](const FVector2D& P) { return HeightNodes::SampleFlat(Grid, Heights, P); });
			if (const FLake* Lake = Lakes.FindByPredicate([&Path](const FLake& L) { return L.Path == &Path; }))
			{
				Surface = FMath::Min(Surface, Lake->Surface);
			}
			FIntPoint Min, Max;
			if (!Grid.CellRange(Geometry::PolygonBounds(Outline).ExpandBy(Blend), Min, Max))
			{
				continue;
			}
			for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
			{
				for (int32 X = Min.X; X <= Max.X; ++X)
				{
					const FVector2D P = Grid.Position(X, Y);
					const double D = Geometry::DistanceToPolyline(Outline, P, true);
					float& H = Heights[Grid.Index(X, Y)];
					if (Geometry::IsPointInPolygon(Outline, P))
					{
						const double Bed = bChannel ? Surface - Profile.Depth * Raster::SmoothStep(0.0, FMath::Max(Blend, 1.0), D) : Surface;
						H = float(bChannel ? FMath::Min(double(H), Bed) : Bed);
					}
					else if (D < Blend)
					{
						const double Mixed = FMath::Lerp(Surface, double(H), Raster::SmoothStep(0.0, Blend, D));
						H = float(bChannel ? FMath::Min(double(H), Mixed) : Mixed);
					}
				}
			}
			continue;
		}

		// Resample the path at the grid spacing.
		TArray<FVector2D> Pts;
		TArray<double> Widths;
		for (int32 I = 0; I + 1 < Path.Points.Num(); ++I)
		{
			const FMapPathPoint& A = Path.Points[I];
			const FMapPathPoint& B = Path.Points[I + 1];
			const int32 Sub = FMath::Max(1, FMath::CeilToInt32(FVector2D::Distance(A.Pos, B.Pos) / Grid.CellSize));
			for (int32 S = 0; S < Sub; ++S)
			{
				const double T = double(S) / Sub;
				Pts.Add(FMath::Lerp(A.Pos, B.Pos, T));
				Widths.Add(FMath::Lerp(double(A.Width), double(B.Width), T));
			}
		}
		Pts.Add(Path.Points.Last().Pos);
		Widths.Add(Path.Points.Last().Width);

		// Height profile along the path.
		TArray<double> Profile1D;
		for (const FVector2D& P : Pts) { Profile1D.Add(HeightNodes::SampleFlat(Grid, Heights, P)); }
		HeightNodes::MovingAverage(Profile1D, FMath::RoundToInt32(Profile.ProfileSmoothing * 0.5 / Grid.CellSize));
		if (bChannel)
		{
			/**
			 * The water line stays below both banks: carving only lowers the ground, so a water line above a low bank would hang in the air.
			 * Both ends count too, half a width past the path.
			 */
			for (int32 I = 0; I < Pts.Num(); ++I)
			{
				const FVector2D Along = (Pts[FMath::Min(I + 1, Pts.Num() - 1)] - Pts[FMath::Max(I - 1, 0)]).GetSafeNormal() * (Widths[I] * 0.5);
				const FVector2D Across(-Along.Y, Along.X);
				Profile1D[I] = FMath::Min3(Profile1D[I], HeightNodes::SampleFlat(Grid, Heights, Pts[I] + Across), HeightNodes::SampleFlat(Grid, Heights, Pts[I] - Across));
				if (I == 0 || I == Pts.Num() - 1)
				{
					Profile1D[I] = FMath::Min(Profile1D[I], HeightNodes::SampleFlat(Grid, Heights, I == 0 ? Pts[I] - Along : Pts[I] + Along));
				}
			}
			if (!bLakesFound)
			{
				bLakesFound = true;
				for (const FJob& Other : Jobs)
				{
					if (Other.Path->bClosed && Other.Path->Points.Num() >= 3 && Other.Profile->Mode == EMapForgeCarveMode::Channel && Other.Profile->Priority >= Profile.Priority)
					{
						FLake& Lake = Lakes.AddDefaulted_GetRef();
						Lake.Path = Other.Path;
						for (const FMapPathPoint& P : Other.Path->Points) { Lake.Outline.Add(P.Pos); }
						Lake.Blend = FMath::Max<double>(Other.Profile->BlendDistance, 1.0);
						Lake.Surface = NodeUtil::LowestShoreHeight(Lake.Outline, Rivers, Grid.CellSize, Grid.CellSize,
							[&Grid, &Heights](const FVector2D& P) { return HeightNodes::SampleFlat(Grid, Heights, P); });
					}
				}
			}
			// The river comes down to the lake the way the lake's banks do; they would cut its channel away otherwise.
			FLake* EndLake = Lakes.FindByPredicate([&Pts](const FLake& L) { return Geometry::IsPointInPolygon(L.Outline, Pts.Last()); });
			if (EndLake)
			{
				for (int32 I = 0; I < Pts.Num(); ++I)
				{
					const double D = Geometry::IsPointInPolygon(EndLake->Outline, Pts[I]) ? 0.0 : FMath::Max(Geometry::DistanceToPolyline(EndLake->Outline, Pts[I], true) - Widths[I] * 0.5, 0.0);
					if (D < EndLake->Blend)
					{
						Profile1D[I] = FMath::Min(Profile1D[I], FMath::Lerp(EndLake->Surface, FMath::Max(Profile1D[I], EndLake->Surface), Raster::SmoothStep(0.0, EndLake->Blend, D)));
					}
				}
			}
			// Water never flows uphill: running minimum along the flow, then the bed below it.
			for (int32 I = 1; I < Profile1D.Num(); ++I) { Profile1D[I] = FMath::Min(Profile1D[I], Profile1D[I - 1]); }
			if (EndLake)
			{
				EndLake->Surface = FMath::Min(EndLake->Surface, Profile1D.Last());
			}
		}

		for (int32 I = 0; I + 1 < Pts.Num(); ++I)
		{
			const FVector2D A = Pts[I];
			const FVector2D B = Pts[I + 1];
			const double Reach = FMath::Max(Widths[I], Widths[I + 1]) * 0.5 + Blend;
			FBox2D Box(ForceInit);
			Box += A;
			Box += B;
			FIntPoint Min, Max;
			if (!Grid.CellRange(Box.ExpandBy(Reach), Min, Max))
			{
				continue;
			}
			for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
			{
				for (int32 X = Min.X; X <= Max.X; ++X)
				{
					double T = 0.0;
					const double D = FMath::Sqrt(Geometry::DistanceToSegmentSquared(Grid.Position(X, Y), A, B, &T));
					if (D > Reach)
					{
						continue;
					}
					const int32 Index = Grid.Index(X, Y);
					if (BestDist[Index] == TNumericLimits<float>::Max())
					{
						Touched.Add(Index);
					}
					if (D < BestDist[Index])
					{
						BestDist[Index] = float(D);
						Target[Index] = float(FMath::Lerp(Profile1D[I], Profile1D[I + 1], T));
						HalfWidth[Index] = float(FMath::Lerp(Widths[I], Widths[I + 1], T) * 0.5);
					}
				}
			}
		}

		for (const int32 Index : Touched)
		{
			const double D = BestDist[Index];
			const double HW = HalfWidth[Index];
			const double T = Target[Index];
			float& H = Heights[Index];
			if (bChannel)
			{
				// Bed at the centre rising to the water line at the edge, then the bank back up to the terrain.
				const double Carved = D <= HW
					? T - Profile.Depth * (1.0 - Raster::SmoothStep(HW * 0.4, HW, D))
					: FMath::Lerp(T, double(H), Raster::SmoothStep(HW, HW + Blend, D));
				H = float(FMath::Min(double(H), Carved));
			}
			else
			{
				const double W = D <= HW ? 1.0 : 1.0 - Raster::SmoothStep(HW, HW + Blend, D);
				H = float(FMath::Lerp(double(H), T, W));
			}
			BestDist[Index] = TNumericLimits<float>::Max();
		}
	}

	Ctx.SetOutput(TEXT("HeightField"), HeightNodes::MakeOutput(*In, Heights));
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Flatten Footprints

void UMapForgeNode_FlattenFootprints::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("HeightField"), EMapForgeDataType::HeightField);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, true);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, true);
	Pins.AddOutput(TEXT("HeightField"), EMapForgeDataType::HeightField);
}

EMapForgeNodeResult UMapForgeNode_FlattenFootprints::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeHeightFieldData> In = HeightNodes::GetHeight(Ctx);
	if (!In)
	{
		return EMapForgeNodeResult::Error;
	}
	const TSharedPtr<const FMapForgePOIsData> POIs = Ctx.GetInput<FMapForgePOIsData>(TEXT("POIs"));
	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	const double Blend = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, BlendRadius), BlendRadius), 0.0);
	const double PadRadius = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, PortalRadius), PortalRadius), 0.0);

	const FMapForgeGrid Grid = FMapForgeGrid::FromHeightField(In->HeightField);
	TArray<float> Heights;
	In->HeightField.CopyToArray(Heights);

	// Each pad: a circle (or footprint distance) with its own target height = mean height under the pad.
	auto Flatten = [&](const FVector2D& Center, double Radius, TFunctionRef<double(const FVector2D&)> Distance)
	{
		FIntPoint Min, Max;
		double Sum = 0.0;
		int32 Count = 0;
		if (Grid.CellRange(FBox2D(Center - FVector2D(Radius), Center + FVector2D(Radius)), Min, Max))
		{
			for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
			{
				for (int32 X = Min.X; X <= Max.X; ++X)
				{
					if (Distance(Grid.Position(X, Y)) <= 0.0)
					{
						Sum += Heights[Grid.Index(X, Y)];
						++Count;
					}
				}
			}
		}
		const double TargetH = Count > 0 ? Sum / Count : HeightNodes::SampleFlat(Grid, Heights, Center);
		const double Reach = Radius + Blend;
		if (!Grid.CellRange(FBox2D(Center - FVector2D(Reach), Center + FVector2D(Reach)), Min, Max))
		{
			return;
		}
		for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
		{
			for (int32 X = Min.X; X <= Max.X; ++X)
			{
				const double D = Distance(Grid.Position(X, Y));
				if (D > Blend)
				{
					continue;
				}
				const double W = D <= 0.0 ? 1.0 : 1.0 - Raster::SmoothStep(0.0, Blend, D);
				float& H = Heights[Grid.Index(X, Y)];
				H = float(FMath::Lerp(double(H), TargetH, W));
			}
		}
	};

	if (POIs)
	{
		for (const FMapPOI& POI : POIs->POIs)
		{
			Flatten(NodeUtil::Pos2D(POI.Transform), NodeUtil::FootprintRadius(POI.Footprint), [&POI](const FVector2D& P) { return NodeUtil::DistanceToFootprint(POI, P); });
		}
	}
	if (Portals)
	{
		for (const FMapPortal& Portal : Portals->Portals)
		{
			const FVector2D C = NodeUtil::Pos2D(Portal.Transform);
			Flatten(C, PadRadius, [C, PadRadius](const FVector2D& P) { return FMath::Max(FVector2D::Distance(C, P) - PadRadius, 0.0); });
		}
	}

	Ctx.SetOutput(TEXT("HeightField"), HeightNodes::MakeOutput(*In, Heights));
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Edge Rim

void UMapForgeNode_EdgeRim::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("HeightField"), EMapForgeDataType::HeightField);
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddOutput(TEXT("HeightField"), EMapForgeDataType::HeightField);
}

EMapForgeNodeResult UMapForgeNode_EdgeRim::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeHeightFieldData> In = HeightNodes::GetHeight(Ctx);
	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!In || !Domain)
	{
		Ctx.Error(TEXT("Missing HeightField or Domain."));
		return EMapForgeNodeResult::Error;
	}

	const double Rim = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, RimHeight), RimHeight);
	const double RimW = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, RimWidth), RimWidth), 1.0);
	const double Inner = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, InnerFalloff), InnerFalloff);
	const double NoiseAmt = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, NoiseAmount), NoiseAmount);
	const double Frequency = 1.0 / FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, NoiseWavelength), NoiseWavelength), 100.0);

	const FMapForgeGrid Grid = FMapForgeGrid::FromHeightField(In->HeightField);
	TArray<float> Heights;
	In->HeightField.CopyToArray(Heights);

	TArray<uint8> Inside;
	Inside.SetNumZeroed(Grid.Num());
	Raster::FillPolygon(Grid, Domain->Boundary.Num() >= 3 ? Domain->Boundary : Geometry::MakeBoxPolygon(Domain->Bounds), Inside);
	TArray<uint8> Outside;
	Outside.SetNumUninitialized(Grid.Num());
	for (int32 I = 0; I < Grid.Num(); ++I) { Outside[I] = Inside[I] ? 0 : 1; }
	const TArray<float> DistOutside = Raster::DistanceTransform(Grid, Inside);  // For outside samples: distance to the playable area.
	const TArray<float> DistInside = Raster::DistanceTransform(Grid, Outside);  // For inside samples: distance to the rim.

	const uint32 NoiseSeed = Ctx.GetRandom().GetUnsignedInt();
	const Noise::FFbmSettings Fbm{ 3, 2.0, 0.5, false };
	ParallelFor(Grid.SizeY, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid.SizeX; ++X)
		{
			const int32 I = Grid.Index(X, Y);
			const double Signed = Inside[I] ? -double(DistInside[I]) : double(DistOutside[I]);
			const double W = Raster::SmoothStep(-Inner, RimW, Signed);
			if (W <= 0.0)
			{
				continue;
			}
			const FVector2D P = Grid.Position(X, Y);
			const double N = Noise::Fbm2D(P.X * Frequency, P.Y * Frequency, NoiseSeed, Fbm);
			Heights[I] += float(Rim * W * (1.0 + NoiseAmt * N));
		}
	});

	Ctx.SetOutput(TEXT("HeightField"), HeightNodes::MakeOutput(*In, Heights));
	return EMapForgeNodeResult::Success;
}
