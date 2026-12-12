#include "Nodes/MapForgeNodes_Rooms.h"

#include "Graph/MapForgeNodeContext.h"
#include "MapForgeGameplayTags.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Rooms/MapForgeRoomPlacement.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgeRaster.h"

// ---------------------------------------------------------------------------------------------------------------------
// Room Grammar

UMapForgeNode_RoomGrammar::UMapForgeNode_RoomGrammar()
{
	EntryRole = MapForgeTags::Room_Entry;
	ExitRole = MapForgeTags::Room_Exit;
	ChamberRole = MapForgeTags::Room_Chamber;
	CorridorRole = MapForgeTags::Room_Corridor;
	DeadEndRole = MapForgeTags::Room_DeadEnd;

	FMapForgeRoomSpecialRule& Boss = SpecialRooms.AddDefaulted_GetRef();
	Boss.Role = MapForgeTags::Room_Boss;
	Boss.ProgressMin = 0.6f;
	Boss.ProgressMax = 0.95f;
	FMapForgeRoomSpecialRule& Treasure = SpecialRooms.AddDefaulted_GetRef();
	Treasure.Role = MapForgeTags::Room_Treasure;
	Treasure.bOnBranch = true;
	Treasure.ProgressMin = 0.2f;
	Treasure.ProgressMax = 1.f;
}

void UMapForgeNode_RoomGrammar::GetPortalSlots(TArray<FMapForgePortalSlotInfo>& OutSlots) const
{
	auto Add = [&](const TCHAR* Key, int32 Count, FName CountProperty, bool bNumbered, const TCHAR* Placement)
	{
		FMapForgePortalSlotInfo& Info = OutSlots.AddDefaulted_GetRef();
		Info.Key = Key;
		Info.Count = Count;
		Info.CountParameter = CountProperty.IsNone() ? NAME_None : FindParameterBinding(CountProperty);
		Info.bAlwaysNumbered = bNumbered;
		Info.Placement = Placement;
		Info.SourceNode = GetNodeGuid();
		Info.SourceNodeTitle = GetNodeTitle();
	};
	Add(TEXT("Entry"), 1, NAME_None, false, TEXT("in the entry room"));
	Add(TEXT("MainExit"), FMath::Clamp(MainExitCount, 0, 1), GET_MEMBER_NAME_CHECKED(ThisClass, MainExitCount), false, TEXT("in the last room of the main path"));
	Add(TEXT("Side"), SideExitCount, GET_MEMBER_NAME_CHECKED(ThisClass, SideExitCount), true, TEXT("at branch ends"));
}

void UMapForgeNode_RoomGrammar::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddOutput(TEXT("RoomGraph"), EMapForgeDataType::RoomGraph);
}

