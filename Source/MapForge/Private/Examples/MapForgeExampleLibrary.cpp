#include "Examples/MapForgeExampleLibrary.h"

#include "Graph/MapForgeGraph.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeModule.h"
#include "Nodes/MapForgeNode_Bounds.h"
#include "Nodes/MapForgeNode_LayoutOutput.h"
#include "Nodes/MapForgeNode_NoiseHeight.h"
#include "Nodes/MapForgeNode_PoissonPoints.h"
#include "Nodes/MapForgeNode_VoronoiRegions.h"
#include "Nodes/MapForgeNodes_Anchors.h"
#include "Nodes/MapForgeNodes_Cave.h"
#include "Nodes/MapForgeNodes_Height.h"
#include "Nodes/MapForgeNodes_Masks.h"
#include "Nodes/MapForgeNodes_Paths.h"
#include "Nodes/MapForgeNodes_Points.h"
#include "Nodes/MapForgeNodes_Regions.h"
#include "Nodes/MapForgeNodes_Rooms.h"
#include "Nodes/MapForgeNodes_Subgraph.h"
#include "Nodes/MapForgeNodes_Topology.h"
#include "Nodes/MapForgeNodes_Validation.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "MapForgeMapType.h"
#include "Realization/MapForgeRealizer_AnchorLights.h"
#include "Realization/MapForgeRealizer_CaveWalls.h"
#include "Realization/MapForgeRealizer_Cliffs.h"
#include "Realization/MapForgeRealizer_PathSurface.h"
#include "Realization/MapForgeRealizer_Prefabs.h"
#include "Realization/MapForgeRealizer_RoomKit.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "Realization/MapForgeRealizer_Water.h"
#include "Realization/MapForgeTheme.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Anchors/MapForgeAnchorHandler.h"
#include "Anchors/MapForgeDebugAnchorHandler.h"
#include "World/MapForgeLinkConditions.h"
#include "World/MapForgeWorldAsset.h"

namespace UE::MapForge::Examples
{
	class FGraphBuilder
	{
	public:
		explicit FGraphBuilder(UMapForgeGraph& InGraph) : Graph(InGraph) {}

		template <typename T>
		T* Add(const TCHAR* Name)
		{
			T* Node = Cast<T>(Graph.AddNode(T::StaticClass(), Name));
			bOk &= Node != nullptr;
			return Node;
		}

		void Link(const TCHAR* From, const TCHAR* FromPin, const TCHAR* To, const TCHAR* ToPin)
		{
			bOk &= Graph.AddLink(From, FromPin, To, ToPin);
		}

		void Bind(const TCHAR* Node, FName Property, const TCHAR* Parameter, double Default)
		{
			bOk &= Graph.BindParameter(Node, Property, Parameter, Default);
		}

		bool bOk = true;

	private:
		UMapForgeGraph& Graph;
	};

	FGameplayTagContainer Tags(std::initializer_list<FGameplayTag> List)
	{
		FGameplayTagContainer C;
		for (const FGameplayTag& T : List) { C.AddTag(T); }
		return C;
	}

	/**
	 * Editor layout of an example graph: nodes in horizontal bands (one per stage) and columns (data flow, left to right).
	 * Links between neighbours stay direct.
	 * Longer links run as reroute "buses": a vertical trunk right of the source, a lane above every band with consumers, and one tap per consumer column.
	 * Editor-only data: reroutes pass their input through, so generation is unchanged.
	 */
	class FBusLayout
	{
	public:
		static constexpr int32 ColumnWidth = 440;
		static constexpr int32 NodeWidth = 300;
		static constexpr int32 LaneStep = 26;
		static constexpr int32 RowGap = 50;
		static constexpr int32 BandGap = 140;
		static constexpr int32 HeaderHeight = 60;
		static constexpr int32 TapOffset = 24;

		FBusLayout(UMapForgeGraph& InGraph, FGraphBuilder& InBuilder, bool bInEnabled) : Graph(InGraph), Builder(InBuilder), bEnabled(bInEnabled) {}

		void Place(const TCHAR* Node, int32 Band, int32 Column, int32 Row = 0)
		{
			Cells.Add(Node, { Band, Column, Row });
		}

		void Link(const TCHAR* From, const TCHAR* FromPin, const TCHAR* To, const TCHAR* ToPin)
		{
			Links.Add({ From, FromPin, To, ToPin });
		}

		/** Creates the links and reroutes, positions everything and adds one comment per band. */
		void Finish(const TArray<FString>& BandTitles, const TArray<FLinearColor>& BandColors)
		{
			if (!bEnabled)
			{
				for (const FLink& Link : Links)
				{
					Builder.Link(*Link.From.ToString(), *Link.FromPin.ToString(), *Link.To.ToString(), *Link.ToPin.ToString());
				}
				return;
			}

			// Source pins in first-use order (deterministic), with their far consumers.
			struct FGroup { FName From, FromPin; TArray<int32> Far; };
			TArray<FGroup> Groups;
			// Where each link's consumer reads from: its source, or the bus tap of its column.
			TArray<TPair<FName, FName>> ReadFrom;
			for (int32 L = 0; L < Links.Num(); ++L)
			{
				const FLink& Link = Links[L];
				ReadFrom.Add({ Link.From, Link.FromPin });
				if (IsNear(Link))
				{
					continue;
				}
				FGroup* Group = Groups.FindByPredicate([&Link](const FGroup& G) { return G.From == Link.From && G.FromPin == Link.FromPin; });
				if (!Group)
				{
					Group = &Groups.AddDefaulted_GetRef();
					Group->From = Link.From;
					Group->FromPin = Link.FromPin;
				}
				Group->Far.Add(L);
			}

			// Lanes: per band, one per group that passes through it: its source band (if it leaves it) and its consumers' bands.
			const int32 NumBands = BandTitles.Num();
			TArray<TArray<int32>> BandLanes;
			BandLanes.SetNum(NumBands);
			for (int32 G = 0; G < Groups.Num(); ++G)
			{
				BandLanes[CellOf(Groups[G].From).Band].AddUnique(G);
				for (const int32 L : Groups[G].Far)
				{
					BandLanes[CellOf(Links[L].To).Band].AddUnique(G);
				}
			}

			// Band geometry, top to bottom.
			TArray<int32> LaneTop, BandTop, BandBottom;
			int32 Cursor = 0;
			for (int32 B = 0; B < NumBands; ++B)
			{
				LaneTop.Add(Cursor + HeaderHeight);
				BandTop.Add(LaneTop[B] + BandLanes[B].Num() * LaneStep + 40);
				int32 Tallest = 0;
				TMap<int32, int32> ColumnHeight;
				for (int32 Row = 0; Row < 8; ++Row)
				{
					for (const TPair<FName, FCell>& Cell : Cells)
					{
						if (Cell.Value.Band == B && Cell.Value.Row == Row)
						{
							int32& Height = ColumnHeight.FindOrAdd(Cell.Value.Column);
							Positions.Add(Cell.Key, FIntPoint(Cell.Value.Column * ColumnWidth, BandTop[B] + Height));
							Height += NodeHeight(Cell.Key) + RowGap;
							Tallest = FMath::Max(Tallest, Height);
						}
					}
				}
				BandBottom.Add(BandTop[B] + Tallest);
				Cursor = BandBottom[B] + BandGap;
			}
			for (const TPair<FName, FIntPoint>& Position : Positions)
			{
				Graph.FindNodeByName(Position.Key)->SetEditorPosition(Position.Value);
			}

			/**
			 * Buses.
			 * A group runs along its lane in the source band; for every other band it turns at the column of that band's first consumer and runs along that
			 * band's lane.
			 * Points sit in the gap left of a column, shifted by the lane index so that parallel turns stay apart.
			 */
			for (int32 G = 0; G < Groups.Num(); ++G)
			{
				const FGroup& Group = Groups[G];
				const EMapForgeDataType Type = OutputType(Group.From, Group.FromPin);
				const int32 SourceBand = CellOf(Group.From).Band;
				const FString Prefix = FString::Printf(TEXT("Bus_%s_%s"), *Group.From.ToString(), *Group.FromPin.ToString());
				auto LaneIndex = [&BandLanes, G](int32 Band) { return BandLanes[Band].IndexOfByKey(G); };
				auto LaneY = [&](int32 Band) { return LaneTop[Band] + LaneIndex(Band) * LaneStep; };
				auto PointX = [&](int32 Band, int32 Column) { return Column * ColumnWidth - TapOffset - 10 * LaneIndex(Band); };

				// Consumer columns per band.
				TMap<int32, TArray<int32>> BandColumns;
				for (const int32 L : Group.Far)
				{
					BandColumns.FindOrAdd(CellOf(Links[L].To).Band).AddUnique(CellOf(Links[L].To).Column);
				}
				for (TPair<int32, TArray<int32>>& Pair : BandColumns)
				{
					Pair.Value.Sort();
				}

				// Points on the source lane: its own consumers' columns and the turns to other bands.
				TMap<int32, FName> SourcePoints; // Column -> reroute.
				TArray<int32> SourceColumns;
				for (const TPair<int32, TArray<int32>>& Pair : BandColumns)
				{
					if (Pair.Key == SourceBand)
					{
						for (const int32 Column : Pair.Value) { SourceColumns.AddUnique(Column); }
					}
					else
					{
						SourceColumns.AddUnique(Pair.Value[0]);
					}
				}
				SourceColumns.Sort();
				FName Previous = Group.From, PreviousPin = Group.FromPin;
				const int32 SourceColumn = CellOf(Group.From).Column;
				if (SourceColumns[0] > SourceColumn + 1)
				{
					// Step onto the lane right next to the source, then run along it.
					const FName Start = AddReroute(FString::Printf(TEXT("%s_Start"), *Prefix), Type,
						FIntPoint(SourceColumn * ColumnWidth + NodeWidth + 30 + 10 * LaneIndex(SourceBand), LaneY(SourceBand)));
					LinkReroute(Previous, PreviousPin, Start);
					Previous = Start;
					PreviousPin = UMapForgeNode_Reroute::OutputPinName;
				}
				for (const int32 Column : SourceColumns)
				{
					const FName Point = AddReroute(FString::Printf(TEXT("%s_B%d_C%d"), *Prefix, SourceBand, Column), Type, FIntPoint(PointX(SourceBand, Column), LaneY(SourceBand)));
					LinkReroute(Previous, PreviousPin, Point);
					SourcePoints.Add(Column, Point);
					Previous = Point;
					PreviousPin = UMapForgeNode_Reroute::OutputPinName;
				}

				// Which reroute feeds each consumer column of each band.
				TMap<TPair<int32, int32>, FName> Taps;
				for (const TPair<int32, TArray<int32>>& Pair : BandColumns)
				{
					const int32 Band = Pair.Key;
					if (Band == SourceBand)
					{
						for (const int32 Column : Pair.Value) { Taps.Add({ Band, Column }, SourcePoints[Column]); }
						continue;
					}
					FName Tap = SourcePoints[Pair.Value[0]];
					for (const int32 Column : Pair.Value)
					{
						// The first point is straight above / below the turn on the source lane.
						const int32 X = Column == Pair.Value[0] ? PointX(SourceBand, Column) : PointX(Band, Column);
						const FName Next = AddReroute(FString::Printf(TEXT("%s_B%d_C%d"), *Prefix, Band, Column), Type, FIntPoint(X, LaneY(Band)));
						LinkReroute(Tap, UMapForgeNode_Reroute::OutputPinName, Next);
						Taps.Add({ Band, Column }, Next);
						Tap = Next;
					}
				}
				for (const int32 L : Group.Far)
				{
					const FCell& To = CellOf(Links[L].To);
					ReadFrom[L] = { Taps[{ To.Band, To.Column }], UMapForgeNode_Reroute::OutputPinName };
				}
			}

			// Comment boxes hug the band's nodes (and the taps just left of them); lanes may run past them.
			TArray<int32> MinX, MaxX;
			MinX.Init(MAX_int32, NumBands);
			MaxX.Init(MIN_int32, NumBands);
			for (const TPair<FName, FCell>& Cell : Cells)
			{
				MinX[Cell.Value.Band] = FMath::Min(MinX[Cell.Value.Band], Positions[Cell.Key].X);
				MaxX[Cell.Value.Band] = FMath::Max(MaxX[Cell.Value.Band], Positions[Cell.Key].X + NodeWidth);
			}

			// Consumer links in their original order: multi-input pins receive their data in link order.
			for (int32 L = 0; L < Links.Num(); ++L)
			{
				Builder.Link(*ReadFrom[L].Key.ToString(), *ReadFrom[L].Value.ToString(), *Links[L].To.ToString(), *Links[L].ToPin.ToString());
			}

			for (int32 B = 0; B < NumBands; ++B)
			{
				FMapForgeGraphComment& Comment = Graph.Comments.AddDefaulted_GetRef();
				Comment.Id = FGuid::NewGuid();
				Comment.Text = BandTitles[B];
				Comment.Color = BandColors.IsValidIndex(B) ? BandColors[B] : FLinearColor::White;
				Comment.FontSize = 24;
				Comment.Position = FIntPoint(MinX[B] - 150, LaneTop[B] - HeaderHeight + 10);
				Comment.Size = FIntPoint(MaxX[B] - MinX[B] + 190, BandBottom[B] - Comment.Position.Y + 30);
			}
		}

