#include "Graph/MapForgeInspect.h"

#include "Graph/MapForgeDataTypes.h"
#include "Util/MapForgeNodeUtil.h"

namespace UE::MapForge::Inspect::Private
{
	/** Max raster samples per axis drawn for heightfields and masks. */
	constexpr int32 MaxRasterSamples = 64;
	constexpr int32 NumRasterBands = 8;

	FLinearColor Ramp(float T)
	{
		static const FLinearColor Stops[] = {
			FLinearColor(0.1f, 0.1f, 0.5f),
			FLinearColor(0.1f, 0.6f, 0.6f),
			FLinearColor(0.4f, 0.85f, 0.2f),
			FLinearColor(1.f, 0.85f, 0.1f),
			FLinearColor(0.9f, 0.15f, 0.1f)
		};
		const float Scaled = FMath::Clamp(T, 0.f, 1.f) * 4.f;
		const int32 Index = FMath::Min(FMath::FloorToInt32(Scaled), 3);
		return FMath::Lerp(Stops[Index], Stops[Index + 1], Scaled - float(Index));
	}

	FLinearColor TagColor(const FGameplayTag& Tag)
	{
		const uint32 Hash = GetTypeHash(Tag.GetTagName().ToString());
		return FLinearColor::MakeFromHSV8(uint8(Hash & 0xff), 200, 255);
	}

	TArray<FVector2D> Circle(const FVector2D& Center, double Radius, int32 Segments = 24)
	{
		TArray<FVector2D> Out;
		Out.Reserve(Segments);
		for (int32 I = 0; I < Segments; ++I)
		{
			const double A = UE_DOUBLE_TWO_PI * I / Segments;
			Out.Add(Center + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Radius);
		}
		return Out;
	}

	class FShapeSink
	{
	public:
		FShapeSink(const FGuid& InSource, TArray<FMapForgeDebugShape>& InOut) : Source(InSource), Out(InOut) {}

		void Add(EMapForgeDebugShapeType Type, TArray<FVector2D>&& Points, const FLinearColor& Color, float Size = 0.f)
		{
			if (Points.IsEmpty())
			{
				return;
			}
			FMapForgeDebugShape& Shape = Out.AddDefaulted_GetRef();
			Shape.Type = Type;
			Shape.Category = ShapeCategory;
			Shape.Points = MoveTemp(Points);
			Shape.Color = Color;
			Shape.Size = Size;
			Shape.SourceNode = Source;
		}

		void Cross(const FVector2D& P, double Size, const FLinearColor& Color)
		{
			Add(EMapForgeDebugShapeType::Polyline, { P - FVector2D(Size, 0.0), P + FVector2D(Size, 0.0) }, Color);
			Add(EMapForgeDebugShapeType::Polyline, { P - FVector2D(0.0, Size), P + FVector2D(0.0, Size) }, Color);
		}

		/** Raster as coloured points, bucketed into bands (one shape per band). */
		template <typename SampleFn>
		void Raster(int32 SizeX, int32 SizeY, SampleFn&& Sample, float Min, float Max)
		{
			if (SizeX <= 0 || SizeY <= 0)
			{
				return;
			}
			const int32 Stride = FMath::Max(1, FMath::DivideAndRoundUp(FMath::Max(SizeX, SizeY), MaxRasterSamples));
			const float InvRange = Max > Min ? 1.f / (Max - Min) : 0.f;
			TArray<FVector2D> Bands[NumRasterBands];
			for (int32 Y = 0; Y < SizeY; Y += Stride)
			{
				for (int32 X = 0; X < SizeX; X += Stride)
				{
					FVector2D Position;
					const float Value = Sample(X, Y, Position);
					const int32 Band = FMath::Clamp(FMath::FloorToInt32((Value - Min) * InvRange * NumRasterBands), 0, NumRasterBands - 1);
					Bands[Band].Add(Position);
				}
			}
			for (int32 Band = 0; Band < NumRasterBands; ++Band)
			{
				Add(EMapForgeDebugShapeType::Points, MoveTemp(Bands[Band]), Ramp((Band + 0.5f) / NumRasterBands), 6.f);
			}
		}