EMapForgeNodeResult UMapForgeNode_RoomGrammar::Execute(FMapForgeNodeContext& Ctx) const
{
	const int32 MainMin = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MainPathMin), MainPathMin), 1, 64);
	const int32 MainMax = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MainPathMax), MainPathMax), MainMin, 64);
	const int32 BranchMin = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, BranchCountMin), BranchCountMin), 0, 32);
	const int32 BranchMax = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, BranchCountMax), BranchCountMax), BranchMin, 32);
	const int32 LengthMin = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, BranchLengthMin), BranchLengthMin), 1, 16);
	const int32 LengthMax = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, BranchLengthMax), BranchLengthMax), LengthMin, 16);
	const int32 DeadMin = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, DeadEndCountMin), DeadEndCountMin), 0, 32);
	const int32 DeadMax = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, DeadEndCountMax), DeadEndCountMax), DeadMin, 32);
	const int32 MaxAttach = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaxAttachmentsPerRoom), MaxAttachmentsPerRoom), 0, 8);
	const double Corridors = FMath::Clamp<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CorridorChance), CorridorChance), 0.0, 1.0);
	const bool bExit = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MainExitCount), MainExitCount) > 0;
	const int32 SideExits = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, SideExitCount), SideExitCount), 0, 8);
	if (!EntryRole.IsValid() || !ChamberRole.IsValid() || (bExit && !ExitRole.IsValid()) || (SideExits > 0 && !ExitRole.IsValid()))
	{
		Ctx.Error(TEXT("Set the Entry, Exit and Chamber roles."));
		return EMapForgeNodeResult::Error;
	}

	struct FPending
	{
		FGameplayTag Role;
		int32 Parent = INDEX_NONE;
		int32 MainPathIndex = INDEX_NONE;
		float Progress = 0.f;
		FName PortalKey;
		int32 Attachments = 0;
		bool bBranchTip = false;
	};
	TArray<FPending> Rooms;
	FRandomStream& Random = Ctx.GetRandom();

	// --- Main path ------------------------------------------------------------------------------------------------------
	const int32 Length = FMath::Max(Random.RandRange(MainMin, MainMax), bExit ? 2 : 1);
	for (int32 I = 0; I < Length; ++I)
	{
		FPending& Room = Rooms.AddDefaulted_GetRef();
		Room.Parent = I - 1;
		Room.MainPathIndex = I;
		Room.Progress = Length > 1 ? float(I) / float(Length - 1) : 0.f;
		Room.Role = I == 0 ? EntryRole : (I == Length - 1 && bExit ? ExitRole : ChamberRole);
		Room.PortalKey = I == 0 ? FName(TEXT("Entry")) : (I == Length - 1 && bExit ? FName(TEXT("MainExit")) : NAME_None);
	}

	auto Pick = [&Random](const TArray<int32>& Candidates) { return Candidates[Random.RandRange(0, Candidates.Num() - 1)]; };
	// Rooms new rooms may hang off: ordinary rooms and the entry, with attachments to spare.
	auto CanAttach = [&](const FPending& Room) { return Room.Attachments < MaxAttach && (Room.Role == ChamberRole || Room.Role == EntryRole); };
	auto AddBranch = [&](int32 Attach, int32 Rooms_)
	{
		++Rooms[Attach].Attachments;
		int32 Parent = Attach;
		const float Progress = Rooms[Attach].Progress;
		for (int32 K = 0; K < Rooms_; ++K)
		{
			FPending& Room = Rooms.AddDefaulted_GetRef();
			Room.Parent = Parent;
			Room.Progress = Progress;
			Room.Role = ChamberRole;
			Parent = Rooms.Num() - 1;
		}
		Rooms.Last().bBranchTip = true;
		return Rooms.Num() - 1;
	};
	auto MainAttachPoints = [&](float Min, float Max)
	{
		TArray<int32> Out;
		for (int32 I = 0; I < Rooms.Num(); ++I)
		{
			if (Rooms[I].MainPathIndex != INDEX_NONE && CanAttach(Rooms[I]) && Rooms[I].Progress >= Min - 1e-4f && Rooms[I].Progress <= Max + 1e-4f)
			{
				Out.Add(I);
			}
		}
		return Out;
	};

	// --- Special rooms on the main path ----------------------------------------------------------------------------------
	for (const FMapForgeRoomSpecialRule& Rule : SpecialRooms)
	{
		for (int32 C = 0; C < (Rule.bOnBranch ? 0 : Rule.Count); ++C)
		{
			TArray<int32> Candidates;
			for (int32 I = 1; I < Length; ++I)
			{
				if (Rooms[I].Role == ChamberRole && Rooms[I].Progress >= Rule.ProgressMin - 1e-4f && Rooms[I].Progress <= Rule.ProgressMax + 1e-4f)
				{
					Candidates.Add(I);
				}
			}
			if (Candidates.IsEmpty())
			{
				Ctx.Warning(FString::Printf(TEXT("No main-path room between %.2f and %.2f for %s (main path %d rooms)."), Rule.ProgressMin, Rule.ProgressMax, *Rule.Role.ToString(), Length));
				return EMapForgeNodeResult::Fail;
			}
			Rooms[Pick(Candidates)].Role = Rule.Role;
		}
	}

	// --- Branches ---------------------------------------------------------------------------------------------------------
	const int32 NumBranches = Random.RandRange(BranchMin, BranchMax);
	int32 BranchesMade = 0;
	for (int32 B = 0; B < NumBranches; ++B)
	{
		const TArray<int32> Candidates = MainAttachPoints(0.f, 1.f);
		const int32 BranchLength = Random.RandRange(LengthMin, LengthMax);
		if (Candidates.IsEmpty())
		{
			break;
		}
		AddBranch(Pick(Candidates), BranchLength);
		++BranchesMade;
	}

	// --- Special rooms at branch ends -------------------------------------------------------------------------------------
	for (const FMapForgeRoomSpecialRule& Rule : SpecialRooms)
	{
		for (int32 C = 0; C < (Rule.bOnBranch ? Rule.Count : 0); ++C)
		{
			TArray<int32> Tips;
			for (int32 I = 0; I < Rooms.Num(); ++I)
			{
				if (Rooms[I].bBranchTip && Rooms[I].Role == ChamberRole && Rooms[I].Attachments == 0
					&& Rooms[I].Progress >= Rule.ProgressMin - 1e-4f && Rooms[I].Progress <= Rule.ProgressMax + 1e-4f)
				{
					Tips.Add(I);
				}
			}
			int32 Tip = INDEX_NONE;
			if (!Tips.IsEmpty())
			{
				Tip = Pick(Tips);
			}
			else if (const TArray<int32> Attach = MainAttachPoints(Rule.ProgressMin, Rule.ProgressMax); !Attach.IsEmpty())
			{
				Tip = AddBranch(Pick(Attach), 1);
			}
			else
			{
				Ctx.Warning(FString::Printf(TEXT("No branch end or free room between %.2f and %.2f for %s."), Rule.ProgressMin, Rule.ProgressMax, *Rule.Role.ToString()));
				return EMapForgeNodeResult::Fail;
			}
			Rooms[Tip].Role = Rule.Role;
		}
	}

	// --- Side exits at branch ends ----------------------------------------------------------------------------------------
	for (int32 S = 0; S < SideExits; ++S)
	{
		TArray<int32> Tips;
		for (int32 I = 0; I < Rooms.Num(); ++I)
		{
			if (Rooms[I].bBranchTip && Rooms[I].Role == ChamberRole && Rooms[I].Attachments == 0)
			{
				Tips.Add(I);
			}
		}
		int32 Tip = INDEX_NONE;
		if (!Tips.IsEmpty())
		{
			Tip = Pick(Tips);
		}
		else if (const TArray<int32> Attach = MainAttachPoints(0.f, 1.f); !Attach.IsEmpty())
		{
			Tip = AddBranch(Pick(Attach), 1);
		}
		else
		{
			Ctx.Warning(TEXT("No room left to hang a side exit off (raise MaxAttachmentsPerRoom or the main path length)."));
			return EMapForgeNodeResult::Fail;
		}
		Rooms[Tip].Role = ExitRole;
		Rooms[Tip].PortalKey = FName(*FString::Printf(TEXT("Side%d"), S));
	}

	// --- Dead ends ----------------------------------------------------------------------------------------------------------
	const int32 NumDeadEnds = DeadEndRole.IsValid() ? Random.RandRange(DeadMin, DeadMax) : 0;
	int32 DeadEndsMade = 0;
	for (int32 D = 0; D < NumDeadEnds; ++D)
	{
		TArray<int32> Candidates;
		for (int32 I = 0; I < Rooms.Num(); ++I)
		{
			if (CanAttach(Rooms[I]))
			{
				Candidates.Add(I);
			}
		}
		if (Candidates.IsEmpty())
		{
			break;
		}
		const int32 Attach = Pick(Candidates);
		++Rooms[Attach].Attachments;
		FPending& Room = Rooms.AddDefaulted_GetRef();
		Room.Parent = Attach;
		Room.Progress = Rooms[Attach].Progress;
		Room.Role = DeadEndRole;
		++DeadEndsMade;
	}

	// --- Emit in tree order, with corridors between connected rooms ---------------------------------------------------------
	TSharedRef<FMapForgeRoomGraphData> Out = MakeShared<FMapForgeRoomGraphData>();
	FMapRoomGraph& Graph = Out->RoomGraph;
	TArray<int32> FinalIndex;
	FinalIndex.Init(INDEX_NONE, Rooms.Num());
	int32 NumCorridors = 0;
	auto Emit = [&](const FGameplayTag& Role, int32 Parent, int32 MainPathIndex, float Progress, FName PortalKey)
	{
		FMapRoomPlacement& Room = Graph.Rooms.AddDefaulted_GetRef();
		const int32 Index = Graph.Rooms.Num() - 1;
		Room.Id = Ctx.MakeId(Index);
		Room.Role = Role;
		Room.Parent = Parent;
		Room.MainPathIndex = MainPathIndex;
		Room.Progress = Progress;
		Room.PortalKey = PortalKey;
		if (Parent != INDEX_NONE)
		{
			FMapRoomConnection& C = Graph.Connections.AddDefaulted_GetRef();
			C.RoomA = Parent;
			C.RoomB = Index;
		}
		return Index;
	};
	for (int32 K = 0; K < Rooms.Num(); ++K)
	{
		const FPending& Room = Rooms[K];
		int32 Parent = Room.Parent != INDEX_NONE ? FinalIndex[Room.Parent] : INDEX_NONE;
		check(Room.Parent == INDEX_NONE || Parent != INDEX_NONE);
		const float Roll = Room.Parent != INDEX_NONE ? Random.GetFraction() : 1.f;
		if (CorridorRole.IsValid() && Roll < Corridors)
		{
			Parent = Emit(CorridorRole, Parent, INDEX_NONE, 0.5f * (Rooms[Room.Parent].Progress + Room.Progress), NAME_None);
			++NumCorridors;
		}
		FinalIndex[K] = Emit(Room.Role, Parent, Room.MainPathIndex, Room.Progress, Room.PortalKey);
	}

	Ctx.Info(FString::Printf(TEXT("Main path %d rooms, %d branch(es), %d dead end(s), %d side exit(s), %d corridor(s): %d rooms."),
		Length, BranchesMade, DeadEndsMade, SideExits, NumCorridors, Graph.Rooms.Num()));
	Ctx.SetOutput(TEXT("RoomGraph"), Out);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Place Room Modules

