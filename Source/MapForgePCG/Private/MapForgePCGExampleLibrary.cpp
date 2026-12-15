#include "MapForgePCGExampleLibrary.h"

#include "Elements/PCGDensityFilter.h"
#include "Elements/PCGDifferenceElement.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "Elements/PCGTransformPoints.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "MapForgePCGModule.h"
#include "MapForgePCGNodes.h"
#include "Materials/MaterialInterface.h"
#include "MeshSelectors/PCGMeshSelectorWeighted.h"
#include "PCGGraph.h"
#include "PCGNode.h"
#include "PCGPin.h"

namespace UE::MapForge::PCG::Examples
{
	class FBuilder
	{
	public:
		explicit FBuilder(UPCGGraph& InGraph) : Graph(InGraph) {}

		template <typename T>
		UPCGNode* Add(T*& OutSettings, int32 Column, int32 Row)
		{
			UPCGNode* Node = Graph.AddNodeOfType<T>(OutSettings);
			bOk &= Node != nullptr && OutSettings != nullptr;
#if WITH_EDITOR
			if (Node)
			{
				Node->SetNodePosition(Column * 320, Row * 260);
			}
#endif
			return Node;
		}

		void Edge(UPCGNode* From, FName FromPin, UPCGNode* To, FName ToPin)
		{
			bOk &= From && To && Graph.AddEdge(From, FromPin, To, ToPin) != nullptr;
		}

		void Edge(UPCGNode* From, UPCGNode* To)
		{
			Edge(From, PCGPinConstants::DefaultOutputLabel, To, PCGPinConstants::DefaultInputLabel);
		}

		UPCGNode* Mask(int32 Row, FName MaskName, float Spacing, float MinDensity, TArray<FMapForgePCGMaskFilter> Filters, bool bOnlyPlayable, float Jitter = 0.8f)
		{
			UMapForgePCGGetMaskSettings* S = nullptr;
			UPCGNode* Node = Add(S, 0, Row);
			if (S)
			{
				S->MaskName = MaskName;
				S->PointSpacing = Spacing;
				S->MinDensity = MinDensity;
				S->Filters = MoveTemp(Filters);
				S->bOnlyPlayableArea = bOnlyPlayable;
				S->Jitter = Jitter;
			}
			return Node;
		}

		/** Source - Differences, discrete: removes points over excluded cells. */
		UPCGNode* Difference(int32 Row, UPCGNode* Source, UPCGNode* Differences)
		{
			UPCGDifferenceSettings* S = nullptr;
			UPCGNode* Node = Add(S, 2, Row);
			if (S)
			{
				S->Mode = EPCGDifferenceMode::Discrete;
			}
			Edge(Source, PCGPinConstants::DefaultOutputLabel, Node, PCGDifferenceConstants::SourceLabel);
			Edge(Differences, PCGPinConstants::DefaultOutputLabel, Node, PCGDifferenceConstants::DifferencesLabel);
			return Node;
		}

		UPCGNode* DensityFilter(int32 Column, int32 Row, UPCGNode* In, float Lower)
		{
			UPCGDensityFilterSettings* S = nullptr;
			UPCGNode* Node = Add(S, Column, Row);
			if (S)
			{
				S->LowerBound = Lower;
				S->UpperBound = 1.f;
			}
			Edge(In, Node);
			return Node;
		}

		UPCGNode* Transform(int32 Row, UPCGNode* In, const FVector& ScaleMin, const FVector& ScaleMax, float OffsetZ, float Tilt)
		{
			UPCGTransformPointsSettings* S = nullptr;
			UPCGNode* Node = Add(S, 3, Row);
			if (S)
			{
				S->RotationMin = FRotator(-Tilt, 0.0, -Tilt);
				S->RotationMax = FRotator(Tilt, 360.0, Tilt);
				S->ScaleMin = ScaleMin;
				S->ScaleMax = ScaleMax;
				S->bUniformScale = ScaleMin.X == ScaleMin.Y && ScaleMin.Y == ScaleMin.Z && ScaleMax.X == ScaleMax.Y && ScaleMax.Y == ScaleMax.Z;
				S->OffsetMin = FVector(0.0, 0.0, OffsetZ);
				S->OffsetMax = FVector(0.0, 0.0, OffsetZ);
			}
			Edge(In, Node);
			return Node;
		}