		void Regions(TConstArrayView<FMapRegion> Regions)
		{
			for (const FMapRegion& Region : Regions)
			{
				const FLinearColor Color = Region.Tags.IsEmpty() ? FLinearColor(0.8f, 0.8f, 0.8f) : TagColor(Region.Tags.First());
				Add(EMapForgeDebugShapeType::Polygon, TArray<FVector2D>(Region.Polygon), Color);
			}
		}

		void Paths(TConstArrayView<FMapPath> Paths)
		{
			for (const FMapPath& Path : Paths)
			{
				TArray<FVector2D> Points;
				Points.Reserve(Path.Points.Num());
				for (const FMapPathPoint& P : Path.Points) { Points.Add(P.Pos); }
				Add(Path.bClosed ? EMapForgeDebugShapeType::Polygon : EMapForgeDebugShapeType::Polyline, MoveTemp(Points), TagColor(Path.Type));
			}
		}

		void POIs(TConstArrayView<FMapPOI> POIs)
		{
			for (const FMapPOI& POI : POIs)
			{
				const FVector2D P = NodeUtil::Pos2D(POI.Transform);
				const FLinearColor Color = TagColor(POI.Type);
				Add(EMapForgeDebugShapeType::Polygon, Circle(P, FMath::Max(POI.Footprint.Radius, 100.f)), Color);
				Cross(P, 300.0, Color);
			}
		}

		void Portals(TConstArrayView<FMapPortal> Portals)
		{
			const FLinearColor Color(0.2f, 1.f, 0.9f);
			for (const FMapPortal& Portal : Portals)
			{
				const FVector2D P = NodeUtil::Pos2D(Portal.Transform);
				Add(EMapForgeDebugShapeType::Polygon, Circle(P, 900.0), Color);
				Add(EMapForgeDebugShapeType::Polyline, { P, P + NodeUtil::Forward2D(Portal.Transform) * 2000.0 }, Color);
			}
		}

		void Anchors(TConstArrayView<FMapAnchor> Anchors)
		{
			for (const FMapAnchor& Anchor : Anchors)
			{
				const FVector2D P = NodeUtil::Pos2D(Anchor.Transform);
				const FLinearColor Color = TagColor(Anchor.Tag);
				if (Anchor.Radius > 0.f)
				{
					Add(EMapForgeDebugShapeType::Polygon, Circle(P, Anchor.Radius), Color);
				}
				Cross(P, 150.0, Color);
			}
		}

		void HeightField(const FMapHeightField& HF)
		{
			if (!HF.IsValid())
			{
				return;
			}
			const FVector2f Range = HF.GetHeightRange();
			Raster(HF.NumVertsX, HF.NumVertsY, [&HF](int32 X, int32 Y, FVector2D& OutPosition)
			{
				OutPosition = HF.GetVertexPosition(X, Y);
				return HF.GetHeight(X, Y);
			}, Range.X, Range.Y);
		}

		void Mask(const FMapMask& Mask)
		{
			if (Mask.Values.Num() != Mask.SizeX * Mask.SizeY || Mask.Values.IsEmpty())
			{
				return;
			}
			float Min = TNumericLimits<float>::Max();
			float Max = TNumericLimits<float>::Lowest();
			for (const float V : Mask.Values)
			{
				Min = FMath::Min(Min, V);
				Max = FMath::Max(Max, V);
			}
			Raster(Mask.SizeX, Mask.SizeY, [&Mask](int32 X, int32 Y, FVector2D& OutPosition)
			{
				OutPosition = Mask.Origin + (FVector2D(X, Y) + FVector2D(0.5, 0.5)) * Mask.CellSize;
				return Mask.Values[Y * Mask.SizeX + X];
			}, Min, Max);
		}

	private:
		FGuid Source;
		TArray<FMapForgeDebugShape>& Out;
	};

	FString Plural(int32 Count, const TCHAR* Singular, const TCHAR* PluralWord)
	{
		return FString::Printf(TEXT("%d %s"), Count, Count == 1 ? Singular : PluralWord);
	}
}

