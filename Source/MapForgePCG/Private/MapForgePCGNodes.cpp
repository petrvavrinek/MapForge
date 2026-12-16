#include "MapForgePCGNodes.h"

#include "Components/SplineComponent.h"
#include "Data/PCGBasePointData.h"
#include "Data/PCGSplineData.h"
#include "Helpers/PCGHelpers.h"
#include "MapForgePCGSource.h"
#include "Metadata/PCGMetadata.h"
#include "PCGContext.h"
#include "PCGPin.h"
#include "Graph/MapForgeDataTypes.h"
#include "Util/MapForgeGeometry.h"

#define LOCTEXT_NAMESPACE "MapForgePCGNodes"

namespace UE::MapForge::PCG::Private
{
	/** Special filter channel: relative distance from the POI centre on clearing components. */
	const FName FootprintDistanceChannel(TEXT("FootprintDistance"));

	TSharedPtr<const FMapForgePCGSource> FindContextSource(FPCGContext* Context)
	{
		TSharedPtr<const FMapForgePCGSource> Source = FindSource(Context->ExecutionSource.GetObject());
		if (!Source || !Source->Layout)
		{
			PCGE_LOG_C(Warning, GraphAndLog, Context, LOCTEXT("NoSource", "MapForge nodes only run on PCG components created by a MapForge map instance (PCG Scatter realizer)."));
			return nullptr;
		}
		return Source;
	}

	uint32 HashCell(int32 X, int32 Y, int32 Seed, uint32 Channel)
	{
		uint32 H = uint32(Seed) ^ (uint32(X) * 0x8da6b343u) ^ (uint32(Y) * 0xd8163841u) ^ (Channel * 0xcb1ab31fu);
		H ^= H >> 16;
		H *= 0x7feb352du;
		H ^= H >> 15;
		H *= 0x846ca68bu;
		H ^= H >> 16;
		return H;
	}

	float Hash01(int32 X, int32 Y, int32 Seed, uint32 Channel)
	{
		return float(HashCell(X, Y, Seed, Channel) >> 8) * (1.f / 16777216.f);
	}

	/** Grid origin shared by every chunk of a layout, so grids continue across chunk borders. */
	FVector2D GridOrigin(const FMapLayout& Layout)
	{
		return Layout.Header.Bounds.bIsValid ? Layout.Header.Bounds.Min : Layout.HeightField.Origin;
	}

	/** Cells [First, Last] whose centres (Origin + (I + 0.5) * Step) lie in [Min, Max). */
	void CellRange(double Origin, double Step, double Min, double Max, int32& OutFirst, int32& OutLast)
	{
		OutFirst = FMath::CeilToInt32((Min - Origin) / Step - 0.5);
		OutLast = FMath::CeilToInt32((Max - Origin) / Step - 0.5) - 1;
	}

	/** Liang-Barsky clip of segment A-B against Rect. Returns false if nothing is inside. */
	bool ClipSegment(const FBox2D& Rect, FVector2D& A, FVector2D& B)
	{
		const FVector2D D = B - A;
		double T0 = 0.0, T1 = 1.0;
		const double P[4] = { -D.X, D.X, -D.Y, D.Y };
		const double Q[4] = { A.X - Rect.Min.X, Rect.Max.X - A.X, A.Y - Rect.Min.Y, Rect.Max.Y - A.Y };
		for (int32 I = 0; I < 4; ++I)
		{
			if (FMath::IsNearlyZero(P[I]))
			{
				if (Q[I] < 0.0)
				{
					return false;
				}
				continue;
			}
			const double T = Q[I] / P[I];
			if (P[I] < 0.0)
			{
				T0 = FMath::Max(T0, T);
			}
			else
			{
				T1 = FMath::Min(T1, T);
			}
			if (T0 > T1)
			{
				return false;
			}
		}
		const FVector2D Start = A + D * T0;
		B = A + D * T1;
		A = Start;
		return true;
	}