		/**
		 * bNavigation true: blocking scatter (trees, rocks) collides with pawns and cuts holes into the navmesh.
		 * PCG's descriptor defaults to NoCollision, so the profile is set explicitly. bNavigation false: cosmetic scatter (grass) never affects the navmesh and
		 * has no collision.
		 */
		UPCGNode* Spawner(int32 Row, UPCGNode* In, UStaticMesh* Mesh, UMaterialInterface* Material, bool bNavigation, int32 EndCullDistance = 0)
		{
			UPCGStaticMeshSpawnerSettings* S = nullptr;
			UPCGNode* Node = Add(S, 4, Row);
			if (S)
			{
				S->SetMeshSelectorType(UPCGMeshSelectorWeighted::StaticClass());
				if (UPCGMeshSelectorWeighted* Selector = Cast<UPCGMeshSelectorWeighted>(S->MeshSelectorParameters))
				{
					Selector->MeshEntries.Reset();
					FPCGMeshSelectorWeightedEntry& Entry = Selector->MeshEntries.Emplace_GetRef(TSoftObjectPtr<UStaticMesh>(Mesh), 1);
					if (Material)
					{
						Entry.Descriptor.OverrideMaterials = { TSoftObjectPtr<UMaterialInterface>(Material) };
					}
					// The instance root is movable; static children could not attach to it.
					Entry.Descriptor.Mobility = EComponentMobility::Movable;
					Entry.Descriptor.bCanEverAffectNavigation = bNavigation;
					Entry.Descriptor.BodyInstance.SetCollisionProfileName(bNavigation ? UCollisionProfile::BlockAll_ProfileName : UCollisionProfile::NoCollision_ProfileName);
					Entry.Descriptor.InstanceEndCullDistance = EndCullDistance;
				}
				else
				{
					bOk = false;
				}
			}
			Edge(In, Node);
			return Node;
		}

		bool bOk = true;

	private:
		UPCGGraph& Graph;
	};

	FMapForgePCGMaskFilter Filter(const TCHAR* Channel, float Min, float Max)
	{
		FMapForgePCGMaskFilter F;
		F.Channel = Channel;
		F.Min = Min;
		F.Max = Max;
		return F;
	}
}