namespace UE::MapForge::RoomNodes
{
	constexpr float MaxSdf = 3000.f;

	/** Signed distance (cm) from a binary open mask: negative on open samples, positive elsewhere, clamped. */
	TArray<float> SignedDistance(const FMapForgeGrid& Grid, const TArray<uint8>& Open)
	{
		TArray<uint8> Solid;
		Solid.SetNumUninitialized(Grid.Num());
		bool bAnyOpen = false;
		bool bAnySolid = false;
		for (int32 I = 0; I < Grid.Num(); ++I)
		{
			Solid[I] = Open[I] ? 0 : 1;
			bAnyOpen |= Open[I] != 0;
			bAnySolid |= Solid[I] != 0;
		}
		TArray<float> Out;
		if (!bAnyOpen || !bAnySolid)
		{
			Out.Init(bAnyOpen ? -MaxSdf : MaxSdf, Grid.Num());
			return Out;
		}
		const TArray<float> ToSolid = Raster::DistanceTransform(Grid, Solid);
		const TArray<float> ToOpen = Raster::DistanceTransform(Grid, Open);
		const float Half = float(Grid.CellSize * 0.5);
		Out.SetNumUninitialized(Grid.Num());
		for (int32 I = 0; I < Grid.Num(); ++I)
		{
			Out[I] = FMath::Clamp(Open[I] ? -(ToSolid[I] - Half) : (ToOpen[I] - Half), -MaxSdf, MaxSdf);
		}
		return Out;
	}
}