	/** A linear spline through layout-local points (Z = ground height), placed by the instance transform. */
	UPCGSplineData* MakeSpline(FPCGContext* Context, const FMapForgePCGSource& Source, TConstArrayView<FVector2D> Points, TConstArrayView<float> Widths, bool bClosed)
	{
		TArray<FSplinePoint> SplinePoints;
		SplinePoints.Reserve(Points.Num());
		for (int32 I = 0; I < Points.Num(); ++I)
		{
			const FVector Position(Points[I].X, Points[I].Y, Source.Layout->HeightField.SampleHeight(Points[I]));
			const float Width = Widths.IsValidIndex(I) ? Widths[I] : 100.f;
			SplinePoints.Emplace(float(I), Position, ESplinePointType::Linear, FRotator::ZeroRotator, FVector(1.0, FMath::Max(Width, 1.f) / 100.0, 1.0));
		}
		UPCGSplineData* Spline = FPCGContext::NewObject_AnyThread<UPCGSplineData>(Context);
		Spline->Initialize(SplinePoints, bClosed, Source.InstanceTransform);
		return Spline;
	}
}

// --- Get MapForge Mask -------------------------------------------------------------------------------------------------

#if WITH_EDITOR
FText UMapForgePCGGetMaskSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("GetMaskTitle", "Get MapForge Mask");
}

FText UMapForgePCGGetMaskSettings::GetNodeTooltipText() const
{
	return LOCTEXT("GetMaskTooltip", "Jittered point grid over this chunk / clearing. Density = the layout mask; more masks as attributes.");
}
#endif

FPCGElementPtr UMapForgePCGGetMaskSettings::CreateElement() const
{
	return MakeShared<FMapForgePCGGetMaskElement>();
}

bool FMapForgePCGGetMaskElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace UE::MapForge::PCG::Private;
	TRACE_CPUPROFILER_EVENT_SCOPE(FMapForgePCGGetMaskElement::Execute);

	const UMapForgePCGGetMaskSettings* Settings = Context->GetInputSettings<UMapForgePCGGetMaskSettings>();
	check(Settings);
	const TSharedPtr<const FMapForgePCGSource> Source = FindContextSource(Context);
	if (!Source)
	{
		return true;
	}
	const FMapLayout& Layout = *Source->Layout;

	const FMapMask* DensityMask = nullptr;
	if (!Settings->MaskName.IsNone())
	{
		DensityMask = Layout.FindMask(Settings->MaskName);
		if (!DensityMask)
		{
			PCGE_LOG(Warning, GraphAndLog, FText::Format(LOCTEXT("NoMask", "The layout has no mask '{0}'."), FText::FromName(Settings->MaskName)));
			return true;
		}
	}
	TArray<const FMapMask*> AttributeMasks;
	for (const FName Name : Settings->AttributeMasks)
	{
		AttributeMasks.Add(Name.IsNone() ? nullptr : Layout.FindMask(Name));
	}
	struct FFilter
	{
		const FMapMask* Mask = nullptr;
		bool bFootprint = false;
		float Min = 0.f;
		float Max = 1.f;
	};
	TArray<FFilter> Filters;
	for (const FMapForgePCGMaskFilter& F : Settings->Filters)
	{
		FFilter& Filter = Filters.AddDefaulted_GetRef();
		Filter.bFootprint = F.Channel == FootprintDistanceChannel;
		Filter.Mask = Filter.bFootprint ? nullptr : Layout.FindMask(F.Channel);
		Filter.Min = F.Min;
		Filter.Max = F.Max;
		if (!Filter.bFootprint && !Filter.Mask)
		{
			PCGE_LOG(Warning, GraphAndLog, FText::Format(LOCTEXT("NoFilterMask", "Filter channel '{0}' is neither a layout mask nor FootprintDistance; it removes every point."), FText::FromName(F.Channel)));
		}
	}
	const TArray<FVector2D>& Boundary = Layout.Header.Boundary;
	const bool bClipToBoundary = Settings->bOnlyPlayableArea && Boundary.Num() >= 3;
	// Caves: rock (WallSDF > 0) is not playable either.
	const FMapMask* WallSdf = Settings->bOnlyPlayableArea ? Layout.FindMask(UE::MapForge::WallSDFMaskName) : nullptr;

	// Candidates in row-major cell order: deterministic.
	const double Step = FMath::Max(double(Settings->PointSpacing), 25.0);
	const FVector2D Origin = GridOrigin(Layout);
	const int32 LayoutSeed = Layout.Header.Seed;
	int32 X0, X1, Y0, Y1;
	CellRange(Origin.X, Step, Source->Bounds.Min.X, Source->Bounds.Max.X, X0, X1);
	CellRange(Origin.Y, Step, Source->Bounds.Min.Y, Source->Bounds.Max.Y, Y0, Y1);

	TArray<FVector2D> Positions;
	TArray<float> Densities;
	TArray<int32> Seeds;
	TArray<float> AttributeValues; // Positions.Num() * AttributeMasks.Num()
	for (int32 IY = Y0; IY <= Y1; ++IY)
	{
		for (int32 IX = X0; IX <= X1; ++IX)
		{
			const FVector2D Cell = Origin + FVector2D(IX + 0.5, IY + 0.5) * Step;
			const FVector2D P = Cell + FVector2D(Hash01(IX, IY, LayoutSeed, 1) - 0.5f, Hash01(IX, IY, LayoutSeed, 2) - 0.5f) * (Step * Settings->Jitter);
			/**
			 * The cell centre decides which chunk and region own a point (never twice, no gaps between components);
			 * on a clearing the jittered point itself must stay inside the footprint.
			 * Soft region borders: the region is looked up at a random offset (uniform in a disk), so a graph thins out across the border.
			 */
			FVector2D RegionProbe = Cell;
			if (Source->RegionBlend > 0.0 && !Source->RegionFilter.IsEmpty())
			{
				const double Angle = Hash01(IX, IY, LayoutSeed, 5) * UE_DOUBLE_TWO_PI;
				const double Radius = FMath::Sqrt(double(Hash01(IX, IY, LayoutSeed, 6))) * Source->RegionBlend;
				RegionProbe += FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
			}
			if (!Source->InRegionFilter(RegionProbe) || !Source->InFootprint(P))
			{
				continue;
			}
			const float Density = DensityMask ? FMath::Clamp(DensityMask->Sample(P), 0.f, 1.f) : 1.f;
			if (Density <= Settings->MinDensity)
			{
				continue;
			}
			bool bPass = true;
			for (const FFilter& Filter : Filters)
			{
				const float Value = Filter.bFootprint ? Source->FootprintDistance(P) : (Filter.Mask ? Filter.Mask->Sample(P) : TNumericLimits<float>::Lowest());
				if (Value < Filter.Min || Value > Filter.Max)
				{
					bPass = false;
					break;
				}
			}
			if (!bPass || (bClipToBoundary && !UE::MapForge::Geometry::IsPointInPolygon(Boundary, P)) || (WallSdf && WallSdf->Sample(P) > 0.f))
			{
				continue;
			}
			Positions.Add(P);
			Densities.Add(Density);
			Seeds.Add(PCGHelpers::ComputeSeed(IX, IY, LayoutSeed));
			for (const FMapMask* Mask : AttributeMasks)
			{
				AttributeValues.Add(Mask ? Mask->Sample(P) : 0.f);
			}
		}
	}

	UPCGBasePointData* Points = FPCGContext::NewPointData_AnyThread(Context);
	const int32 Num = Positions.Num();
	Points->SetNumPoints(Num);
	Points->AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::Density | EPCGPointNativeProperties::Seed | EPCGPointNativeProperties::MetadataEntry);
	Points->SetExtents(Settings->PointExtents);

	UPCGMetadata* Metadata = Points->MutableMetadata();
	TArray<FPCGMetadataAttribute<float>*> Attributes;
	for (const FName Name : Settings->AttributeMasks)
	{
		Attributes.Add(Name.IsNone() ? nullptr : Metadata->FindOrCreateAttribute<float>(Name, 0.f, /*bAllowsInterpolation*/ true, /*bOverrideParent*/ true));
	}

	const FQuat Rotation = Source->InstanceTransform.GetRotation();
	TPCGValueRange<FTransform> Transforms = Points->GetTransformValueRange(/*bAllocate*/ false);
	TPCGValueRange<float> DensityRange = Points->GetDensityValueRange(/*bAllocate*/ false);
	TPCGValueRange<int32> SeedRange = Points->GetSeedValueRange(/*bAllocate*/ false);
	TPCGValueRange<int64> Entries = Points->GetMetadataEntryValueRange(/*bAllocate*/ false);
	const int32 NumAttributes = Attributes.Num();
	for (int32 I = 0; I < Num; ++I)
	{
		Transforms[I] = FTransform(Rotation, Source->ToWorld(Positions[I]));
		DensityRange[I] = Densities[I];
		SeedRange[I] = Seeds[I];
		Entries[I] = NumAttributes > 0 ? Metadata->AddEntry() : PCGInvalidEntryKey;
		for (int32 A = 0; A < NumAttributes; ++A)
		{
			if (Attributes[A])
			{
				Attributes[A]->SetValue(Entries[I], AttributeValues[I * NumAttributes + A]);
			}
		}
	}

	Context->OutputData.TaggedData.Emplace_GetRef().Data = Points;
	return true;
}