	private:
		struct FCell { int32 Band = 0; int32 Column = 0; int32 Row = 0; };
		struct FLink { FName From, FromPin, To, ToPin; };

		const FCell& CellOf(FName Node) const
		{
			const FCell* Cell = Cells.Find(Node);
			checkf(Cell, TEXT("Example graph node %s has no layout cell."), *Node.ToString());
			return *Cell;
		}

		/** Direct link: same or next column (or a node stacked below) in the same or the next band, or a late node feeding the output at the right edge. */
		bool IsNear(const FLink& Link) const
		{
			const FCell& From = CellOf(Link.From);
			const FCell& To = CellOf(Link.To);
			const int32 Columns = To.Column - From.Column;
			if (Graph.FindNodeByName(Link.To)->IsA<UMapForgeNode_LayoutOutput>() && From.Column >= 11)
			{
				return true;
			}
			return Columns >= 0 && Columns <= 2 && FMath::Abs(To.Band - From.Band) <= 1;
		}

		int32 NodeHeight(FName Node) const
		{
			FMapForgePinDeclarations Pins;
			Graph.FindNodeByName(Node)->DeclarePins(Pins);
			return 90 + 26 * FMath::Max(Pins.Inputs.Num(), Pins.Outputs.Num());
		}

		EMapForgeDataType OutputType(FName Node, FName Pin) const
		{
			FMapForgePinDeclarations Pins;
			Graph.FindNodeByName(Node)->DeclarePins(Pins);
			const FMapForgePinDesc* Desc = Pins.FindOutput(Pin);
			return Desc ? Desc->Type : EMapForgeDataType::None;
		}

		FName AddReroute(const FString& Name, EMapForgeDataType Type, const FIntPoint& Position)
		{
			if (UMapForgeNode_Reroute* Reroute = Builder.Add<UMapForgeNode_Reroute>(*Name))
			{
				Reroute->Type = Type;
				Reroute->SetEditorPosition(Position);
			}
			return FName(*Name);
		}

		void LinkReroute(FName From, FName FromPin, FName Reroute)
		{
			Builder.Link(*From.ToString(), *FromPin.ToString(), *Reroute.ToString(), *UMapForgeNode_Reroute::InputPinName.ToString());
		}

		UMapForgeGraph& Graph;
		FGraphBuilder& Builder;
		TMap<FName, FCell> Cells;
		TMap<FName, FIntPoint> Positions;
		TArray<FLink> Links;
		bool bEnabled = true;
	};
}