UMapForgeNode_PlaceRoomModules::UMapForgeNode_PlaceRoomModules()
{
	FallbackRole = MapForgeTags::Room_Chamber;
	PortalKind = MapForgeTags::Portal_Door;
	RegionTags.AddTag(MapForgeTags::Region_Room);
}

void UMapForgeNode_PlaceRoomModules::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("RoomGraph"), EMapForgeDataType::RoomGraph);
	Pins.AddOutput(TEXT("RoomGraph"), EMapForgeDataType::RoomGraph);
	Pins.AddOutput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddOutput(TEXT("Regions"), EMapForgeDataType::Regions);
	Pins.AddOutput(TEXT("Portals"), EMapForgeDataType::Portals);
	Pins.AddOutput(TEXT("Anchors"), EMapForgeDataType::Anchors);
	Pins.AddOutput(TEXT("HeightField"), EMapForgeDataType::HeightField);
	Pins.AddOutput(TEXT("Walkable"), EMapForgeDataType::Mask);
}

void UMapForgeNode_PlaceRoomModules::SnapshotReferencedAssets(FString& OutVersion, TArray<FString>& OutErrors, TArray<FString>& OutWarnings)
{
	KitData.Reset();
	if (!Kit)
	{
		OutErrors.Add(TEXT("No room kit: set Kit."));
		return;
	}
	TSharedRef<UE::MapForge::Rooms::FKitData> Data = MakeShared<UE::MapForge::Rooms::FKitData>();
	if (!UE::MapForge::Rooms::SnapshotKit(*Kit, *Data, OutErrors, OutWarnings))
	{
		OutErrors.Add(FString::Printf(TEXT("Room kit %s has no usable module."), *Kit->GetName()));
		return;
	}
	OutVersion = Data->ToVersionString();
	KitData = Data;
}