// --- Get MapForge Exclusion --------------------------------------------------------------------------------------------

#if WITH_EDITOR
FText UMapForgePCGGetExclusionSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("GetExclusionTitle", "Get MapForge Exclusion");
}

FText UMapForgePCGGetExclusionSettings::GetNodeTooltipText() const
{
	return LOCTEXT("GetExclusionTooltip", "Boxes over the excluded cells (paths, POIs, portals) of this chunk. Use as Differences.");
}
#endif

FPCGElementPtr UMapForgePCGGetExclusionSettings::CreateElement() const
{
	return MakeShared<FMapForgePCGGetExclusionElement>();
}

bool FMapForgePCGGetExclusionElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace UE::MapForge::PCG::Private;
	TRACE_CPUPROFILER_EVENT_SCOPE(FMapForgePCGGetExclusionElement::Execute);

	const UMapForgePCGGetExclusionSettings* Settings = Context->GetInputSettings<UMapForgePCGGetExclusionSettings>();
	check(Settings);
	const TSharedPtr<const FMapForgePCGSource> Source = FindContextSource(Context);
	if (!Source)
	{
		return true;
	}
	const FMapLayout& Layout = *Source->Layout;
	const FMapMask* Mask = Layout.FindMask(Settings->MaskName);
	if (!Mask)
	{
		PCGE_LOG(Warning, GraphAndLog, FText::Format(LOCTEXT("NoExclusionMask", "The layout has no mask '{0}'."), FText::FromName(Settings->MaskName)));
		return true;
	}

	const double Cell = Settings->CellSize > 0.f ? double(Settings->CellSize) : FMath::Max(double(Mask->CellSize), 25.0);
	// Points jittered across the chunk border must also see the exclusion there.
	const FBox2D Area = Source->Bounds.ExpandBy(FMath::Max(double(Settings->Margin), Cell));
	const FVector2D Origin = GridOrigin(Layout);
	int32 X0, X1, Y0, Y1;
	CellRange(Origin.X, Cell, Area.Min.X, Area.Max.X, X0, X1);
	CellRange(Origin.Y, Cell, Area.Min.Y, Area.Max.Y, Y0, Y1);

	TArray<FVector2D> Centers;
	for (int32 IY = Y0; IY <= Y1; ++IY)
	{
		for (int32 IX = X0; IX <= X1; ++IX)
		{
			const FVector2D P = Origin + FVector2D(IX + 0.5, IY + 0.5) * Cell;
			if (Mask->Sample(P) >= Settings->Threshold)
			{
				Centers.Add(P);
			}
		}
	}

	UPCGBasePointData* Points = FPCGContext::NewPointData_AnyThread(Context);
	Points->SetNumPoints(Centers.Num());
	Points->AllocateProperties(EPCGPointNativeProperties::Transform | EPCGPointNativeProperties::Seed);
	Points->SetExtents(FVector(Cell * 0.5, Cell * 0.5, Settings->BoxHeight * 0.5));
	Points->SetSteepness(1.f);
	Points->SetDensity(1.f);
	const FQuat Rotation = Source->InstanceTransform.GetRotation();
	TPCGValueRange<FTransform> Transforms = Points->GetTransformValueRange(/*bAllocate*/ false);
	TPCGValueRange<int32> SeedRange = Points->GetSeedValueRange(/*bAllocate*/ false);
	for (int32 I = 0; I < Centers.Num(); ++I)
	{
		Transforms[I] = FTransform(Rotation, Source->ToWorld(Centers[I]));
		SeedRange[I] = PCGHelpers::ComputeSeedFromPosition(FVector(Centers[I], 0.0));
	}
	Context->OutputData.TaggedData.Emplace_GetRef().Data = Points;
	return true;
}