FString UE::MapForge::Inspect::Describe(const FMapForgePinData& Data)
{
	using namespace UE::MapForge::Inspect::Private;

	switch (Data.GetType())
	{
	case EMapForgeDataType::Domain:
	{
		const FMapForgeDomainData& D = static_cast<const FMapForgeDomainData&>(Data);
		const FVector2D Size = D.Bounds.bIsValid ? D.Bounds.GetSize() : FVector2D::ZeroVector;
		return FString::Printf(TEXT("domain %.0fx%.0f m"), Size.X / 100.0, Size.Y / 100.0);
	}
	case EMapForgeDataType::Points:
		return Plural(static_cast<const FMapForgePointsData&>(Data).Points.Num(), TEXT("point"), TEXT("points"));
	case EMapForgeDataType::Regions:
		return Plural(static_cast<const FMapForgeRegionsData&>(Data).Regions.Num(), TEXT("region"), TEXT("regions"));
	case EMapForgeDataType::Graph:
	{
		const FMapForgeGraphData& G = static_cast<const FMapForgeGraphData&>(Data);
		return FString::Printf(TEXT("graph %d nodes / %d edges"), G.Nodes.Num(), G.Edges.Num());
	}
	case EMapForgeDataType::Paths:
		return Plural(static_cast<const FMapForgePathsData&>(Data).Paths.Num(), TEXT("path"), TEXT("paths"));
	case EMapForgeDataType::HeightField:
	{
		const FMapHeightField& HF = static_cast<const FMapForgeHeightFieldData&>(Data).HeightField;
		return FString::Printf(TEXT("heightfield %dx%d"), HF.NumVertsX, HF.NumVertsY);
	}
	case EMapForgeDataType::Mask:
	{
		const FMapMask& M = static_cast<const FMapForgeMaskData&>(Data).Mask;
		return FString::Printf(TEXT("mask '%s' %dx%d"), *M.Name.ToString(), M.SizeX, M.SizeY);
	}
	case EMapForgeDataType::POIs:
		return Plural(static_cast<const FMapForgePOIsData&>(Data).POIs.Num(), TEXT("POI"), TEXT("POIs"));
	case EMapForgeDataType::Portals:
		return Plural(static_cast<const FMapForgePortalsData&>(Data).Portals.Num(), TEXT("portal"), TEXT("portals"));
	case EMapForgeDataType::Anchors:
		return Plural(static_cast<const FMapForgeAnchorsData&>(Data).Anchors.Num(), TEXT("anchor"), TEXT("anchors"));
	case EMapForgeDataType::RoomGraph:
		return TEXT("room graph");
	case EMapForgeDataType::Layout:
	{
		const FMapLayout& L = static_cast<const FMapForgeLayoutData&>(Data).Layout;
		return FString::Printf(TEXT("layout: %d regions, %d paths, %d POIs, %d portals, %d anchors"),
			L.Regions.Num(), L.Paths.Num(), L.POIs.Num(), L.Portals.Num(), L.Anchors.Num());
	}
	default:
		return UE::MapForge::DataTypeToString(Data.GetType());
	}
}