EMapForgeNodeResult UMapForgeNode_PlaceRoomModules::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::Rooms;

	const TSharedPtr<const FMapForgeRoomGraphData> Abstract = Ctx.GetInput<FMapForgeRoomGraphData>(TEXT("RoomGraph"));
	if (!Abstract || Abstract->RoomGraph.IsEmpty())
	{
		Ctx.Error(TEXT("Missing or empty RoomGraph (connect a Room Grammar)."));
		return EMapForgeNodeResult::Error;
	}
	if (!KitData.IsValid())
	{
		Ctx.Error(TEXT("No room kit (set Kit; it is read when the graph compiles)."));
		return EMapForgeNodeResult::Error;
	}
	const FKitData& KitRef = *KitData;

	FPlaceSettings Settings;
	Settings.MaxSteps = FMath::Max(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaxSteps), MaxSteps), 1);
	Settings.MaxSize = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaxSize), MaxSize), 0.0);
	Settings.FallbackTag = FallbackRole;
	const double Pad = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Margin), Margin), 0.0);
	const double Cell = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CellSize), CellSize), 10.0);
	const double Inset = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, PortalInset), PortalInset), 0.0);

	FRandomStream& Random = Ctx.GetRandom();
	TSharedRef<FMapForgeRoomGraphData> OutGraph = MakeShared<FMapForgeRoomGraphData>();
	FMapRoomGraph& Placed = OutGraph->RoomGraph;
	FPlaceStats Stats;
	FString Message;
	switch (PlaceRooms(Abstract->RoomGraph, KitRef, Settings, Random, Placed, Stats, Message))
	{
	case EPlaceResult::Fail:
		Ctx.Warning(Message);
		return EMapForgeNodeResult::Fail;
	case EPlaceResult::Error:
		Ctx.Error(Message);
		return EMapForgeNodeResult::Error;
	default:
		break;
	}

	// Centre the dungeon on the origin (whole metres, so a grid-aligned kit stays on the grid).
	const int32 NumRooms = Placed.Rooms.Num();
	TArray<const FModuleData*> Modules;
	FBox2D RoomBox(ForceInit);
	for (const FMapRoomPlacement& Room : Placed.Rooms)
	{
		Modules.Add(FindModule(KitRef, Room.Module));
		RoomBox += Geometry::PolygonBounds(TransformPolygon(Modules.Last()->Footprint, FPose::FromTransform(Room.Transform)));
	}
	const FVector2D Shift(-FMath::RoundToDouble(RoomBox.GetCenter().X / 100.0) * 100.0, -FMath::RoundToDouble(RoomBox.GetCenter().Y / 100.0) * 100.0);
	TArray<FPose> Poses;
	TArray<TArray<FVector2D>> Polygons;
	for (FMapRoomPlacement& Room : Placed.Rooms)
	{
		Room.Transform.AddToTranslation(FVector(Shift.X, Shift.Y, 0.0));
		Poses.Add(FPose::FromTransform(Room.Transform));
		Polygons.Add(TransformPolygon(Modules[Poses.Num() - 1]->Footprint, Poses.Last()));
	}
	RoomBox = RoomBox.ShiftBy(Shift);
	const FBox2D Bounds = RoomBox.ExpandBy(Pad);

	// --- Regions: one per room --------------------------------------------------------------------------------------------
	TSharedRef<FMapForgeRegionsData> OutRegions = MakeShared<FMapForgeRegionsData>();
	for (int32 R = 0; R < NumRooms; ++R)
	{
		FMapRegion& Region = OutRegions->Regions.AddDefaulted_GetRef();
		Region.Id = Ctx.MakeId(R, /*Salt*/ 1);
		Region.Polygon = Polygons[R];
		Region.Tags = RegionTags;
		Region.Tags.AppendTags(Modules[R]->Tags);
		if (Placed.Rooms[R].Role.IsValid())
		{
			Region.Tags.AddTag(Placed.Rooms[R].Role);
		}
	}

	// --- Portals: in front of the portal socket, facing into the room -----------------------------------------------------
	TSharedRef<FMapForgePortalsData> OutPortals = MakeShared<FMapForgePortalsData>();
	for (int32 R = 0; R < NumRooms; ++R)
	{
		const FMapRoomPlacement& Room = Placed.Rooms[R];
		if (Room.PortalKey.IsNone())
		{
			continue;
		}
		FVector2D Door, Out;
		GetSocketPose(*Modules[R], Room.Transform, Room.PortalSocket, Door, Out);
		FMapPortal& Portal = OutPortals->Portals.AddDefaulted_GetRef();
		Portal.Id = Ctx.MakeId(R, /*Salt*/ 2);
		Portal.Key = Room.PortalKey;
		Portal.Kind = PortalKind;
		Portal.Transform = NodeUtil::MakePlanarTransform(Door - Out * Inset, -Out);
	}

	// --- Anchors: module markers, then the rules ----------------------------------------------------------------------------
	TSharedRef<FMapForgeAnchorsData> OutAnchors = MakeShared<FMapForgeAnchorsData>();
	int32 NumSkippedMarkers = 0;
	for (int32 R = 0; R < NumRooms; ++R)
	{
		const FModuleData& Module = *Modules[R];
		for (int32 M = 0; M < Module.Markers.Num(); ++M)
		{
			const FMapForgeRoomMarker& Marker = Module.Markers[M];
			const float Roll = Random.GetFraction(); // Always drawn: the stream does not depend on the chances.
			if (!Marker.Tag.IsValid() || Roll >= Marker.Chance)
			{
				++NumSkippedMarkers;
				continue;
			}
			FMapAnchor& Anchor = OutAnchors->Anchors.AddDefaulted_GetRef();
			Anchor.Id = Ctx.MakeId(R * 1024 + M, /*Salt*/ 3);
			Anchor.Tag = Marker.Tag;
			const FVector2D Facing = Poses[R].TransformVector(FPose(FVector2D::ZeroVector, Marker.Yaw).TransformVector(FVector2D(1.0, 0.0)));
			Anchor.Transform = NodeUtil::MakePlanarTransform(Poses[R].TransformPoint(Marker.Location), Facing);
			Anchor.Radius = Marker.Radius;
			Anchor.Params = Marker.Params;
		}
	}
	for (int32 R = 0; R < NumRooms; ++R)
	{
		const FModuleData& Module = *Modules[R];
		FGameplayTagContainer RoomTags = Module.Tags;
		if (Placed.Rooms[R].Role.IsValid())
		{
			RoomTags.AddTag(Placed.Rooms[R].Role);
		}
		for (int32 K = 0; K < AnchorRules.Num(); ++K)
		{
			const FMapForgeRoomAnchorRule& Rule = AnchorRules[K];
			const float Roll = Random.GetFraction();
			if (!Rule.Tag.IsValid() || Roll >= Rule.Chance || !NodeUtil::PassesTagFilter(RoomTags, Rule.RoomTags, Rule.ExcludedRoomTags))
			{
				continue;
			}
			if (Rule.bSkipIfModuleHasMarker && Module.Markers.ContainsByPredicate([&Rule](const FMapForgeRoomMarker& M) { return M.Tag.MatchesTagExact(Rule.Tag); }))
			{
				continue;
			}
			FMapAnchor& Anchor = OutAnchors->Anchors.AddDefaulted_GetRef();
			Anchor.Id = Ctx.MakeId(R * 64 + K, /*Salt*/ 4);
			Anchor.Tag = Rule.Tag;
			Anchor.Transform = NodeUtil::MakePlanarTransform(Poses[R].TransformPoint(Module.Center), Poses[R].TransformVector(FVector2D(1.0, 0.0)));
			Anchor.Radius = Rule.Radius;
		}
	}

	// --- Walkable floor: footprints minus their walls, plus the doorways between connected rooms ----------------------------
	const FMapForgeGrid Grid = FMapForgeGrid::FromBounds(Bounds, Cell);
	if (int64(Grid.SizeX) * Grid.SizeY > 16ll * 1024 * 1024)
	{
		Ctx.Error(FString::Printf(TEXT("Walkable grid %d x %d is too large; increase CellSize."), Grid.SizeX, Grid.SizeY));
		return EMapForgeNodeResult::Error;
	}
	TArray<uint8> Open;
	Open.SetNumZeroed(Grid.Num());
	for (int32 R = 0; R < NumRooms; ++R)
	{
		const TArray<FVector2D>& Polygon = Polygons[R];
		const double Wall = Modules[R]->WallThickness;
		FIntPoint Min, Max;
		if (!Grid.CellRange(Geometry::PolygonBounds(Polygon), Min, Max))
		{
			continue;
		}
		for (int32 Y = Min.Y; Y <= Max.Y; ++Y)
		{
			for (int32 X = Min.X; X <= Max.X; ++X)
			{
				const FVector2D P = Grid.Position(X, Y);
				if (Geometry::IsPointInPolygon(Polygon, P) && Geometry::DistanceToPolyline(Polygon, P, /*bClosed*/ true) >= Wall)
				{
					Open[Grid.Index(X, Y)] = 1;
				}
			}
		}
	}
	for (const FMapRoomConnection& C : Placed.Connections)
	{
		FVector2D Door, Out;
		GetSocketPose(*Modules[C.RoomA], Placed.Rooms[C.RoomA].Transform, C.SocketA, Door, Out);
		const FVector2D Side(-Out.Y, Out.X);
		const double HalfWidth = 0.5 * FMath::Min(Modules[C.RoomA]->Sockets[C.SocketA].Width, Modules[C.RoomB]->Sockets[C.SocketB].Width) - 0.25 * Cell;
		const double IntoA = Modules[C.RoomA]->WallThickness + Cell;
		const double IntoB = Modules[C.RoomB]->WallThickness + Cell;
		const TArray<FVector2D> Doorway = {
			Door - Out * IntoA - Side * HalfWidth, Door + Out * IntoB - Side * HalfWidth,
			Door + Out * IntoB + Side * HalfWidth, Door - Out * IntoA + Side * HalfWidth };
		Raster::FillPolygon(Grid, Doorway, Open);
	}

	TSharedRef<FMapForgeDomainData> OutDomain = MakeShared<FMapForgeDomainData>();
	OutDomain->Bounds = Bounds;
	OutDomain->WallSDF = Raster::MakeMask(WallSDFMaskName, Grid, RoomNodes::SignedDistance(Grid, Open));

	TArray<float> WalkableValues;
	WalkableValues.SetNumUninitialized(Grid.Num());
	for (int32 I = 0; I < Grid.Num(); ++I) { WalkableValues[I] = Open[I] ? 1.f : 0.f; }
	TSharedRef<FMapForgeMaskData> OutWalkable = MakeShared<FMapForgeMaskData>();
	OutWalkable->Mask = Raster::MakeMask(WalkableMaskName, Grid, MoveTemp(WalkableValues));

	// --- Flat floor at Z = 0 ----------------------------------------------------------------------------------------------
	TSharedRef<FMapForgeHeightFieldData> OutHeight = MakeShared<FMapForgeHeightFieldData>();
	constexpr double HeightCell = 100.0;
	OutHeight->HeightField.Init(Bounds.Min, FMath::CeilToInt32(Bounds.GetSize().X / HeightCell) + 1, FMath::CeilToInt32(Bounds.GetSize().Y / HeightCell) + 1, HeightCell, 64);

	// --- Report ------------------------------------------------------------------------------------------------------------
	int32 NumCapped = 0;
	TArray<FGameplayTag> Uncapped;
	for (int32 R = 0; R < NumRooms; ++R)
	{
		for (int32 S = 0; S < Modules[R]->Sockets.Num(); ++S)
		{
			if (!Placed.Rooms[R].UsedSockets.Contains(S))
			{
				++NumCapped;
				if (!KitRef.CappedSizes.Contains(Modules[R]->Sockets[S].SizeTag))
				{
					Uncapped.AddUnique(Modules[R]->Sockets[S].SizeTag);
				}
			}
		}
		FMapForgeDebugShape Shape;
		Shape.Type = EMapForgeDebugShapeType::Polygon;
		Shape.Category = TEXT("Regions");
		Shape.Points = Polygons[R];
		Shape.Color = Placed.Rooms[R].Role.MatchesTag(MapForgeTags::Room_Corridor) ? FLinearColor(0.5f, 0.5f, 0.5f) : FLinearColor(0.9f, 0.7f, 0.3f);
		Shape.Size = 2.f;
		Ctx.AddDebugShape(MoveTemp(Shape));
	}
	for (const FGameplayTag& Size : Uncapped)
	{
		Ctx.Warning(FString::Printf(TEXT("The kit has no wall cap for socket size %s: unused sockets of that size stay open."), *Size.ToString()));
	}
	Ctx.Info(FString::Printf(TEXT("Placed %d rooms (%d connections, %d sockets to cap) in %d steps with %d backtracks; %d marker(s) rolled out."),
		NumRooms, Placed.Connections.Num(), NumCapped, Stats.Steps, Stats.Backtracks, NumSkippedMarkers));

	Ctx.SetOutput(TEXT("RoomGraph"), OutGraph);
	Ctx.SetOutput(TEXT("Domain"), OutDomain);
	Ctx.SetOutput(TEXT("Regions"), OutRegions);
	Ctx.SetOutput(TEXT("Portals"), OutPortals);
	Ctx.SetOutput(TEXT("Anchors"), OutAnchors);
	Ctx.SetOutput(TEXT("HeightField"), OutHeight);
	Ctx.SetOutput(TEXT("Walkable"), OutWalkable);
	return EMapForgeNodeResult::Success;
}