// --- Get MapForge Paths ------------------------------------------------------------------------------------------------

#if WITH_EDITOR
FText UMapForgePCGGetPathsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("GetPathsTitle", "Get MapForge Paths");
}

FText UMapForgePCGGetPathsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("GetPathsTooltip", "The layout's roads, trails and rivers as splines cut to this chunk, tagged with their type.");
}
#endif

TArray<FPCGPinProperties> UMapForgePCGGetPathsSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Spline);
	return Pins;
}

FPCGElementPtr UMapForgePCGGetPathsSettings::CreateElement() const
{
	return MakeShared<FMapForgePCGGetPathsElement>();
}

bool FMapForgePCGGetPathsElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace UE::MapForge::PCG::Private;
	TRACE_CPUPROFILER_EVENT_SCOPE(FMapForgePCGGetPathsElement::Execute);

	const UMapForgePCGGetPathsSettings* Settings = Context->GetInputSettings<UMapForgePCGGetPathsSettings>();
	check(Settings);
	const TSharedPtr<const FMapForgePCGSource> Source = FindContextSource(Context);
	if (!Source)
	{
		return true;
	}
	const FBox2D Rect = Source->Bounds.ExpandBy(Settings->ClipMargin);

	for (const FMapPath& Path : Source->Layout->Paths)
	{
		if (Path.Points.Num() < 2 || (!Settings->PathTypes.IsEmpty() && !Path.Type.MatchesAny(Settings->PathTypes)))
		{
			continue;
		}
		// Cut the polyline into the pieces inside Rect.
		TArray<TArray<FVector2D>> Pieces;
		TArray<TArray<float>> PieceWidths;
		bool bWholePath = true;
		const int32 Num = Path.Points.Num();
		const int32 NumSegments = Path.bClosed ? Num : Num - 1;
		bool bOpenPiece = false;
		for (int32 S = 0; S < NumSegments; ++S)
		{
			const FMapPathPoint& PA = Path.Points[S];
			const FMapPathPoint& PB = Path.Points[(S + 1) % Num];
			FVector2D A = PA.Pos, B = PB.Pos;
			if (!ClipSegment(Rect, A, B))
			{
				bWholePath = false;
				bOpenPiece = false;
				continue;
			}
			const double Length = FMath::Max(FVector2D::Distance(PA.Pos, PB.Pos), UE_SMALL_NUMBER);
			const float WA = FMath::Lerp(PA.Width, PB.Width, float(FVector2D::Distance(PA.Pos, A) / Length));
			const float WB = FMath::Lerp(PA.Width, PB.Width, float(FVector2D::Distance(PA.Pos, B) / Length));
			const bool bStartClipped = !A.Equals(PA.Pos, 0.01);
			const bool bEndClipped = !B.Equals(PB.Pos, 0.01);
			bWholePath &= !bStartClipped && !bEndClipped;
			if (!bOpenPiece || bStartClipped)
			{
				Pieces.AddDefaulted();
				PieceWidths.AddDefaulted();
				Pieces.Last().Add(A);
				PieceWidths.Last().Add(WA);
			}
			Pieces.Last().Add(B);
			PieceWidths.Last().Add(WB);
			bOpenPiece = !bEndClipped;
		}

		for (int32 P = 0; P < Pieces.Num(); ++P)
		{
			TArray<FVector2D>& Points = Pieces[P];
			TArray<float>& Widths = PieceWidths[P];
			const bool bClosed = Path.bClosed && bWholePath && Pieces.Num() == 1;
			if (bClosed && Points.Num() > 1 && Points[0].Equals(Points.Last(), 0.01))
			{
				Points.Pop();
				Widths.Pop();
			}
			if (Points.Num() < 2)
			{
				continue;
			}
			FPCGTaggedData& Out = Context->OutputData.TaggedData.Emplace_GetRef();
			Out.Data = MakeSpline(Context, *Source, Points, Widths, bClosed);
			Out.Tags.Add(Path.Type.ToString());
		}
	}
	return true;
}