bool UMapForgePCGExampleLibrary::BuildExampleScatterGraph(UPCGGraph* Graph, EMapForgePCGExampleGraph Kind, const FMapForgePCGExampleMeshes& Meshes)
{
	using namespace UE::MapForge::PCG::Examples;

	if (!Graph || !Meshes.Tree || !Meshes.Rock || !Meshes.Grass)
	{
		return false;
	}
	Graph->Modify();
	TArray<UPCGNode*> Existing = Graph->GetNodes();
	Graph->RemoveNodes(Existing);
	FBuilder B(*Graph);

	switch (Kind)
	{
	case EMapForgePCGExampleGraph::Forest:
	{
		UMapForgePCGGetExclusionSettings* ExclusionSettings = nullptr;
		UPCGNode* Exclusion = B.Add(ExclusionSettings, 1, 3);

		// Trees by ForestDensity (already 0 on the exclusion), not on steep slopes, never on roads / rivers / POIs.
		UPCGNode* Trees = B.Mask(0, TEXT("ForestDensity"), 650.f, 0.f, { Filter(TEXT("Slope"), 0.f, 0.45f) }, /*bOnlyPlayable*/ false);
		UPCGNode* Dense = B.DensityFilter(1, 0, Trees, 0.45f);
		UPCGNode* TreesClear = B.Difference(0, Dense, Exclusion);
		B.Spawner(0, B.Transform(0, TreesClear, Meshes.TreeScaleMin, Meshes.TreeScaleMax, Meshes.TreeOffsetZ, 3.f), Meshes.Tree, Meshes.TreeMaterial, /*bNavigation*/ true);

		// Rocks on slopes (density = Slope mask, 1 at 45 degrees).
		UPCGNode* Rocks = B.Mask(1, TEXT("Slope"), 450.f, 0.f, {}, /*bOnlyPlayable*/ false);
		UPCGNode* Steep = B.DensityFilter(1, 1, Rocks, 0.3f);
		UPCGNode* RocksClear = B.Difference(1, Steep, Exclusion);
		B.Spawner(1, B.Transform(1, RocksClear, FVector(1.2, 1.0, 0.5), FVector(2.6, 2.2, 1.1), 0.f, 15.f), Meshes.Rock, Meshes.RockMaterial, /*bNavigation*/ true);

		// Grass in the open forest floor of the playable area; cosmetic only.
		UPCGNode* Grass = B.Mask(2, NAME_None, 320.f, 0.f, { Filter(TEXT("ForestDensity"), 0.f, 0.6f) }, /*bOnlyPlayable*/ true, 1.f);
		UPCGNode* GrassClear = B.Difference(2, Grass, Exclusion);
		B.Spawner(2, B.Transform(2, GrassClear, FVector(0.18, 0.18, 0.35), FVector(0.3, 0.3, 0.6), 12.f, 10.f), Meshes.Grass, Meshes.GrassMaterial, /*bNavigation*/ false, 12000);
		break;
	}
	case EMapForgePCGExampleGraph::Meadow:
	{
		UMapForgePCGGetExclusionSettings* ExclusionSettings = nullptr;
		UPCGNode* Exclusion = B.Add(ExclusionSettings, 1, 3);

		UPCGNode* Rocks = B.Mask(0, NAME_None, 1600.f, 0.f, {}, /*bOnlyPlayable*/ true);
		UPCGNode* RocksClear = B.Difference(0, Rocks, Exclusion);
		B.Spawner(0, B.Transform(0, RocksClear, FVector(0.8, 0.7, 0.4), FVector(1.8, 1.5, 0.8), 0.f, 15.f), Meshes.Rock, Meshes.RockMaterial, /*bNavigation*/ true);

		UPCGNode* Grass = B.Mask(1, NAME_None, 220.f, 0.f, {}, /*bOnlyPlayable*/ true, 1.f);
		UPCGNode* GrassClear = B.Difference(1, Grass, Exclusion);
		B.Spawner(1, B.Transform(1, GrassClear, FVector(0.2, 0.2, 0.4), FVector(0.35, 0.35, 0.7), 14.f, 10.f), Meshes.Grass, Meshes.GrassMaterial, /*bNavigation*/ false, 12000);
		break;
	}
	case EMapForgePCGExampleGraph::Clearing:
	{
		// The exclusion covers the whole clearing: keep the prefab's centre free with FootprintDistance instead.
		UPCGNode* Grass = B.Mask(0, NAME_None, 200.f, 0.f, { Filter(TEXT("FootprintDistance"), 0.55f, 1.f) }, /*bOnlyPlayable*/ false, 1.f);
		B.Spawner(0, B.Transform(0, Grass, FVector(0.2, 0.2, 0.4), FVector(0.35, 0.35, 0.7), 14.f, 10.f), Meshes.Grass, Meshes.GrassMaterial, /*bNavigation*/ false, 12000);

		UPCGNode* Rocks = B.Mask(1, NAME_None, 450.f, 0.f, { Filter(TEXT("FootprintDistance"), 0.8f, 1.f) }, /*bOnlyPlayable*/ false);
		B.Spawner(1, B.Transform(1, Rocks, FVector(0.5, 0.5, 0.3), FVector(1.1, 1.0, 0.6), 0.f, 15.f), Meshes.Rock, Meshes.RockMaterial, /*bNavigation*/ false);
		break;
	}
	case EMapForgePCGExampleGraph::Cave:
	{
		UMapForgePCGGetExclusionSettings* ExclusionSettings = nullptr;
		UPCGNode* Exclusion = B.Add(ExclusionSettings, 1, 3);

		// Stalagmites: tall, thin rocks in a band 0.6-2.2 m in front of the walls (WallSDF is the signed distance, cm).
		UPCGNode* Stalagmites = B.Mask(0, NAME_None, 380.f, 0.f, { Filter(TEXT("WallSDF"), -220.f, -60.f) }, /*bOnlyPlayable*/ true);
		UPCGNode* StalagmitesClear = B.Difference(0, Stalagmites, Exclusion);
		B.Spawner(0, B.Transform(0, StalagmitesClear, FVector(0.45, 0.45, 1.8), FVector(0.9, 0.9, 3.4), 0.f, 6.f), Meshes.Rock, Meshes.RockMaterial, /*bNavigation*/ true);

		// Debris: small loose rocks on the open floor, cosmetic.
		UPCGNode* Debris = B.Mask(1, NAME_None, 650.f, 0.f, { Filter(TEXT("WallSDF"), -100000.f, -250.f) }, /*bOnlyPlayable*/ true);
		UPCGNode* DebrisClear = B.Difference(1, Debris, Exclusion);
		B.Spawner(1, B.Transform(1, DebrisClear, FVector(0.25, 0.25, 0.15), FVector(0.6, 0.5, 0.35), 0.f, 25.f), Meshes.Rock, Meshes.RockMaterial, /*bNavigation*/ false, 8000);
		break;
	}
	}

#if WITH_EDITOR
	Graph->ForceNotificationForEditor();
#endif
	if (!B.bOk)
	{
		UE_LOG(LogMapForgePCG, Error, TEXT("BuildExampleScatterGraph: some nodes or edges could not be created."));
	}
	return B.bOk;
}