void UE::MapForge::Inspect::MakeShapes(const FMapForgePinData& Data, const FGuid& SourceNode, TArray<FMapForgeDebugShape>& OutShapes)
{
	using namespace UE::MapForge::Inspect::Private;

	FShapeSink Sink(SourceNode, OutShapes);
	switch (Data.GetType())
	{
	case EMapForgeDataType::Domain:
	{
		const FMapForgeDomainData& D = static_cast<const FMapForgeDomainData&>(Data);
		if (D.Bounds.bIsValid)
		{
			const FBox2D& B = D.Bounds;
			Sink.Add(EMapForgeDebugShapeType::Polygon, { B.Min, FVector2D(B.Max.X, B.Min.Y), B.Max, FVector2D(B.Min.X, B.Max.Y) }, FLinearColor(1.f, 0.2f, 0.1f));
		}
		Sink.Add(EMapForgeDebugShapeType::Polygon, TArray<FVector2D>(D.Boundary), FLinearColor(1.f, 0.85f, 0.1f));
		break;
	}
	case EMapForgeDataType::Points:
	{
		TArray<FVector2D> Points;
		for (const FMapForgePoint& P : static_cast<const FMapForgePointsData&>(Data).Points) { Points.Add(P.Position); }
		Sink.Add(EMapForgeDebugShapeType::Points, MoveTemp(Points), FLinearColor(1.f, 0.9f, 0.2f), 8.f);
		break;
	}
	case EMapForgeDataType::Regions:
		Sink.Regions(static_cast<const FMapForgeRegionsData&>(Data).Regions);
		break;
	case EMapForgeDataType::Graph:
	{
		const FMapForgeGraphData& G = static_cast<const FMapForgeGraphData&>(Data);
		for (const FMapForgeGraphData::FEdge& Edge : G.Edges)
		{
			const FMapForgeGraphData::FNode* A = G.FindNode(Edge.From);
			const FMapForgeGraphData::FNode* B = G.FindNode(Edge.To);
			if (A && B)
			{
				Sink.Add(EMapForgeDebugShapeType::Polyline, { A->Position, B->Position }, TagColor(Edge.Type));
			}
		}
		TArray<FVector2D> Points;
		for (const FMapForgeGraphData::FNode& Node : G.Nodes) { Points.Add(Node.Position); }
		Sink.Add(EMapForgeDebugShapeType::Points, MoveTemp(Points), FLinearColor::White, 12.f);
		break;
	}
	case EMapForgeDataType::Paths:
		Sink.Paths(static_cast<const FMapForgePathsData&>(Data).Paths);
		break;
	case EMapForgeDataType::HeightField:
		Sink.HeightField(static_cast<const FMapForgeHeightFieldData&>(Data).HeightField);
		break;
	case EMapForgeDataType::Mask:
		Sink.Mask(static_cast<const FMapForgeMaskData&>(Data).Mask);
		break;
	case EMapForgeDataType::POIs:
		Sink.POIs(static_cast<const FMapForgePOIsData&>(Data).POIs);
		break;
	case EMapForgeDataType::Portals:
		Sink.Portals(static_cast<const FMapForgePortalsData&>(Data).Portals);
		break;
	case EMapForgeDataType::Anchors:
		Sink.Anchors(static_cast<const FMapForgeAnchorsData&>(Data).Anchors);
		break;
	case EMapForgeDataType::Layout:
	{
		const FMapLayout& L = static_cast<const FMapForgeLayoutData&>(Data).Layout;
		Sink.Regions(L.Regions);
		Sink.Paths(L.Paths);
		Sink.POIs(L.POIs);
		Sink.Portals(L.Portals);
		Sink.Anchors(L.Anchors);
		break;
	}
	default:
		break;
	}
}

void UE::MapForge::Inspect::ForEachElementId(const FMapForgePinData& Data, TFunctionRef<void(const FMapForgeId&)> Visit)
{
	auto VisitLayout = [&Visit](const FMapLayout& L)
	{
		for (const FMapRegion& E : L.Regions) { Visit(E.Id); }
		for (const FMapPath& E : L.Paths) { Visit(E.Id); }
		for (const FMapPOI& E : L.POIs) { Visit(E.Id); }
		for (const FMapPortal& E : L.Portals) { Visit(E.Id); }
		for (const FMapAnchor& E : L.Anchors) { Visit(E.Id); }
		for (const FMapRoomPlacement& E : L.Rooms.Rooms) { Visit(E.Id); }
	};
	switch (Data.GetType())
	{
	case EMapForgeDataType::Regions:
		for (const FMapRegion& E : static_cast<const FMapForgeRegionsData&>(Data).Regions) { Visit(E.Id); }
		break;
	case EMapForgeDataType::Paths:
		for (const FMapPath& E : static_cast<const FMapForgePathsData&>(Data).Paths) { Visit(E.Id); }
		break;
	case EMapForgeDataType::POIs:
		for (const FMapPOI& E : static_cast<const FMapForgePOIsData&>(Data).POIs) { Visit(E.Id); }
		break;
	case EMapForgeDataType::Portals:
		for (const FMapPortal& E : static_cast<const FMapForgePortalsData&>(Data).Portals) { Visit(E.Id); }
		break;
	case EMapForgeDataType::Anchors:
		for (const FMapAnchor& E : static_cast<const FMapForgeAnchorsData&>(Data).Anchors) { Visit(E.Id); }
		break;
	case EMapForgeDataType::RoomGraph:
		for (const FMapRoomPlacement& E : static_cast<const FMapForgeRoomGraphData&>(Data).RoomGraph.Rooms) { Visit(E.Id); }
		break;
	case EMapForgeDataType::Layout:
		VisitLayout(static_cast<const FMapForgeLayoutData&>(Data).Layout);
		break;
	default:
		break;
	}
}