// --- Get MapForge Regions ----------------------------------------------------------------------------------------------

#if WITH_EDITOR
FText UMapForgePCGGetRegionsSettings::GetDefaultNodeTitle() const
{
	return LOCTEXT("GetRegionsTitle", "Get MapForge Regions");
}

FText UMapForgePCGGetRegionsSettings::GetNodeTooltipText() const
{
	return LOCTEXT("GetRegionsTooltip", "This chunk's regions as closed splines cut to the chunk, tagged with the region tags.");
}
#endif

TArray<FPCGPinProperties> UMapForgePCGGetRegionsSettings::OutputPinProperties() const
{
	TArray<FPCGPinProperties> Pins;
	Pins.Emplace(PCGPinConstants::DefaultOutputLabel, EPCGDataType::Spline);
	return Pins;
}

FPCGElementPtr UMapForgePCGGetRegionsSettings::CreateElement() const
{
	return MakeShared<FMapForgePCGGetRegionsElement>();
}

bool FMapForgePCGGetRegionsElement::ExecuteInternal(FPCGContext* Context) const
{
	using namespace UE::MapForge::PCG::Private;
	using namespace UE::MapForge::Geometry;
	TRACE_CPUPROFILER_EVENT_SCOPE(FMapForgePCGGetRegionsElement::Execute);

	const UMapForgePCGGetRegionsSettings* Settings = Context->GetInputSettings<UMapForgePCGGetRegionsSettings>();
	check(Settings);
	const TSharedPtr<const FMapForgePCGSource> Source = FindContextSource(Context);
	if (!Source)
	{
		return true;
	}
	const FMapLayout& Layout = *Source->Layout;
	const FBox2D& Rect = Source->Bounds;

	TArray<int32> Candidates;
	if (Settings->bOnlyComponentRegions && !Source->RegionFilter.IsEmpty())
	{
		Candidates = Source->RegionFilter;
	}
	else
	{
		for (int32 R = 0; R < Layout.Regions.Num(); ++R)
		{
			Candidates.Add(R);
		}
	}

	for (const int32 R : Candidates)
	{
		const FMapRegion& Region = Layout.Regions[R];
		if (!Settings->RegionTags.IsEmpty() && !Region.Tags.HasAny(Settings->RegionTags))
		{
			continue;
		}
		if (!PolygonBounds(Region.Polygon).Intersect(Rect))
		{
			continue;
		}
		TArray<FVector2D> Clipped = Region.Polygon;
		ClipPolygonByHalfPlane(Clipped, Rect.Min, FVector2D(-1.0, 0.0));
		ClipPolygonByHalfPlane(Clipped, Rect.Min, FVector2D(0.0, -1.0));
		ClipPolygonByHalfPlane(Clipped, Rect.Max, FVector2D(1.0, 0.0));
		ClipPolygonByHalfPlane(Clipped, Rect.Max, FVector2D(0.0, 1.0));
		if (Clipped.Num() < 3 || FMath::Abs(SignedArea(Clipped)) < 1.0)
		{
			continue;
		}
		FPCGTaggedData& Out = Context->OutputData.TaggedData.Emplace_GetRef();
		Out.Data = MakeSpline(Context, *Source, Clipped, {}, /*bClosed*/ true);
		for (const FGameplayTag& Tag : Region.Tags)
		{
			Out.Tags.Add(Tag.ToString());
		}
	}
	return true;
}

#undef LOCTEXT_NAMESPACE