bool UMapForgeExampleLibrary::BuildForestExampleGraph(UMapForgeGraph* Graph, bool bEditorLayout)
{
	using namespace UE::MapForge::Examples;
	namespace Tag = MapForgeTags;

	if (!Graph)
	{
		return false;
	}
	Graph->Modify();
	Graph->Nodes.Reset();
	Graph->Links.Reset();
	Graph->Parameters.Reset();
	Graph->Comments.Reset();
	FGraphBuilder B(*Graph);
	FBusLayout Layout(*Graph, B, bEditorLayout);

	// --- Domain, regions, height -----------------------------------------------------------------------------------
	if (UMapForgeNode_Bounds* N = B.Add<UMapForgeNode_Bounds>(TEXT("Bounds")))
	{
		N->EdgeInset = 2500.f;
		N->EdgeNoiseAmplitude = 9000.f;
		N->EdgeNoiseFrequency = 3.5f;
	}
	B.Add<UMapForgeNode_PoissonPoints>(TEXT("Poisson"));
	B.Add<UMapForgeNode_VoronoiRegions>(TEXT("Voronoi"));
	if (UMapForgeNode_NoiseHeight* N = B.Add<UMapForgeNode_NoiseHeight>(TEXT("Height")))
	{
		N->Wavelength = 35000.f;
		N->WarpStrength = 4000.f;
	}
	if (UMapForgeNode_Plateaus* N = B.Add<UMapForgeNode_Plateaus>(TEXT("Plateaus")))
	{
		N->StepHeight = 450.f;
		N->RiserFraction = 0.12f;
		N->CoverageThreshold = 0.55f;
	}

	// --- Topology ----------------------------------------------------------------------------------------------------
	if (UMapForgeNode_PlacePortals* N = B.Add<UMapForgeNode_PlacePortals>(TEXT("Portals")))
	{
		N->MinSpacing = 30000.f;
		N->Slots[2].CountParameter = TEXT("SideExitCount");
	}
	if (UMapForgeNode_AssignRegionTags* N = B.Add<UMapForgeNode_AssignRegionTags>(TEXT("RegionTags")))
	{
		FMapForgeRegionTagRule& Start = N->Rules.AddDefaulted_GetRef();
		Start.Tag = Tag::Region_Clearing;
		Start.Mode = EMapForgeRegionTagMode::DistanceFromEntry;
		Start.MaxDistance = 6000.f;

		FMapForgeRegionTagRule& Swamp = N->Rules.AddDefaulted_GetRef();
		Swamp.Tag = Tag::Region_Swamp;
		Swamp.CountMin = 1;
		Swamp.CountMax = 2;
		Swamp.bNeverAdjacentToEntry = true;

		FMapForgeRegionTagRule& Dense = N->Rules.AddDefaulted_GetRef();
		Dense.Tag = Tag::Region_DenseForest;
		Dense.Mode = EMapForgeRegionTagMode::Noise;
		Dense.NoiseThreshold = 0.55f;
		Dense.NoiseWavelength = 30000.f;

		FMapForgeRegionTagRule& Clearings = N->Rules.AddDefaulted_GetRef();
		Clearings.Tag = Tag::Region_Clearing;
		Clearings.CountMin = 3;
		Clearings.CountMax = 5;
	}
	if (UMapForgeNode_MergeRegions* N = B.Add<UMapForgeNode_MergeRegions>(TEXT("Merge")))
	{
		N->TagsToMerge = Tags({ Tag::Region_DenseForest, Tag::Region_Swamp });
	}
	// Organic borders instead of straight Voronoi edges (after merging: only borders between different regions remain).
	B.Add<UMapForgeNode_WarpRegionBorders>(TEXT("Warp"));
	if (UMapForgeNode_PlacePOIs* N = B.Add<UMapForgeNode_PlacePOIs>(TEXT("POIs")))
	{
		FMapForgePOIRule& Camp = N->Rules.AddDefaulted_GetRef();
		Camp.Type = Tag::POI_Camp;
		Camp.CountMin = 2;
		Camp.CountMax = 3;
		Camp.FootprintRadius = 1500.f;
		Camp.EntryBandMin = 0.35f;
		Camp.MinSpacing = 8000.f;
		Camp.ExcludedRegionTags = Tags({ Tag::Region_Rim, Tag::Region_Swamp });
		FMapForgePOIAnchorSpec& CampAnchor = Camp.Anchors.AddDefaulted_GetRef();
		CampAnchor.Tag = Tag::Anchor_EnemyCamp;

		FMapForgePOIRule& Shrine = N->Rules.AddDefaulted_GetRef();
		Shrine.Type = Tag::POI_Shrine;
		Shrine.CountMin = 1;
		Shrine.CountMax = 2;
		Shrine.FootprintRadius = 900.f;
		Shrine.EntryBandMin = 0.1f;
		Shrine.EntryBandMax = 0.7f;
		Shrine.ExcludedRegionTags = Tags({ Tag::Region_Rim, Tag::Region_Swamp });

		FMapForgePOIRule& Ruins = N->Rules.AddDefaulted_GetRef();
		Ruins.Type = Tag::POI_Ruins;
		Ruins.CountMin = 1;
		Ruins.CountMax = 1;
		Ruins.FootprintRadius = 2200.f;
		Ruins.EntryBandMin = 0.6f;
		Ruins.MinSpacing = 8000.f;
		FMapForgePOIAnchorSpec& Arena = Ruins.Anchors.AddDefaulted_GetRef();
		Arena.Tag = Tag::Anchor_BossArena;
		Arena.Radius = 1600.f;
	}
	B.Add<UMapForgeNode_AssignAreaLevel>(TEXT("AreaLevel"));
	B.Add<UMapForgeNode_Connect>(TEXT("Connect"));

	// --- Paths -------------------------------------------------------------------------------------------------------
	if (UMapForgeNode_RoutePaths* N = B.Add<UMapForgeNode_RoutePaths>(TEXT("Route")))
	{
		FMapForgeMaskCost& Cliff = N->MaskCosts.AddDefaulted_GetRef();
		Cliff.MaskName = TEXT("Cliff");
		Cliff.Weight = 20.f;
		Cliff.BlockAbove = 0.5f;
		FMapForgeRegionCost& Swamp = N->RegionCosts.AddDefaulted_GetRef();
		Swamp.Tag = Tag::Region_Swamp;
		Swamp.Cost = 8.f;
		FMapForgeRegionCost& Dense = N->RegionCosts.AddDefaulted_GetRef();
		Dense.Tag = Tag::Region_DenseForest;
		Dense.Cost = 2.f;
	}
	B.Add<UMapForgeNode_SimplifyPaths>(TEXT("Simplify"));
	B.Add<UMapForgeNode_SmoothPaths>(TEXT("Smooth"));
	// Branch roads end exactly on the road they join (smoothing moved them apart); crossings share a vertex.
	B.Add<UMapForgeNode_PathJunctions>(TEXT("Junctions"));
	// Roads lead up to a POI instead of running through its prefab to the centre.
	B.Add<UMapForgeNode_ClipPathsToPOIs>(TEXT("ClipPOIs"));
	B.Add<UMapForgeNode_River>(TEXT("River"));

	// --- Height shaping ------------------------------------------------------------------------------------------------
	B.Add<UMapForgeNode_EdgeRim>(TEXT("Rim"));
	B.Add<UMapForgeNode_CarvePaths>(TEXT("Carve"));
	B.Add<UMapForgeNode_FlattenFootprints>(TEXT("Flatten"));

	// --- Masks ---------------------------------------------------------------------------------------------------------
	B.Add<UMapForgeNode_SlopeMask>(TEXT("Slope"));
	if (UMapForgeNode_DistanceTo* N = B.Add<UMapForgeNode_DistanceTo>(TEXT("RoadDistance")))
	{
		N->MaskName = TEXT("RoadDistance");
	}
	if (UMapForgeNode_DistanceTo* N = B.Add<UMapForgeNode_DistanceTo>(TEXT("RiverDistance")))
	{
		N->MaskName = TEXT("RiverDistance");
		N->MaxDistance = 8000.f;
	}
	if (UMapForgeNode_ExclusionMask* N = B.Add<UMapForgeNode_ExclusionMask>(TEXT("Exclusion")))
	{
		N->Margin = 500.f; // Tree crowns stay off roads, POIs and camps (the mask keeps trunks out).
	}
	if (UMapForgeNode_NoiseMask* N = B.Add<UMapForgeNode_NoiseMask>(TEXT("ForestNoise")))
	{
		N->MaskName = TEXT("ForestNoise");
	}
	if (UMapForgeNode_CombineMasks* N = B.Add<UMapForgeNode_CombineMasks>(TEXT("ForestDensity")))
	{
		N->Operation = EMapForgeMaskOp::Multiply;
		N->bInvertB = true;
		N->OutputName = TEXT("ForestDensity");
	}

	// --- Anchors -------------------------------------------------------------------------------------------------------
	B.Add<UMapForgeNode_PlayerStart>(TEXT("Arrivals"));
	B.Add<UMapForgeNode_POIAnchors>(TEXT("POIAnchors"));
	if (UMapForgeNode_ScatterAnchors* N = B.Add<UMapForgeNode_ScatterAnchors>(TEXT("Camps")))
	{
		N->Tag = Tag::Anchor_EnemyCamp;
		N->PreferredRegionTags = Tags({ Tag::Region_DenseForest });
	}

	// --- Validation ----------------------------------------------------------------------------------------------------
	B.Add<UMapForgeNode_RequireReachable>(TEXT("Reachable"));
	if (UMapForgeNode_RequireCount* N = B.Add<UMapForgeNode_RequireCount>(TEXT("Counts")))
	{
		FMapForgeCountRule& Entry = N->Rules.AddDefaulted_GetRef();
		Entry.Element = EMapForgeElementType::Portal;
		Entry.PortalKeyPrefix = TEXT("Entry");
		Entry.Min = 1;
		Entry.Max = 1;
		FMapForgeCountRule& Exit = N->Rules.AddDefaulted_GetRef();
		Exit.Element = EMapForgeElementType::Portal;
		Exit.PortalKeyPrefix = TEXT("MainExit");
		Exit.Min = 1;
		FMapForgeCountRule& Camps = N->Rules.AddDefaulted_GetRef();
		Camps.Element = EMapForgeElementType::POI;
		Camps.Tag = Tag::POI_Camp;
		Camps.Min = 2;
		FMapForgeCountRule& CampAnchors = N->Rules.AddDefaulted_GetRef();
		CampAnchors.Element = EMapForgeElementType::Anchor;
		CampAnchors.Tag = Tag::Anchor_EnemyCamp;
		CampAnchors.Min = 4;
	}
	B.Add<UMapForgeNode_AssertNoOverlap>(TEXT("NoOverlap"));
	B.Add<UMapForgeNode_LayoutOutput>(TEXT("Output"));

	// --- Editor layout: bands top to bottom, columns follow the data flow ----------------------------------------------
	enum EBand : int32 { Terrain, Regions, Paths, Masks, Anchors };
	Layout.Place(TEXT("Height"), Terrain, 1);
	Layout.Place(TEXT("Plateaus"), Terrain, 2);
	Layout.Place(TEXT("Rim"), Terrain, 3);
	Layout.Place(TEXT("Carve"), Terrain, 12);
	Layout.Place(TEXT("Flatten"), Terrain, 13);
	Layout.Place(TEXT("Slope"), Terrain, 14);
	Layout.Place(TEXT("Bounds"), Regions, 0);
	Layout.Place(TEXT("Poisson"), Regions, 1);
	Layout.Place(TEXT("Portals"), Regions, 1, 1);
	Layout.Place(TEXT("Voronoi"), Regions, 2);
	Layout.Place(TEXT("RegionTags"), Regions, 3);
	Layout.Place(TEXT("Merge"), Regions, 4);
	Layout.Place(TEXT("Warp"), Regions, 4, 1);
	Layout.Place(TEXT("POIs"), Regions, 5);
	Layout.Place(TEXT("AreaLevel"), Regions, 6);
	Layout.Place(TEXT("Connect"), Regions, 7);
	Layout.Place(TEXT("POIAnchors"), Regions, 7, 1);
	Layout.Place(TEXT("Route"), Paths, 8);
	Layout.Place(TEXT("Simplify"), Paths, 9);
	Layout.Place(TEXT("Smooth"), Paths, 10);
	Layout.Place(TEXT("Junctions"), Paths, 10, 1);
	Layout.Place(TEXT("ClipPOIs"), Paths, 10, 2);
	Layout.Place(TEXT("River"), Paths, 11);
	Layout.Place(TEXT("Output"), Paths, 16);
	Layout.Place(TEXT("RoadDistance"), Masks, 11);
	Layout.Place(TEXT("RiverDistance"), Masks, 12);
	Layout.Place(TEXT("ForestNoise"), Masks, 12, 1);
	Layout.Place(TEXT("Exclusion"), Masks, 13);
	Layout.Place(TEXT("ForestDensity"), Masks, 14);
	Layout.Place(TEXT("Camps"), Anchors, 12);
	Layout.Place(TEXT("NoOverlap"), Anchors, 13);
	Layout.Place(TEXT("Counts"), Anchors, 13, 1);
	Layout.Place(TEXT("Reachable"), Anchors, 14);
	Layout.Place(TEXT("Arrivals"), Anchors, 14, 1);

	// --- Links ---------------------------------------------------------------------------------------------------------
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Poisson"), TEXT("Domain"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Voronoi"), TEXT("Domain"));
	Layout.Link(TEXT("Poisson"), TEXT("Points"), TEXT("Voronoi"), TEXT("Points"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Height"), TEXT("Domain"));
	Layout.Link(TEXT("Height"), TEXT("HeightField"), TEXT("Plateaus"), TEXT("HeightField"));

	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Portals"), TEXT("Domain"));
	Layout.Link(TEXT("Voronoi"), TEXT("Regions"), TEXT("RegionTags"), TEXT("Regions"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("RegionTags"), TEXT("Portals"));
	Layout.Link(TEXT("RegionTags"), TEXT("Regions"), TEXT("Merge"), TEXT("Regions"));

	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("POIs"), TEXT("Domain"));
	Layout.Link(TEXT("Merge"), TEXT("Regions"), TEXT("Warp"), TEXT("Regions"));
	Layout.Link(TEXT("Warp"), TEXT("Regions"), TEXT("POIs"), TEXT("Regions"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("POIs"), TEXT("Portals"));

	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("AreaLevel"), TEXT("Portals"));
	Layout.Link(TEXT("Warp"), TEXT("Regions"), TEXT("AreaLevel"), TEXT("Regions"));
	Layout.Link(TEXT("POIs"), TEXT("POIs"), TEXT("AreaLevel"), TEXT("POIs"));

	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Connect"), TEXT("Portals"));
	Layout.Link(TEXT("AreaLevel"), TEXT("POIs"), TEXT("Connect"), TEXT("POIs"));

	Layout.Link(TEXT("Connect"), TEXT("Graph"), TEXT("Route"), TEXT("Graph"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Route"), TEXT("Domain"));
	Layout.Link(TEXT("Plateaus"), TEXT("HeightField"), TEXT("Route"), TEXT("HeightField"));
	Layout.Link(TEXT("AreaLevel"), TEXT("Regions"), TEXT("Route"), TEXT("Regions"));
	Layout.Link(TEXT("Plateaus"), TEXT("CliffMask"), TEXT("Route"), TEXT("CostMasks"));
	Layout.Link(TEXT("Route"), TEXT("Paths"), TEXT("Simplify"), TEXT("Paths"));
	Layout.Link(TEXT("Simplify"), TEXT("Paths"), TEXT("Smooth"), TEXT("Paths"));
	Layout.Link(TEXT("Smooth"), TEXT("Paths"), TEXT("Junctions"), TEXT("Paths"));
	Layout.Link(TEXT("Junctions"), TEXT("Paths"), TEXT("ClipPOIs"), TEXT("Paths"));
	Layout.Link(TEXT("AreaLevel"), TEXT("POIs"), TEXT("ClipPOIs"), TEXT("POIs"));

	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("River"), TEXT("Domain"));
	Layout.Link(TEXT("Plateaus"), TEXT("HeightField"), TEXT("River"), TEXT("HeightField"));
	Layout.Link(TEXT("ClipPOIs"), TEXT("Paths"), TEXT("River"), TEXT("Roads"));
	Layout.Link(TEXT("AreaLevel"), TEXT("POIs"), TEXT("River"), TEXT("POIs"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("River"), TEXT("Portals"));

	Layout.Link(TEXT("Plateaus"), TEXT("HeightField"), TEXT("Rim"), TEXT("HeightField"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Rim"), TEXT("Domain"));
	Layout.Link(TEXT("Rim"), TEXT("HeightField"), TEXT("Carve"), TEXT("HeightField"));
	Layout.Link(TEXT("ClipPOIs"), TEXT("Paths"), TEXT("Carve"), TEXT("Paths"));
	Layout.Link(TEXT("River"), TEXT("Rivers"), TEXT("Carve"), TEXT("Paths"));
	Layout.Link(TEXT("Carve"), TEXT("HeightField"), TEXT("Flatten"), TEXT("HeightField"));
	Layout.Link(TEXT("AreaLevel"), TEXT("POIs"), TEXT("Flatten"), TEXT("POIs"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Flatten"), TEXT("Portals"));

	Layout.Link(TEXT("Flatten"), TEXT("HeightField"), TEXT("Slope"), TEXT("HeightField"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("RoadDistance"), TEXT("Domain"));
	Layout.Link(TEXT("ClipPOIs"), TEXT("Paths"), TEXT("RoadDistance"), TEXT("Paths"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("RiverDistance"), TEXT("Domain"));
	Layout.Link(TEXT("River"), TEXT("Rivers"), TEXT("RiverDistance"), TEXT("Paths"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Exclusion"), TEXT("Domain"));
	Layout.Link(TEXT("ClipPOIs"), TEXT("Paths"), TEXT("Exclusion"), TEXT("Paths"));
	Layout.Link(TEXT("River"), TEXT("Rivers"), TEXT("Exclusion"), TEXT("Paths"));
	Layout.Link(TEXT("AreaLevel"), TEXT("POIs"), TEXT("Exclusion"), TEXT("POIs"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Exclusion"), TEXT("Portals"));
	// Camps need room: no trees or rocks inside their radius.
	Layout.Link(TEXT("Camps"), TEXT("Anchors"), TEXT("Exclusion"), TEXT("Anchors"));
	Layout.Link(TEXT("Junctions"), TEXT("Junctions"), TEXT("Exclusion"), TEXT("Anchors"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("ForestNoise"), TEXT("Domain"));
	Layout.Link(TEXT("ForestNoise"), TEXT("Mask"), TEXT("ForestDensity"), TEXT("A"));
	Layout.Link(TEXT("Exclusion"), TEXT("Mask"), TEXT("ForestDensity"), TEXT("B"));

	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Arrivals"), TEXT("Portals"));
	Layout.Link(TEXT("AreaLevel"), TEXT("POIs"), TEXT("POIAnchors"), TEXT("POIs"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Camps"), TEXT("Domain"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Camps"), TEXT("Portals"));
	Layout.Link(TEXT("POIAnchors"), TEXT("POIs"), TEXT("Camps"), TEXT("POIs"));
	Layout.Link(TEXT("ClipPOIs"), TEXT("Paths"), TEXT("Camps"), TEXT("Paths"));
	Layout.Link(TEXT("River"), TEXT("Rivers"), TEXT("Camps"), TEXT("Paths"));
	Layout.Link(TEXT("AreaLevel"), TEXT("Regions"), TEXT("Camps"), TEXT("Regions"));

	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Reachable"), TEXT("Domain"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Reachable"), TEXT("Portals"));
	Layout.Link(TEXT("POIAnchors"), TEXT("POIs"), TEXT("Reachable"), TEXT("POIs"));
	Layout.Link(TEXT("Flatten"), TEXT("HeightField"), TEXT("Reachable"), TEXT("HeightField"));
	Layout.Link(TEXT("River"), TEXT("Rivers"), TEXT("Reachable"), TEXT("BlockerPaths"));
	Layout.Link(TEXT("River"), TEXT("Bridges"), TEXT("Reachable"), TEXT("Bridges"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Counts"), TEXT("Portals"));
	Layout.Link(TEXT("POIAnchors"), TEXT("POIs"), TEXT("Counts"), TEXT("POIs"));
	Layout.Link(TEXT("POIAnchors"), TEXT("Anchors"), TEXT("Counts"), TEXT("Anchors"));
	Layout.Link(TEXT("Camps"), TEXT("Anchors"), TEXT("Counts"), TEXT("Anchors"));
	Layout.Link(TEXT("POIAnchors"), TEXT("POIs"), TEXT("NoOverlap"), TEXT("POIs"));
	Layout.Link(TEXT("River"), TEXT("Rivers"), TEXT("NoOverlap"), TEXT("Paths"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("NoOverlap"), TEXT("Portals"));

	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Output"), TEXT("Domain"));
	Layout.Link(TEXT("Flatten"), TEXT("HeightField"), TEXT("Output"), TEXT("HeightField"));
	Layout.Link(TEXT("AreaLevel"), TEXT("Regions"), TEXT("Output"), TEXT("Regions"));
	Layout.Link(TEXT("ClipPOIs"), TEXT("Paths"), TEXT("Output"), TEXT("Paths"));
	Layout.Link(TEXT("River"), TEXT("Rivers"), TEXT("Output"), TEXT("Paths"));
	Layout.Link(TEXT("POIAnchors"), TEXT("POIs"), TEXT("Output"), TEXT("POIs"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Output"), TEXT("Portals"));
	Layout.Link(TEXT("Arrivals"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("POIAnchors"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("Camps"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("River"), TEXT("Bridges"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("Junctions"), TEXT("Junctions"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("Slope"), TEXT("Mask"), TEXT("Output"), TEXT("Masks"));
	Layout.Link(TEXT("RoadDistance"), TEXT("Mask"), TEXT("Output"), TEXT("Masks"));
	Layout.Link(TEXT("RiverDistance"), TEXT("Mask"), TEXT("Output"), TEXT("Masks"));
	Layout.Link(TEXT("Exclusion"), TEXT("Mask"), TEXT("Output"), TEXT("Masks"));
	Layout.Link(TEXT("ForestDensity"), TEXT("Mask"), TEXT("Output"), TEXT("Masks"));
	Layout.Link(TEXT("Plateaus"), TEXT("CliffMask"), TEXT("Output"), TEXT("Masks"));
	Layout.Link(TEXT("Route"), TEXT("CostMask"), TEXT("Output"), TEXT("Masks"));
	Layout.Link(TEXT("Reachable"), TEXT("Mask"), TEXT("Output"), TEXT("Masks"));

	Layout.Finish(
		{ TEXT("Terrain: height, plateaus, rim, carving"), TEXT("Domain, regions, portals and POIs"), TEXT("Paths and river"),
			TEXT("Masks (read by the scatter)"), TEXT("Anchors and validation") },
		{ FLinearColor(0.35f, 0.25f, 0.15f), FLinearColor(0.15f, 0.3f, 0.15f), FLinearColor(0.15f, 0.25f, 0.4f),
			FLinearColor(0.3f, 0.3f, 0.3f), FLinearColor(0.4f, 0.15f, 0.15f) });

	// --- Exposed parameters ------------------------------------------------------------------------------------------
	B.Bind(TEXT("Bounds"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_Bounds, SizeX), TEXT("MapSize"), 100000.0);
	B.Bind(TEXT("Bounds"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_Bounds, SizeY), TEXT("MapSize"), 100000.0);
	B.Bind(TEXT("Poisson"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_PoissonPoints, MinDistance), TEXT("RegionSpacing"), 5000.0);
	B.Bind(TEXT("Height"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_NoiseHeight, Amplitude), TEXT("HeightAmplitude"), 1400.0);
	B.Bind(TEXT("River"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_River, Count), TEXT("RiverCount"), 1.0);
	B.Bind(TEXT("Camps"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_ScatterAnchors, Count), TEXT("CampCount"), 5.0);
	B.Bind(TEXT("AreaLevel"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_AssignAreaLevel, BaseLevel), TEXT("AreaLevel"), 1.0);
	Graph->Parameters.Add(FMapForgeParameter(TEXT("SideExitCount"), 1.0)); // Read by the Side portal slot's CountParameter.

	if (!B.bOk)
	{
		UE_LOG(LogMapForge, Error, TEXT("BuildForestExampleGraph: some nodes or links could not be created."));
	}
	return B.bOk;
}

bool UMapForgeExampleLibrary::BuildForestExampleTheme(UMapForgeTheme* Theme, UMaterialInterface* TerrainMaterial, UMaterialInterface* WaterMaterial,
	UStaticMesh* CliffMesh, UMaterialInterface* CliffMaterial)
{
	namespace Tag = MapForgeTags;

	if (!Theme)
	{
		return false;
	}
	Theme->Modify();
	Theme->Materials.Reset();
	Theme->MeshSets.Reset();

	FMapForgeThemeMaterial& Terrain = Theme->Materials.AddDefaulted_GetRef();
	Terrain.Tag = Tag::Theme_Terrain;
	Terrain.Material = TerrainMaterial;

	FMapForgeThemeMaterial& Water = Theme->Materials.AddDefaulted_GetRef();
	Water.Tag = Tag::Theme_Water;
	Water.Material = WaterMaterial;

	// One set for risers; the rim falls back to it (MapForge.Theme.Cliff.Rim matches MapForge.Theme.Cliff).
	FMapForgeThemeMeshSet& Cliffs = Theme->MeshSets.AddDefaulted_GetRef();
	Cliffs.Tag = Tag::Theme_Cliff;
	FMapForgeThemeMesh& Piece = Cliffs.Meshes.AddDefaulted_GetRef();
	Piece.Mesh = CliffMesh;
	if (CliffMaterial)
	{
		Piece.OverrideMaterials.Add(CliffMaterial);
	}

	Theme->TerrainRegionLayers = { Tag::Region_Clearing, Tag::Region_DenseForest, Tag::Region_Swamp, Tag::Region_Rim };
	return TerrainMaterial && WaterMaterial && CliffMesh;
}

bool UMapForgeExampleLibrary::BuildForestExampleThemeContent(UMapForgeTheme* Theme, TSubclassOf<AActor> CampPrefab, TSubclassOf<AActor> ShrinePrefab, UWorld* RuinsLevel,
	UObject* ForestScatter, UObject* MeadowScatter, UObject* ClearingScatter)
{
	namespace Tag = MapForgeTags;

	if (!Theme)
	{
		return false;
	}
	Theme->Modify();
	Theme->Prefabs.Reset();
	Theme->ScatterGraphs.Reset();

	auto AddPrefab = [Theme](const FGameplayTag& PrefabTag, TSubclassOf<AActor> Actor, UWorld* Level, UObject* Clearing)
	{
		FMapForgeThemePrefabSet& Set = Theme->Prefabs.AddDefaulted_GetRef();
		Set.Tag = PrefabTag;
		FMapForgeThemePrefab& Variant = Set.Variants.AddDefaulted_GetRef();
		Variant.PrefabActor = Actor.Get();
		Variant.PrefabLevel = Level;
		Variant.PCGGraph = Clearing;
	};
	AddPrefab(Tag::POI_Camp, CampPrefab, nullptr, ClearingScatter);
	AddPrefab(Tag::POI_Shrine, ShrinePrefab, nullptr, ClearingScatter);
	AddPrefab(Tag::POI_Ruins, nullptr, RuinsLevel, nullptr);

	auto AddScatter = [Theme](const FGameplayTag& RegionTag, UObject* Graph)
	{
		FMapForgeThemeScatterGraph& Entry = Theme->ScatterGraphs.AddDefaulted_GetRef();
		Entry.Tag = RegionTag;
		Entry.Graph = Graph;
	};
	AddScatter(Tag::Theme_Scatter, ForestScatter);
	AddScatter(Tag::Region_Clearing, MeadowScatter);
	// Beyond the playable boundary: no scatter (an entry without a graph).
	AddScatter(Tag::Region_Rim, nullptr);

	return CampPrefab && ShrinePrefab && RuinsLevel && ForestScatter && MeadowScatter && ClearingScatter;
}

bool UMapForgeExampleLibrary::BuildExampleWorld(UMapForgeWorldAsset* World, UMapForgeMapType* MapType, UMapForgeMapType* CaveMapType,
	UMapForgeMapType* CryptMapType)
{
	if (!World || !MapType)
	{
		return false;
	}
	World->Modify();
	World->Nodes.Reset();
	World->Links.Reset();
	World->SideAreas.Reset();

	auto AddNode = [&](const TCHAR* Id, FVector2D Position, std::initializer_list<FMapForgeParameter> Overrides)
	{
		FMapForgeWorldNode& Node = World->Nodes.AddDefaulted_GetRef();
		Node.Id = Id;
		Node.MapType = MapType;
		Node.ParameterOverrides = Overrides;
		Node.EditorPosition = Position;
	};
	AddNode(TEXT("Forest"), FVector2D(0.0, 0.0), { FMapForgeParameter(TEXT("AreaLevel"), 1.0) });
	AddNode(TEXT("DeepForest"), FVector2D(400.0, 0.0), { FMapForgeParameter(TEXT("AreaLevel"), 4.0), FMapForgeParameter(TEXT("CampCount"), 7.0) });
	AddNode(TEXT("Boss"), FVector2D(800.0, 0.0), { FMapForgeParameter(TEXT("AreaLevel"), 6.0), FMapForgeParameter(TEXT("MapSize"), 70000.0),
		FMapForgeParameter(TEXT("SideExitCount"), 0.0), FMapForgeParameter(TEXT("RiverCount"), 0.0) });
	World->StartNode = TEXT("Forest");

	if (CryptMapType)
	{
		// The room-kit crypt sits on the main chain between the Forest and the DeepForest.
		FMapForgeWorldNode& Crypt = World->Nodes.AddDefaulted_GetRef();
		Crypt.Id = TEXT("Crypt");
		Crypt.MapType = CryptMapType;
		Crypt.ParameterOverrides = { FMapForgeParameter(TEXT("AreaLevel"), 2.0) };
		Crypt.EditorPosition = FVector2D(200.0, 200.0);

		FMapForgeWorldLink& ToCrypt = World->Links.AddDefaulted_GetRef();
		ToCrypt.FromNode = TEXT("Forest");
		ToCrypt.FromPortal = TEXT("MainExit");
		ToCrypt.ToNode = TEXT("Crypt");
		ToCrypt.ToPortal = TEXT("Entry");

		FMapForgeWorldLink& CryptToDeep = World->Links.AddDefaulted_GetRef();
		CryptToDeep.FromNode = TEXT("Crypt");
		CryptToDeep.FromPortal = TEXT("MainExit");
		CryptToDeep.ToNode = TEXT("DeepForest");
		CryptToDeep.ToPortal = TEXT("Entry");
	}
	else
	{
		FMapForgeWorldLink& ToDeep = World->Links.AddDefaulted_GetRef();
		ToDeep.FromNode = TEXT("Forest");
		ToDeep.FromPortal = TEXT("MainExit");
		ToDeep.ToNode = TEXT("DeepForest");
		ToDeep.ToPortal = TEXT("Entry");
	}

	FMapForgeWorldLink& ToBoss = World->Links.AddDefaulted_GetRef();
	ToBoss.FromNode = TEXT("DeepForest");
	ToBoss.FromPortal = TEXT("MainExit");
	ToBoss.ToNode = TEXT("Boss");
	ToBoss.ToPortal = TEXT("Entry");
	ToBoss.Policy = EMapForgeTravelPolicy::ReadyCheck;
	FMapForgeCondition_InstanceFlag Flag;
	Flag.Flag = TEXT("CampVisited");
	Flag.Description = TEXT("Visit an enemy camp in DeepForest");
	ToBoss.Conditions.Add(FInstancedStruct::Make(Flag));

	auto AddCave = [MapType, CaveMapType](FMapForgeSideAreaRule& Rule)
	{
		FMapForgeSideAreaChoice& Cave = Rule.Pool.AddDefaulted_GetRef();
		Cave.Name = TEXT("Cave");
		if (CaveMapType)
		{
			// A real cave (BuildCaveExampleGraph); its debug camp markers come from the cave Map Type's handlers.
			Cave.MapType = CaveMapType;
			Cave.ParameterOverrides = { FMapForgeParameter(TEXT("SideExitCount"), 0.0), FMapForgeParameter(TEXT("CampCount"), 3.0) };
		}
		else
		{
			Cave.MapType = MapType;
			Cave.ParameterOverrides = { FMapForgeParameter(TEXT("MapSize"), 60000.0), FMapForgeParameter(TEXT("SideExitCount"), 0.0),
				FMapForgeParameter(TEXT("CampCount"), 4.0), FMapForgeParameter(TEXT("RiverCount"), 0.0) };
		}
	};
	auto MakePool = [MapType, &AddCave](FMapForgeSideAreaRule& Rule)
	{
		AddCave(Rule);
		FMapForgeSideAreaChoice& Ruin = Rule.Pool.AddDefaulted_GetRef();
		Ruin.Name = TEXT("Ruin");
		Ruin.MapType = MapType;
		Ruin.ParameterOverrides = { FMapForgeParameter(TEXT("MapSize"), 70000.0), FMapForgeParameter(TEXT("SideExitCount"), 0.0),
			FMapForgeParameter(TEXT("HeightAmplitude"), 500.0), FMapForgeParameter(TEXT("CampCount"), 4.0) };
		Ruin.Weight = 0.5f;
	};
	FMapForgeSideAreaRules& ForestSides = World->SideAreas.AddDefaulted_GetRef();
	ForestSides.Node = TEXT("Forest");
	FMapForgeSideAreaRule& ForestRule = ForestSides.Rules.AddDefaulted_GetRef();
	if (CaveMapType)
	{
		// Always exactly one side area from the Forest, the cave, so the cave is reachable from the start.
		ForestRule.MinCount = 1;
		ForestRule.MaxCount = 1;
		AddCave(ForestRule);
	}
	else
	{
		ForestRule.MinCount = 1;
		ForestRule.MaxCount = 2;
		MakePool(ForestRule);
	}

	FMapForgeSideAreaRules& DeepSides = World->SideAreas.AddDefaulted_GetRef();
	DeepSides.Node = TEXT("DeepForest");
	FMapForgeSideAreaRule& DeepRule = DeepSides.Rules.AddDefaulted_GetRef();
	DeepRule.MinCount = 0;
	DeepRule.MaxCount = 1;
	MakePool(DeepRule);

	TArray<FString> Errors;
	TArray<FString> Warnings;
	World->Validate(Errors, Warnings);
	for (const FString& E : Errors)
	{
		UE_LOG(LogMapForge, Error, TEXT("Example world: %s"), *E);
	}
	return Errors.IsEmpty();
}

bool UMapForgeExampleLibrary::BuildTravelExampleGraph(UMapForgeGraph* Graph, bool bEditorLayout)
{
	using namespace UE::MapForge::Examples;
	namespace Tag = MapForgeTags;

	if (!Graph)
	{
		return false;
	}
	Graph->Modify();
	Graph->Nodes.Reset();
	Graph->Links.Reset();
	Graph->Parameters.Reset();
	Graph->Comments.Reset();
	FGraphBuilder B(*Graph);
	FBusLayout Layout(*Graph, B, bEditorLayout);

	if (UMapForgeNode_Bounds* N = B.Add<UMapForgeNode_Bounds>(TEXT("Bounds")))
	{
		N->EdgeInset = 450.f; // Room for the rim between the playable boundary and the heightfield edge.
		N->EdgeNoiseAmplitude = 250.f;
		N->EdgeNoiseFrequency = 2.f;
		N->BoundarySegments = 64;
	}
	if (UMapForgeNode_NoiseHeight* N = B.Add<UMapForgeNode_NoiseHeight>(TEXT("Height")))
	{
		N->CellSize = 50.f;
		N->ChunkSize = 3200.f;
		N->Wavelength = 2500.f;
		N->Octaves = 3;
		N->WarpStrength = 300.f;
		N->WarpWavelength = 4000.f;
	}
	if (UMapForgeNode_EdgeRim* N = B.Add<UMapForgeNode_EdgeRim>(TEXT("Rim")))
	{
		N->RimHeight = 220.f;
		N->RimWidth = 350.f;
		N->InnerFalloff = 100.f;
		N->NoiseAmount = 0.2f;
		N->NoiseWavelength = 1500.f;
	}
	if (UMapForgeNode_PlacePortals* N = B.Add<UMapForgeNode_PlacePortals>(TEXT("Portals")))
	{
		N->MinSpacing = 1400.f;
		N->BoundaryInset = 350.f;
		N->Slots[2].CountParameter = TEXT("SideExitCount");
	}
	if (UMapForgeNode_FlattenFootprints* N = B.Add<UMapForgeNode_FlattenFootprints>(TEXT("Pads")))
	{
		N->PortalRadius = 250.f;
		N->BlendRadius = 350.f;
	}
	if (UMapForgeNode_PlayerStart* N = B.Add<UMapForgeNode_PlayerStart>(TEXT("Arrivals")))
	{
		N->ArrivalDistance = 400.f;
		N->ArrivalRadius = 120.f;
		N->PlayerStartSpacing = 150.f;
	}
	if (UMapForgeNode_ScatterAnchors* N = B.Add<UMapForgeNode_ScatterAnchors>(TEXT("Camps")))
	{
		N->Tag = Tag::Anchor_EnemyCamp;
		N->Radius = 150.f;
		N->MinSpacing = 800.f;
		N->MinDistanceFromPortals = 700.f;
		N->MinDistanceFromEntry = 1000.f;
		N->MinDistanceFromPOIs = 0.f;
		N->MinDistanceFromPaths = 0.f;
		N->PreferredPathDistance = 0.f;
		N->BoundaryMargin = 300.f;
	}
	if (UMapForgeNode_RequireCount* N = B.Add<UMapForgeNode_RequireCount>(TEXT("Counts")))
	{
		FMapForgeCountRule& Entry = N->Rules.AddDefaulted_GetRef();
		Entry.Element = EMapForgeElementType::Portal;
		Entry.PortalKeyPrefix = TEXT("Entry");
		Entry.Min = 1;
		Entry.Max = 1;
		FMapForgeCountRule& Exit = N->Rules.AddDefaulted_GetRef();
		Exit.Element = EMapForgeElementType::Portal;
		Exit.PortalKeyPrefix = TEXT("MainExit");
		Exit.Min = 1;
		FMapForgeCountRule& Camps = N->Rules.AddDefaulted_GetRef();
		Camps.Element = EMapForgeElementType::Anchor;
		Camps.Tag = Tag::Anchor_EnemyCamp;
		Camps.Min = 1;
	}
	B.Add<UMapForgeNode_LayoutOutput>(TEXT("Output"));

	enum EBand : int32 { Terrain, Topology, Anchors };
	Layout.Place(TEXT("Bounds"), Topology, 0);
	Layout.Place(TEXT("Height"), Terrain, 1);
	Layout.Place(TEXT("Rim"), Terrain, 2);
	Layout.Place(TEXT("Portals"), Topology, 1);
	Layout.Place(TEXT("Pads"), Terrain, 3);
	Layout.Place(TEXT("Arrivals"), Anchors, 2);
	Layout.Place(TEXT("Camps"), Anchors, 3);
	Layout.Place(TEXT("Counts"), Anchors, 4);
	Layout.Place(TEXT("Output"), Topology, 5);

	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Height"), TEXT("Domain"));
	Layout.Link(TEXT("Height"), TEXT("HeightField"), TEXT("Rim"), TEXT("HeightField"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Rim"), TEXT("Domain"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Portals"), TEXT("Domain"));
	Layout.Link(TEXT("Rim"), TEXT("HeightField"), TEXT("Pads"), TEXT("HeightField"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Pads"), TEXT("Portals"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Arrivals"), TEXT("Portals"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Camps"), TEXT("Domain"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Camps"), TEXT("Portals"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Counts"), TEXT("Portals"));
	Layout.Link(TEXT("Camps"), TEXT("Anchors"), TEXT("Counts"), TEXT("Anchors"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Output"), TEXT("Domain"));
	Layout.Link(TEXT("Pads"), TEXT("HeightField"), TEXT("Output"), TEXT("HeightField"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Output"), TEXT("Portals"));
	Layout.Link(TEXT("Arrivals"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("Camps"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));

	Layout.Finish({ TEXT("Terrain: bumps, rim, portal pads"), TEXT("Domain and portals"), TEXT("Anchors and validation") },
		{ FLinearColor(0.35f, 0.25f, 0.15f), FLinearColor(0.15f, 0.3f, 0.15f), FLinearColor(0.4f, 0.15f, 0.15f) });

	B.Bind(TEXT("Bounds"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_Bounds, SizeX), TEXT("MapSize"), 5500.0);
	B.Bind(TEXT("Bounds"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_Bounds, SizeY), TEXT("MapSize"), 5500.0);
	B.Bind(TEXT("Height"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_NoiseHeight, Amplitude), TEXT("HeightAmplitude"), 60.0);
	B.Bind(TEXT("Camps"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_ScatterAnchors, Count), TEXT("CampCount"), 2.0);
	Graph->Parameters.Add(FMapForgeParameter(TEXT("SideExitCount"), 0.0)); // Read by the Side portal slot's CountParameter.

	if (!B.bOk)
	{
		UE_LOG(LogMapForge, Error, TEXT("BuildTravelExampleGraph: some nodes or links could not be created."));
		return false;
	}
	return true;
}

bool UMapForgeExampleLibrary::BuildTravelExampleWorld(UMapForgeWorldAsset* World, UMapForgeMapType* MapType)
{
	if (!World || !MapType)
	{
		return false;
	}
	World->Modify();
	World->Nodes.Reset();
	World->Links.Reset();
	World->SideAreas.Reset();

	auto AddNode = [&](const TCHAR* Id, FVector2D Position, std::initializer_list<FMapForgeParameter> Overrides)
	{
		FMapForgeWorldNode& Node = World->Nodes.AddDefaulted_GetRef();
		Node.Id = Id;
		Node.MapType = MapType;
		Node.ParameterOverrides = Overrides;
		Node.EditorPosition = Position;
	};
	// Each map a little different: size, bumpiness, number of camps.
	AddNode(TEXT("Hub"), FVector2D(0.0, 0.0), { FMapForgeParameter(TEXT("SideExitCount"), 2.0), FMapForgeParameter(TEXT("MapSize"), 6000.0) });
	AddNode(TEXT("Meadow"), FVector2D(400.0, -250.0), { FMapForgeParameter(TEXT("HeightAmplitude"), 30.0) });
	AddNode(TEXT("Grove"), FVector2D(400.0, 0.0), { FMapForgeParameter(TEXT("HeightAmplitude"), 120.0), FMapForgeParameter(TEXT("CampCount"), 3.0) });
	AddNode(TEXT("Arena"), FVector2D(400.0, 250.0), { FMapForgeParameter(TEXT("HeightAmplitude"), 0.0), FMapForgeParameter(TEXT("MapSize"), 5000.0) });
	World->StartNode = TEXT("Hub");

	auto AddLink = [&](const TCHAR* From, const TCHAR* FromPortal, const TCHAR* To, const TCHAR* ToPortal, EMapForgeTravelPolicy Policy) -> FMapForgeWorldLink&
	{
		FMapForgeWorldLink& Link = World->Links.AddDefaulted_GetRef();
		Link.FromNode = From;
		Link.FromPortal = FromPortal;
		Link.ToNode = To;
		Link.ToPortal = ToPortal;
		Link.Policy = Policy;
		return Link;
	};
	AddLink(TEXT("Hub"), TEXT("MainExit"), TEXT("Meadow"), TEXT("Entry"), EMapForgeTravelPolicy::Solo);
	AddLink(TEXT("Hub"), TEXT("Side0"), TEXT("Grove"), TEXT("Entry"), EMapForgeTravelPolicy::PullParty);
	FMapForgeWorldLink& ToArena = AddLink(TEXT("Hub"), TEXT("Side1"), TEXT("Arena"), TEXT("Entry"), EMapForgeTravelPolicy::ReadyCheck);
	FMapForgeCondition_InstanceFlag Flag;
	Flag.WorldNode = TEXT("Hub");
	Flag.Flag = TEXT("CampVisited");
	Flag.Description = TEXT("Visit an enemy camp in the Hub");
	ToArena.Conditions.Add(FInstancedStruct::Make(Flag));
	AddLink(TEXT("Arena"), TEXT("MainExit"), TEXT("Hub"), TEXT("Entry"), EMapForgeTravelPolicy::Solo);

	FMapForgeSideAreaRules& MeadowSides = World->SideAreas.AddDefaulted_GetRef();
	MeadowSides.Node = TEXT("Meadow");
	FMapForgeSideAreaRule& Rule = MeadowSides.Rules.AddDefaulted_GetRef();
	Rule.MinCount = 1;
	Rule.MaxCount = 1;
	FMapForgeSideAreaChoice& Hollow = Rule.Pool.AddDefaulted_GetRef();
	Hollow.Name = TEXT("Hollow");
	Hollow.MapType = MapType;
	Hollow.ParameterOverrides = { FMapForgeParameter(TEXT("MapSize"), 5000.0), FMapForgeParameter(TEXT("HeightAmplitude"), 180.0) };

	TArray<FString> Errors;
	TArray<FString> Warnings;
	World->Validate(Errors, Warnings);
	for (const FString& E : Errors)
	{
		UE_LOG(LogMapForge, Error, TEXT("Travel example world: %s"), *E);
	}
	return Errors.IsEmpty();
}

bool UMapForgeExampleLibrary::BuildExampleDebugHandlerSet(UMapForgeAnchorHandlerSet* HandlerSet)
{
	if (!HandlerSet)
	{
		return false;
	}
	HandlerSet->Modify();
	HandlerSet->Handlers.Reset();
	const EObjectFlags Flags = HandlerSet->GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional;
	auto Add = [&](const FGameplayTag& Tag, FName FlagOnVisit)
	{
		FMapForgeAnchorHandlerEntry& Entry = HandlerSet->Handlers.AddDefaulted_GetRef();
		Entry.Tag = Tag;
		UMapForgeDebugAnchorHandler* Handler = NewObject<UMapForgeDebugAnchorHandler>(HandlerSet, NAME_None, Flags);
		Handler->FlagOnVisit = FlagOnVisit;
		Entry.Handler = Handler;
	};
	Add(MapForgeTags::Anchor_EnemyCamp, TEXT("CampVisited"));
	Add(MapForgeTags::Anchor_BossArena, NAME_None);
	Add(MapForgeTags::Anchor_Chest, NAME_None);
	Add(MapForgeTags::Anchor_Shrine, NAME_None);
	return true;
}

bool UMapForgeExampleLibrary::BuildCaveExampleGraph(UMapForgeGraph* Graph, bool bEditorLayout)
{
	using namespace UE::MapForge::Examples;
	namespace Tag = MapForgeTags;

	if (!Graph)
	{
		return false;
	}
	Graph->Modify();
	Graph->Nodes.Reset();
	Graph->Links.Reset();
	Graph->Parameters.Reset();
	Graph->Comments.Reset();
	FGraphBuilder B(*Graph);
	FBusLayout Layout(*Graph, B, bEditorLayout);

	// --- Chambers ------------------------------------------------------------------------------------------------------
	if (UMapForgeNode_Bounds* N = B.Add<UMapForgeNode_Bounds>(TEXT("Bounds")))
	{
		N->bOrganicEdge = false; // The rock is the edge.
		N->EdgeInset = 0.f;
	}
	if (UMapForgeNode_PoissonPoints* N = B.Add<UMapForgeNode_PoissonPoints>(TEXT("Poisson")))
	{
		N->MinDistance = 3800.f;
	}
	if (UMapForgeNode_SelectN* N = B.Add<UMapForgeNode_SelectN>(TEXT("SelectChambers")))
	{
		N->bUseWeights = false;
		N->MinSpacing = 3800.f;
	}
	B.Add<UMapForgeNode_CaveChambers>(TEXT("Chambers"));

	// --- Topology ------------------------------------------------------------------------------------------------------
	if (UMapForgeNode_PlacePortals* N = B.Add<UMapForgeNode_PlacePortals>(TEXT("Portals")))
	{
		N->MinSpacing = 6000.f;
		N->BoundaryInset = 350.f; // Distance from the wall.
		for (FMapForgePortalSlot& Slot : N->Slots)
		{
			Slot.Placement = EMapForgePortalPlacement::Wall;
			Slot.Kind = Tag::Portal_CaveMouth;
		}
		N->Slots[1].CountParameter = TEXT("MainExitCount");
		N->Slots[2].CountParameter = TEXT("SideExitCount");
	}
	if (UMapForgeNode_PlacePOIs* N = B.Add<UMapForgeNode_PlacePOIs>(TEXT("POIs")))
	{
		FMapForgePOIRule& Camp = N->Rules.AddDefaulted_GetRef();
		Camp.Type = Tag::POI_Camp;
		Camp.CountMin = 2;
		Camp.CountMax = 3;
		Camp.FootprintRadius = 650.f;
		Camp.MinSpacing = 3500.f;
		Camp.MinDistanceFromPortals = 3000.f;
		Camp.BoundaryMargin = 250.f; // Distance from the walls.
		Camp.EntryBandMin = 0.3f;
		FMapForgePOIAnchorSpec& CampAnchor = Camp.Anchors.AddDefaulted_GetRef();
		CampAnchor.Tag = Tag::Anchor_EnemyCamp;
	}
	B.Add<UMapForgeNode_AssignAreaLevel>(TEXT("AreaLevel"));
	if (UMapForgeNode_Connect* N = B.Add<UMapForgeNode_Connect>(TEXT("Connect")))
	{
		N->LoopEdges = 1;
		N->MaxEdgeLength = 15000.f;
	}
	B.Add<UMapForgeNode_Tunnels>(TEXT("Tunnels"));

	// --- Floor ---------------------------------------------------------------------------------------------------------
	if (UMapForgeNode_NoiseHeight* N = B.Add<UMapForgeNode_NoiseHeight>(TEXT("Height")))
	{
		N->Wavelength = 5000.f;
		N->Octaves = 3;
		N->WarpStrength = 800.f;
		N->WarpWavelength = 8000.f;
	}
	if (UMapForgeNode_FlattenFootprints* N = B.Add<UMapForgeNode_FlattenFootprints>(TEXT("Flatten")))
	{
		N->PortalRadius = 300.f;
		N->BlendRadius = 500.f;
	}

	// --- Anchors, masks, validation ------------------------------------------------------------------------------------
	B.Add<UMapForgeNode_POIAnchors>(TEXT("POIAnchors"));
	if (UMapForgeNode_ScatterAnchors* N = B.Add<UMapForgeNode_ScatterAnchors>(TEXT("Camps")))
	{
		N->Tag = Tag::Anchor_EnemyCamp;
		N->Radius = 300.f;
		N->MinSpacing = 2000.f;
		N->MinDistanceFromPortals = 1500.f;
		N->MinDistanceFromEntry = 2500.f;
		N->MinDistanceFromPOIs = 800.f;
		N->MinDistanceFromPaths = 0.f;
		N->PreferredPathDistance = 0.f;
		N->BoundaryMargin = 300.f; // Distance from the walls.
	}
	B.Add<UMapForgeNode_CaveLightAnchors>(TEXT("Lights"));
	if (UMapForgeNode_PlayerStart* N = B.Add<UMapForgeNode_PlayerStart>(TEXT("Arrivals")))
	{
		N->ArrivalDistance = 350.f;
		N->ArrivalRadius = 120.f;
		N->PlayerStartSpacing = 150.f;
	}
	if (UMapForgeNode_ExclusionMask* N = B.Add<UMapForgeNode_ExclusionMask>(TEXT("Exclusion")))
	{
		N->CellSize = 100.f;
		N->PortalRadius = 400.f;
		N->Falloff = 300.f;
	}
	if (UMapForgeNode_RequireReachable* N = B.Add<UMapForgeNode_RequireReachable>(TEXT("Reachable")))
	{
		N->CellSize = 100.f; // Tunnels are 4-7 m wide.
		N->TargetTolerance = 250.f;
	}
	if (UMapForgeNode_RequireCount* N = B.Add<UMapForgeNode_RequireCount>(TEXT("Counts")))
	{
		FMapForgeCountRule& Entry = N->Rules.AddDefaulted_GetRef();
		Entry.Element = EMapForgeElementType::Portal;
		Entry.PortalKeyPrefix = TEXT("Entry");
		Entry.Min = 1;
		Entry.Max = 1;
		FMapForgeCountRule& Camps = N->Rules.AddDefaulted_GetRef();
		Camps.Element = EMapForgeElementType::Anchor;
		Camps.Tag = Tag::Anchor_EnemyCamp;
		Camps.Min = 2;
		FMapForgeCountRule& Lights = N->Rules.AddDefaulted_GetRef();
		Lights.Element = EMapForgeElementType::Anchor;
		Lights.Tag = Tag::Anchor_Light;
		Lights.Min = 4;
	}
	B.Add<UMapForgeNode_LayoutOutput>(TEXT("Output"));

	// --- Editor layout -------------------------------------------------------------------------------------------------
	enum EBand : int32 { Cave, Floor, Anchors };
	Layout.Place(TEXT("Bounds"), Cave, 0);
	Layout.Place(TEXT("Poisson"), Cave, 1);
	Layout.Place(TEXT("SelectChambers"), Cave, 2);
	Layout.Place(TEXT("Chambers"), Cave, 3);
	Layout.Place(TEXT("Portals"), Cave, 4);
	Layout.Place(TEXT("POIs"), Cave, 5);
	Layout.Place(TEXT("AreaLevel"), Cave, 6);
	Layout.Place(TEXT("Connect"), Cave, 7);
	Layout.Place(TEXT("Tunnels"), Cave, 8);
	Layout.Place(TEXT("Height"), Floor, 9);
	Layout.Place(TEXT("Flatten"), Floor, 10);
	Layout.Place(TEXT("POIAnchors"), Anchors, 7, 1);
	Layout.Place(TEXT("Camps"), Anchors, 9);
	Layout.Place(TEXT("Lights"), Anchors, 9, 1);
	Layout.Place(TEXT("Arrivals"), Anchors, 9, 2);
	Layout.Place(TEXT("Exclusion"), Anchors, 10);
	Layout.Place(TEXT("Reachable"), Anchors, 11);
	Layout.Place(TEXT("Counts"), Anchors, 11, 1);
	Layout.Place(TEXT("Output"), Floor, 12);

	// --- Links ---------------------------------------------------------------------------------------------------------
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Poisson"), TEXT("Domain"));
	Layout.Link(TEXT("Poisson"), TEXT("Points"), TEXT("SelectChambers"), TEXT("Points"));
	Layout.Link(TEXT("Bounds"), TEXT("Domain"), TEXT("Chambers"), TEXT("Domain"));
	Layout.Link(TEXT("SelectChambers"), TEXT("Points"), TEXT("Chambers"), TEXT("Points"));

	Layout.Link(TEXT("Chambers"), TEXT("Domain"), TEXT("Portals"), TEXT("Domain"));
	Layout.Link(TEXT("Chambers"), TEXT("Regions"), TEXT("Portals"), TEXT("Regions"));
	Layout.Link(TEXT("Chambers"), TEXT("Domain"), TEXT("POIs"), TEXT("Domain"));
	Layout.Link(TEXT("Chambers"), TEXT("Regions"), TEXT("POIs"), TEXT("Regions"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("POIs"), TEXT("Portals"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("AreaLevel"), TEXT("Portals"));
	Layout.Link(TEXT("Chambers"), TEXT("Regions"), TEXT("AreaLevel"), TEXT("Regions"));
	Layout.Link(TEXT("POIs"), TEXT("POIs"), TEXT("AreaLevel"), TEXT("POIs"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Connect"), TEXT("Portals"));
	Layout.Link(TEXT("AreaLevel"), TEXT("POIs"), TEXT("Connect"), TEXT("POIs"));
	Layout.Link(TEXT("Chambers"), TEXT("Domain"), TEXT("Tunnels"), TEXT("Domain"));
	Layout.Link(TEXT("Connect"), TEXT("Graph"), TEXT("Tunnels"), TEXT("Graph"));

	Layout.Link(TEXT("Tunnels"), TEXT("Domain"), TEXT("Height"), TEXT("Domain"));
	Layout.Link(TEXT("Height"), TEXT("HeightField"), TEXT("Flatten"), TEXT("HeightField"));
	Layout.Link(TEXT("AreaLevel"), TEXT("POIs"), TEXT("Flatten"), TEXT("POIs"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Flatten"), TEXT("Portals"));

	Layout.Link(TEXT("AreaLevel"), TEXT("POIs"), TEXT("POIAnchors"), TEXT("POIs"));
	Layout.Link(TEXT("Tunnels"), TEXT("Domain"), TEXT("Camps"), TEXT("Domain"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Camps"), TEXT("Portals"));
	Layout.Link(TEXT("POIAnchors"), TEXT("POIs"), TEXT("Camps"), TEXT("POIs"));
	Layout.Link(TEXT("AreaLevel"), TEXT("Regions"), TEXT("Camps"), TEXT("Regions"));
	Layout.Link(TEXT("Tunnels"), TEXT("Domain"), TEXT("Lights"), TEXT("Domain"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Lights"), TEXT("Portals"));
	Layout.Link(TEXT("POIAnchors"), TEXT("POIs"), TEXT("Lights"), TEXT("POIs"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Arrivals"), TEXT("Portals"));
	Layout.Link(TEXT("Tunnels"), TEXT("Domain"), TEXT("Arrivals"), TEXT("Domain"));
	Layout.Link(TEXT("Tunnels"), TEXT("Domain"), TEXT("Exclusion"), TEXT("Domain"));
	Layout.Link(TEXT("POIAnchors"), TEXT("POIs"), TEXT("Exclusion"), TEXT("POIs"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Exclusion"), TEXT("Portals"));
	Layout.Link(TEXT("Camps"), TEXT("Anchors"), TEXT("Exclusion"), TEXT("Anchors"));
	Layout.Link(TEXT("Arrivals"), TEXT("Anchors"), TEXT("Exclusion"), TEXT("Anchors"));

	Layout.Link(TEXT("Tunnels"), TEXT("Domain"), TEXT("Reachable"), TEXT("Domain"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Reachable"), TEXT("Portals"));
	Layout.Link(TEXT("POIAnchors"), TEXT("POIs"), TEXT("Reachable"), TEXT("POIs"));
	Layout.Link(TEXT("Flatten"), TEXT("HeightField"), TEXT("Reachable"), TEXT("HeightField"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Counts"), TEXT("Portals"));
	Layout.Link(TEXT("POIAnchors"), TEXT("Anchors"), TEXT("Counts"), TEXT("Anchors"));
	Layout.Link(TEXT("Camps"), TEXT("Anchors"), TEXT("Counts"), TEXT("Anchors"));
	Layout.Link(TEXT("Lights"), TEXT("Anchors"), TEXT("Counts"), TEXT("Anchors"));

	// The WallSDF mask reaches the layout through the Domain (Layout Output adds it).
	Layout.Link(TEXT("Tunnels"), TEXT("Domain"), TEXT("Output"), TEXT("Domain"));
	Layout.Link(TEXT("Flatten"), TEXT("HeightField"), TEXT("Output"), TEXT("HeightField"));
	Layout.Link(TEXT("AreaLevel"), TEXT("Regions"), TEXT("Output"), TEXT("Regions"));
	Layout.Link(TEXT("Tunnels"), TEXT("Paths"), TEXT("Output"), TEXT("Paths"));
	Layout.Link(TEXT("POIAnchors"), TEXT("POIs"), TEXT("Output"), TEXT("POIs"));
	Layout.Link(TEXT("Portals"), TEXT("Portals"), TEXT("Output"), TEXT("Portals"));
	Layout.Link(TEXT("Arrivals"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("POIAnchors"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("Camps"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("Lights"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("Exclusion"), TEXT("Mask"), TEXT("Output"), TEXT("Masks"));
	Layout.Link(TEXT("Reachable"), TEXT("Mask"), TEXT("Output"), TEXT("Masks"));

	Layout.Finish({ TEXT("Cave: chambers, portals, POIs, tunnels"), TEXT("Floor"), TEXT("Anchors, masks and validation") },
		{ FLinearColor(0.3f, 0.22f, 0.15f), FLinearColor(0.25f, 0.25f, 0.25f), FLinearColor(0.4f, 0.15f, 0.15f) });

	// --- Exposed parameters ------------------------------------------------------------------------------------------
	B.Bind(TEXT("Bounds"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_Bounds, SizeX), TEXT("MapSize"), 26000.0);
	B.Bind(TEXT("Bounds"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_Bounds, SizeY), TEXT("MapSize"), 26000.0);
	B.Bind(TEXT("SelectChambers"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_SelectN, Count), TEXT("ChamberCount"), 7.0);
	B.Bind(TEXT("Camps"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_ScatterAnchors, Count), TEXT("CampCount"), 3.0);
	B.Bind(TEXT("AreaLevel"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_AssignAreaLevel, BaseLevel), TEXT("AreaLevel"), 1.0);
	B.Bind(TEXT("Height"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_NoiseHeight, Amplitude), TEXT("HeightAmplitude"), 120.0);
	Graph->Parameters.Add(FMapForgeParameter(TEXT("MainExitCount"), 0.0)); // Read by the MainExit slot's CountParameter.
	Graph->Parameters.Add(FMapForgeParameter(TEXT("SideExitCount"), 0.0));  // Read by the Side slot's CountParameter.

	if (!B.bOk)
	{
		UE_LOG(LogMapForge, Error, TEXT("BuildCaveExampleGraph: some nodes or links could not be created."));
	}
	return B.bOk;
}

bool UMapForgeExampleLibrary::BuildCaveExampleTheme(UMapForgeTheme* Theme, UMaterialInterface* FloorMaterial, UMaterialInterface* WallMaterial,
	UStaticMesh* LightMesh, TSubclassOf<AActor> CampPrefab, UObject* CaveScatter)
{
	namespace Tag = MapForgeTags;

	if (!Theme)
	{
		return false;
	}
	Theme->Modify();
	Theme->Materials.Reset();
	Theme->MeshSets.Reset();
	Theme->Prefabs.Reset();
	Theme->ScatterGraphs.Reset();
	Theme->TerrainRegionLayers.Reset();

	FMapForgeThemeMaterial& Floor = Theme->Materials.AddDefaulted_GetRef();
	Floor.Tag = Tag::Theme_Terrain;
	Floor.Material = FloorMaterial;
	FMapForgeThemeMaterial& Wall = Theme->Materials.AddDefaulted_GetRef();
	Wall.Tag = Tag::Theme_CaveWall;
	Wall.Material = WallMaterial;

	if (LightMesh)
	{
		FMapForgeThemeMeshSet& Lights = Theme->MeshSets.AddDefaulted_GetRef();
		Lights.Tag = Tag::Theme_Light;
		Lights.Meshes.AddDefaulted_GetRef().Mesh = LightMesh;
	}
	if (CampPrefab.Get())
	{
		FMapForgeThemePrefabSet& Camp = Theme->Prefabs.AddDefaulted_GetRef();
		Camp.Tag = Tag::POI_Camp;
		Camp.Variants.AddDefaulted_GetRef().PrefabActor = CampPrefab.Get();
	}
	FMapForgeThemeScatterGraph& Scatter = Theme->ScatterGraphs.AddDefaulted_GetRef();
	Scatter.Tag = Tag::Theme_Scatter;
	Scatter.Graph = CaveScatter;
	return FloorMaterial && WallMaterial && CaveScatter;
}

bool UMapForgeExampleLibrary::ConfigureCaveMapType(UMapForgeMapType* MapType, UMapForgeGraph* Graph, UMapForgeTheme* Theme)
{
	if (!MapType)
	{
		return false;
	}
	MapType->Modify();
	MapType->Graph = Graph;
	MapType->Theme = Theme;
	MapType->ResetToDefaultRealizers();

	// No rivers, roads or cliffs in a cave: the tunnels are floor, the walls are the Cave Walls realizer.
	MapType->Realizers.RemoveAll([](const UMapForgeRealizer* R)
	{
		return !R || R->IsA<UMapForgeRealizer_Water>() || R->IsA<UMapForgeRealizer_PathSurface>() || R->IsA<UMapForgeRealizer_Cliffs>();
	});
	const EObjectFlags Flags = MapType->GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional;
	UMapForgeRealizer_CaveWalls* Walls = NewObject<UMapForgeRealizer_CaveWalls>(MapType, NAME_None, Flags);
	Walls->Ceiling = EMapForgeCaveCeiling::ShadowOnly;
	const int32 AfterTerrain = MapType->Realizers.IndexOfByPredicate([](const UMapForgeRealizer* R) { return R->IsA<UMapForgeRealizer_Terrain>(); }) + 1;
	MapType->Realizers.Insert(Walls, AfterTerrain);
	MapType->Realizers.Add(NewObject<UMapForgeRealizer_AnchorLights>(MapType, NAME_None, Flags));
	return Graph && Theme;
}

// ---------------------------------------------------------------------------------------------------------------------
// The room-kit crypt

namespace UE::MapForge::Examples
{
	enum class ESide : uint8 { PosX, NegX, PosY, NegY };

	/** Rectangle module centred on the origin with doorways in the middle of the given sides. */
	void MakeRectModule(UMapForgeRoomModule& Module, double SizeX, double SizeY, std::initializer_list<ESide> Doors)
	{
		const double HX = SizeX * 0.5;
		const double HY = SizeY * 0.5;
		Module.Footprint = { FVector2D(-HX, -HY), FVector2D(HX, -HY), FVector2D(HX, HY), FVector2D(-HX, HY) };
		Module.Sockets.Reset();
		for (const ESide Side : Doors)
		{
			FMapForgeRoomSocket& Socket = Module.Sockets.AddDefaulted_GetRef();
			Socket.SizeTag = MapForgeTags::Socket_Door;
			Socket.Width = 300.f;
			switch (Side)
			{
			case ESide::PosX: Socket.Name = TEXT("East"); Socket.Location = FVector2D(HX, 0.0); Socket.Yaw = 0.f; break;
			case ESide::NegX: Socket.Name = TEXT("West"); Socket.Location = FVector2D(-HX, 0.0); Socket.Yaw = 180.f; break;
			case ESide::PosY: Socket.Name = TEXT("North"); Socket.Location = FVector2D(0.0, HY); Socket.Yaw = 90.f; break;
			case ESide::NegY: Socket.Name = TEXT("South"); Socket.Location = FVector2D(0.0, -HY); Socket.Yaw = 270.f; break;
			}
		}
	}

	void AddMarker(UMapForgeRoomModule& Module, const TCHAR* Name, const FGameplayTag& Tag, const FVector2D& Location, float Radius, float Chance = 1.f)
	{
		FMapForgeRoomMarker& Marker = Module.Markers.AddDefaulted_GetRef();
		Marker.Name = Name;
		Marker.Tag = Tag;
		Marker.Location = Location;
		Marker.Radius = Radius;
		Marker.Chance = Chance;
	}
}

bool UMapForgeExampleLibrary::BuildCryptExampleModule(UMapForgeRoomModule* Module, EMapForgeExampleRoom Room, TSubclassOf<AActor> Prefab)
{
	using namespace UE::MapForge::Examples;
	namespace Tag = MapForgeTags;

	if (!Module)
	{
		return false;
	}
	Module->Modify();
	Module->Tags.Reset();
	Module->Markers.Reset();
	Module->WallThickness = 50.f;
	Module->Weight = 1.f;
	Module->MaxCount = 0;
	Module->ThemeKey = FGameplayTag();
	Module->Prefab = Prefab.Get();
	const std::initializer_list<ESide> All = { ESide::PosX, ESide::NegX, ESide::PosY, ESide::NegY };
	switch (Room)
	{
	case EMapForgeExampleRoom::EntryHall:
		MakeRectModule(*Module, 1200.0, 1200.0, All);
		Module->Tags.AddTag(Tag::Room_Entry);
		break;
	case EMapForgeExampleRoom::Chamber:
		MakeRectModule(*Module, 1400.0, 1400.0, All);
		Module->Tags.AddTag(Tag::Room_Chamber);
		AddMarker(*Module, TEXT("Camp"), Tag::Anchor_EnemyCamp, FVector2D(250.0, 250.0), 300.f);
		break;
	case EMapForgeExampleRoom::PillaredHall:
		MakeRectModule(*Module, 1800.0, 1200.0, All);
		Module->Tags.AddTag(Tag::Room_Chamber);
		Module->Weight = 0.7f;
		AddMarker(*Module, TEXT("Camp"), Tag::Anchor_EnemyCamp, FVector2D(0.0, 0.0), 300.f, 0.5f);
		break;
	case EMapForgeExampleRoom::CorridorStraight:
		MakeRectModule(*Module, 1200.0, 400.0, { ESide::PosX, ESide::NegX });
		Module->Tags.AddTag(Tag::Room_Corridor);
		break;
	case EMapForgeExampleRoom::CorridorCorner:
		MakeRectModule(*Module, 600.0, 600.0, { ESide::NegX, ESide::PosY });
		Module->Tags.AddTag(Tag::Room_Corridor);
		Module->Weight = 0.7f;
		break;
	case EMapForgeExampleRoom::CorridorT:
		MakeRectModule(*Module, 600.0, 600.0, { ESide::NegX, ESide::PosY, ESide::NegY });
		Module->Tags.AddTag(Tag::Room_Corridor);
		Module->Weight = 0.4f;
		break;
	case EMapForgeExampleRoom::BossHall:
		MakeRectModule(*Module, 2200.0, 2200.0, { ESide::NegX, ESide::PosX });
		Module->Tags.AddTag(Tag::Room_Boss);
		AddMarker(*Module, TEXT("Arena"), Tag::Anchor_BossArena, FVector2D(0.0, 0.0), 800.f);
		break;
	case EMapForgeExampleRoom::TreasureRoom:
		MakeRectModule(*Module, 800.0, 800.0, { ESide::NegX });
		Module->Tags.AddTag(Tag::Room_Treasure);
		Module->Tags.AddTag(Tag::Room_DeadEnd);
		Module->Weight = 0.3f;
		AddMarker(*Module, TEXT("Chest"), Tag::Anchor_Chest, FVector2D(150.0, 0.0), 150.f);
		break;
	case EMapForgeExampleRoom::DeadEnd:
		MakeRectModule(*Module, 600.0, 600.0, { ESide::NegX });
		Module->Tags.AddTag(Tag::Room_DeadEnd);
		break;
	case EMapForgeExampleRoom::ExitStairs:
		MakeRectModule(*Module, 1000.0, 1000.0, { ESide::NegX, ESide::PosX });
		Module->Tags.AddTag(Tag::Room_Exit);
		break;
	}
	TArray<FText> Errors;
	TArray<FText> Warnings;
	Module->ValidateModule(Errors, Warnings);
	for (const FText& E : Errors)
	{
		UE_LOG(LogMapForge, Error, TEXT("BuildCryptExampleModule: %s"), *E.ToString());
	}
	return Errors.IsEmpty();
}

bool UMapForgeExampleLibrary::BuildCryptExampleKit(UMapForgeRoomKit* Kit, const TArray<UMapForgeRoomModule*>& Modules, TSubclassOf<AActor> WallCap, TSubclassOf<AActor> Door)
{
	if (!Kit)
	{
		return false;
	}
	Kit->Modify();
	Kit->Modules.Reset();
	for (UMapForgeRoomModule* Module : Modules)
	{
		if (Module)
		{
			Kit->Modules.Add(Module);
		}
	}
	Kit->Caps.Reset();
	FMapForgeRoomCap& Cap = Kit->Caps.AddDefaulted_GetRef();
	Cap.SizeTag = MapForgeTags::Socket_Door;
	Cap.WallCap = WallCap.Get();
	Cap.Door = Door.Get();
	return !Kit->Modules.IsEmpty() && WallCap.Get();
}

bool UMapForgeExampleLibrary::BuildCryptExampleGraph(UMapForgeGraph* Graph, UMapForgeRoomKit* Kit, bool bEditorLayout)
{
	using namespace UE::MapForge::Examples;
	namespace Tag = MapForgeTags;

	if (!Graph)
	{
		return false;
	}
	Graph->Modify();
	Graph->Nodes.Reset();
	Graph->Links.Reset();
	Graph->Parameters.Reset();
	Graph->Comments.Reset();
	FGraphBuilder B(*Graph);
	FBusLayout Layout(*Graph, B, bEditorLayout);

	// --- Rooms ---------------------------------------------------------------------------------------------------------
	if (UMapForgeNode_RoomGrammar* N = B.Add<UMapForgeNode_RoomGrammar>(TEXT("Grammar")))
	{
		N->BranchCountMin = 1;
		N->BranchLengthMax = 2;
		N->DeadEndCountMin = 1;
		N->DeadEndCountMax = 2;
		N->CorridorChance = 0.5f;
	}
	if (UMapForgeNode_PlaceRoomModules* N = B.Add<UMapForgeNode_PlaceRoomModules>(TEXT("Place")))
	{
		N->Kit = Kit;
		// A torch in every room but the corridors and dead ends.
		FMapForgeRoomAnchorRule& Light = N->AnchorRules.AddDefaulted_GetRef();
		Light.Tag = Tag::Anchor_Light;
		Light.ExcludedRoomTags.AddTag(Tag::Room_Corridor);
		Light.ExcludedRoomTags.AddTag(Tag::Room_DeadEnd);
		Light.Radius = 100.f;
	}

	// --- Anchors and validation ----------------------------------------------------------------------------------------
	B.Add<UMapForgeNode_AssignAreaLevel>(TEXT("AreaLevel"));
	if (UMapForgeNode_PlayerStart* N = B.Add<UMapForgeNode_PlayerStart>(TEXT("Arrivals")))
	{
		N->ArrivalDistance = 250.f;
		N->ArrivalRadius = 100.f;
		N->PlayerStartSpacing = 150.f;
	}
	if (UMapForgeNode_RequireReachable* N = B.Add<UMapForgeNode_RequireReachable>(TEXT("Reachable")))
	{
		N->CellSize = 50.f; // Doorways are 3 m wide.
		N->TargetTolerance = 250.f;
	}
	if (UMapForgeNode_RequireCount* N = B.Add<UMapForgeNode_RequireCount>(TEXT("Counts")))
	{
		FMapForgeCountRule& Entry = N->Rules.AddDefaulted_GetRef();
		Entry.Element = EMapForgeElementType::Portal;
		Entry.PortalKeyPrefix = TEXT("Entry");
		Entry.Min = 1;
		Entry.Max = 1;
		FMapForgeCountRule& Camps = N->Rules.AddDefaulted_GetRef();
		Camps.Element = EMapForgeElementType::Anchor;
		Camps.Tag = Tag::Anchor_EnemyCamp;
		Camps.Min = 2;
		FMapForgeCountRule& Lights = N->Rules.AddDefaulted_GetRef();
		Lights.Element = EMapForgeElementType::Anchor;
		Lights.Tag = Tag::Anchor_Light;
		Lights.Min = 4;
	}
	B.Add<UMapForgeNode_LayoutOutput>(TEXT("Output"));

	// --- Editor layout -------------------------------------------------------------------------------------------------
	enum EBand : int32 { Rooms, Anchors };
	Layout.Place(TEXT("Grammar"), Rooms, 0);
	Layout.Place(TEXT("Place"), Rooms, 1);
	Layout.Place(TEXT("AreaLevel"), Anchors, 2);
	Layout.Place(TEXT("Arrivals"), Anchors, 2, 1);
	Layout.Place(TEXT("Reachable"), Anchors, 3);
	Layout.Place(TEXT("Counts"), Anchors, 3, 1);
	Layout.Place(TEXT("Output"), Rooms, 4);

	// --- Links ---------------------------------------------------------------------------------------------------------
	Layout.Link(TEXT("Grammar"), TEXT("RoomGraph"), TEXT("Place"), TEXT("RoomGraph"));

	Layout.Link(TEXT("Place"), TEXT("Portals"), TEXT("AreaLevel"), TEXT("Portals"));
	Layout.Link(TEXT("Place"), TEXT("Regions"), TEXT("AreaLevel"), TEXT("Regions"));
	Layout.Link(TEXT("Place"), TEXT("Anchors"), TEXT("AreaLevel"), TEXT("Anchors"));
	Layout.Link(TEXT("Place"), TEXT("Portals"), TEXT("Arrivals"), TEXT("Portals"));
	Layout.Link(TEXT("Place"), TEXT("Domain"), TEXT("Arrivals"), TEXT("Domain"));
	Layout.Link(TEXT("Place"), TEXT("Domain"), TEXT("Reachable"), TEXT("Domain"));
	Layout.Link(TEXT("Place"), TEXT("Portals"), TEXT("Reachable"), TEXT("Portals"));
	Layout.Link(TEXT("Place"), TEXT("HeightField"), TEXT("Reachable"), TEXT("HeightField"));
	Layout.Link(TEXT("Place"), TEXT("Portals"), TEXT("Counts"), TEXT("Portals"));
	Layout.Link(TEXT("AreaLevel"), TEXT("Anchors"), TEXT("Counts"), TEXT("Anchors"));

	// The WallSDF mask reaches the layout through the Domain (Layout Output adds it).
	Layout.Link(TEXT("Place"), TEXT("RoomGraph"), TEXT("Output"), TEXT("RoomGraph"));
	Layout.Link(TEXT("Place"), TEXT("Domain"), TEXT("Output"), TEXT("Domain"));
	Layout.Link(TEXT("Place"), TEXT("HeightField"), TEXT("Output"), TEXT("HeightField"));
	Layout.Link(TEXT("Place"), TEXT("Portals"), TEXT("Output"), TEXT("Portals"));
	Layout.Link(TEXT("AreaLevel"), TEXT("Regions"), TEXT("Output"), TEXT("Regions"));
	Layout.Link(TEXT("AreaLevel"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("Arrivals"), TEXT("Anchors"), TEXT("Output"), TEXT("Anchors"));
	Layout.Link(TEXT("Place"), TEXT("Walkable"), TEXT("Output"), TEXT("Masks"));
	Layout.Link(TEXT("Reachable"), TEXT("Mask"), TEXT("Output"), TEXT("Masks"));

	Layout.Finish({ TEXT("Rooms: grammar and module placement"), TEXT("Anchors and validation") },
		{ FLinearColor(0.3f, 0.25f, 0.2f), FLinearColor(0.4f, 0.15f, 0.15f) });

	// --- Exposed parameters ------------------------------------------------------------------------------------------
	B.Bind(TEXT("AreaLevel"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_AssignAreaLevel, BaseLevel), TEXT("AreaLevel"), 2.0);
	B.Bind(TEXT("Grammar"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_RoomGrammar, MainPathMin), TEXT("MainPathMin"), 5.0);
	B.Bind(TEXT("Grammar"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_RoomGrammar, MainPathMax), TEXT("MainPathMax"), 7.0);
	B.Bind(TEXT("Grammar"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_RoomGrammar, BranchCountMax), TEXT("BranchCountMax"), 2.0);
	B.Bind(TEXT("Grammar"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_RoomGrammar, MainExitCount), TEXT("MainExitCount"), 1.0);
	B.Bind(TEXT("Grammar"), GET_MEMBER_NAME_CHECKED(UMapForgeNode_RoomGrammar, SideExitCount), TEXT("SideExitCount"), 0.0);

	if (!B.bOk)
	{
		UE_LOG(LogMapForge, Error, TEXT("BuildCryptExampleGraph: some nodes or links could not be created."));
	}
	return B.bOk && Kit;
}

bool UMapForgeExampleLibrary::BuildCryptExampleTheme(UMapForgeTheme* Theme, UStaticMesh* LightMesh)
{
	if (!Theme)
	{
		return false;
	}
	Theme->Modify();
	Theme->Materials.Reset();
	Theme->MeshSets.Reset();
	Theme->Prefabs.Reset();
	Theme->ScatterGraphs.Reset();
	Theme->TerrainRegionLayers.Reset();
	if (LightMesh)
	{
		FMapForgeThemeMeshSet& Lights = Theme->MeshSets.AddDefaulted_GetRef();
		Lights.Tag = MapForgeTags::Theme_Light;
		Lights.Meshes.AddDefaulted_GetRef().Mesh = LightMesh;
	}
	return true;
}

bool UMapForgeExampleLibrary::ConfigureRoomKitMapType(UMapForgeMapType* MapType, UMapForgeGraph* Graph, UMapForgeTheme* Theme)
{
	if (!MapType)
	{
		return false;
	}
	MapType->Modify();
	MapType->Graph = Graph;
	MapType->Theme = Theme;
	MapType->ResetToDefaultRealizers();

	// The modules are floor and walls: no terrain, water, roads, cliffs, POI prefabs or outdoor scatter.
	MapType->Realizers.RemoveAll([](const UMapForgeRealizer* R)
	{
		return !R || R->IsA<UMapForgeRealizer_Terrain>() || R->IsA<UMapForgeRealizer_Water>() || R->IsA<UMapForgeRealizer_PathSurface>()
			|| R->IsA<UMapForgeRealizer_Cliffs>() || R->IsA<UMapForgeRealizer_Prefabs>() || R->GetClass()->GetName().Contains(TEXT("PCG"));
	});
	const EObjectFlags Flags = MapType->GetMaskedFlags(RF_PropagateToSubObjects) | RF_Transactional;
	MapType->Realizers.Insert(NewObject<UMapForgeRealizer_RoomKit>(MapType, NAME_None, Flags), 0);
	MapType->Realizers.Add(NewObject<UMapForgeRealizer_AnchorLights>(MapType, NAME_None, Flags));
	return Graph && Theme;
}
