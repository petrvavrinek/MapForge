#include "Nodes/MapForgeNode_LayoutOutput.h"

#include "Graph/MapForgeNodeContext.h"

namespace UE::MapForge::Private
{
	template <typename T>
	void SortById(TArray<T>& Items)
	{
		Items.StableSort([](const T& A, const T& B) { return A.Id < B.Id; });
	}

	template <typename T>
	bool HasDuplicateIds(const TArray<T>& SortedItems)
	{
		for (int32 Index = 1; Index < SortedItems.Num(); ++Index)
		{
			if (SortedItems[Index].Id == SortedItems[Index - 1].Id)
			{
				return true;
			}
		}
		return false;
	}
}

void UMapForgeNode_LayoutOutput::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddInput(TEXT("HeightField"), EMapForgeDataType::HeightField, /*bOptional*/ true);
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions, true, /*bMulti*/ true);
	Pins.AddInput(TEXT("Masks"), EMapForgeDataType::Mask, true, true);
	Pins.AddInput(TEXT("Paths"), EMapForgeDataType::Paths, true, true);
	Pins.AddInput(TEXT("POIs"), EMapForgeDataType::POIs, true, true);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, true, true);
	Pins.AddInput(TEXT("Anchors"), EMapForgeDataType::Anchors, true, true);
	Pins.AddInput(TEXT("RoomGraph"), EMapForgeDataType::RoomGraph, true);
	Pins.AddOutput(TEXT("Layout"), EMapForgeDataType::Layout);
}

EMapForgeNodeResult UMapForgeNode_LayoutOutput::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge::Private;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!Domain)
	{
		Ctx.Error(TEXT("Missing Domain."));
		return EMapForgeNodeResult::Error;
	}

	TSharedRef<FMapForgeLayoutData> Out = MakeShared<FMapForgeLayoutData>();
	FMapLayout& Layout = Out->Layout;
	Layout.Header.Bounds = Domain->Bounds;
	Layout.Header.Boundary = Domain->Boundary;

	if (const TSharedPtr<const FMapForgeHeightFieldData> HF = Ctx.GetInput<FMapForgeHeightFieldData>(TEXT("HeightField")))
	{
		Layout.HeightField = HF->HeightField;
	}

	for (const TSharedRef<const FMapForgeRegionsData>& In : Ctx.GetInputs<FMapForgeRegionsData>(TEXT("Regions"))) { Layout.Regions.Append(In->Regions); }
	for (const TSharedRef<const FMapForgePathsData>& In : Ctx.GetInputs<FMapForgePathsData>(TEXT("Paths"))) { Layout.Paths.Append(In->Paths); }
	for (const TSharedRef<const FMapForgePOIsData>& In : Ctx.GetInputs<FMapForgePOIsData>(TEXT("POIs"))) { Layout.POIs.Append(In->POIs); }
	for (const TSharedRef<const FMapForgePortalsData>& In : Ctx.GetInputs<FMapForgePortalsData>(TEXT("Portals"))) { Layout.Portals.Append(In->Portals); }
	for (const TSharedRef<const FMapForgeAnchorsData>& In : Ctx.GetInputs<FMapForgeAnchorsData>(TEXT("Anchors"))) { Layout.Anchors.Append(In->Anchors); }
	if (const TSharedPtr<const FMapForgeRoomGraphData> Rooms = Ctx.GetInput<FMapForgeRoomGraphData>(TEXT("RoomGraph")))
	{
		if (!Rooms->RoomGraph.IsEmpty() && !Rooms->RoomGraph.IsPlaced())
		{
			Ctx.Warning(TEXT("The room graph is abstract (no modules placed): connect the RoomGraph output of Place Room Modules."));
		}
		Layout.Rooms = Rooms->RoomGraph;
	}

	// Anchors, POIs and portals sit on the final ground (nodes upstream place them in 2D, before the last height edits).
	if (Layout.HeightField.IsValid())
	{
		auto Ground = [&Layout](FTransform& T)
		{
			FVector L = T.GetLocation();
			L.Z = Layout.HeightField.SampleHeight(FVector2D(L.X, L.Y));
			T.SetLocation(L);
		};
		for (FMapAnchor& A : Layout.Anchors) { Ground(A.Transform); }
		for (FMapPOI& P : Layout.POIs) { Ground(P.Transform); }
		for (FMapPortal& P : Layout.Portals) { Ground(P.Transform); }
	}

	for (const TSharedRef<const FMapForgeMaskData>& In : Ctx.GetInputs<FMapForgeMaskData>(TEXT("Masks")))
	{
		if (Layout.FindMask(In->Mask.Name))
		{
			Ctx.Warning(FString::Printf(TEXT("Mask '%s' is connected more than once; the first one is kept."), *In->Mask.Name.ToString()));
			continue;
		}
		Layout.Masks.Add(In->Mask);
	}
	// A cave domain always delivers its walls to the realizers (Cave Walls reads the WallSDF mask).
	if (Domain->HasWalls() && !Layout.FindMask(Domain->WallSDF.Name))
	{
		Layout.Masks.Add(Domain->WallSDF);
	}
	Layout.Masks.StableSort([](const FMapMask& A, const FMapMask& B) { return A.Name.LexicalLess(B.Name); });

	SortById(Layout.Regions);
	SortById(Layout.Paths);
	SortById(Layout.POIs);
	SortById(Layout.Portals);
	SortById(Layout.Anchors);

	if (HasDuplicateIds(Layout.Regions) || HasDuplicateIds(Layout.Paths) || HasDuplicateIds(Layout.POIs)
		|| HasDuplicateIds(Layout.Portals) || HasDuplicateIds(Layout.Anchors))
	{
		Ctx.Error(TEXT("Two elements share an id (the same producer output is probably linked twice)."));
		return EMapForgeNodeResult::Error;
	}

	Ctx.SetOutput(TEXT("Layout"), Out);
	return EMapForgeNodeResult::Success;
}
