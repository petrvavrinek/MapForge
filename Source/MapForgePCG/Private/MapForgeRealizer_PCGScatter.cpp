#include "MapForgeRealizer_PCGScatter.h"

#include "AssetRegistry/IAssetRegistry.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "MapForgeGameplayTags.h"
#include "MapForgePCGModule.h"
#include "MapForgePCGSource.h"
#include "PCGCommon.h"
#include "PCGComponent.h"
#include "PCGGraph.h"
#include "PCGManagedResource.h"
#include "Realization/MapForgeCutawayComponent.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_Prefabs.h"
#include "Realization/MapForgeRealizer_Terrain.h"
#include "Realization/MapForgeTheme.h"
#include "Subsystems/PCGSubsystem.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"

namespace UE::MapForge::PCG::Private
{
	int32 MakeComponentSeed(int32 InstanceSeed, uint64 Key, uint32 Salt)
	{
		uint64 H = (uint64(uint32(InstanceSeed)) << 32) ^ Key ^ (uint64(Salt) * 0x9e3779b97f4a7c15ull);
		H ^= H >> 30;
		H *= 0xbf58476d1ce4e5b9ull;
		H ^= H >> 27;
		H *= 0x94d049bb133111ebull;
		H ^= H >> 31;
		return int32(H & 0x7fffffff);
	}

	/**
	 * Queues what the graphs reference (meshes, materials, subgraphs) for the run's batched load.
	 * PCG requests assets that are not loaded yet with its own async loads mid-generation; those callbacks are deferred to the next engine tick, which a
	 * blocking run never reaches.
	 * Registry queries only (no loading), so this is safe on the Prepare thread.
	 */
	void GatherGraphDependencies(const TArray<FSoftObjectPath>& Graphs, TFunctionRef<void(const FSoftObjectPath&)> Request)
	{
		const IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
		if (!AssetRegistry)
		{
			return;
		}
		TSet<FName> Visited;
		TArray<FName> Queue;
		for (const FSoftObjectPath& Graph : Graphs)
		{
			Queue.AddUnique(Graph.GetLongPackageFName());
		}
		const FTopLevelAssetPath GraphClass(TEXT("/Script/PCG"), TEXT("PCGGraph"));
		const FTopLevelAssetPath GraphInstanceClass(TEXT("/Script/PCG"), TEXT("PCGGraphInstance"));
		while (!Queue.IsEmpty())
		{
			const FName Package = Queue.Pop(EAllowShrinking::No);
			if (Package.IsNone() || Visited.Contains(Package))
			{
				continue;
			}
			Visited.Add(Package);
			TArray<FName> Dependencies;
			AssetRegistry->GetDependencies(Package, Dependencies);
			Dependencies.Sort(FNameLexicalLess());
			for (const FName Dependency : Dependencies)
			{
				if (Visited.Contains(Dependency) || Dependency.ToString().StartsWith(TEXT("/Script/")))
				{
					continue;
				}
				TArray<FAssetData> Assets;
				AssetRegistry->GetAssetsByPackageName(Dependency, Assets, /*bIncludeOnlyOnDiskAssets*/ true);
				for (const FAssetData& Asset : Assets)
				{
					Request(Asset.GetSoftObjectPath());
					// Subgraphs: their references are needed too.
					if (Asset.AssetClassPath == GraphClass || Asset.AssetClassPath == GraphInstanceClass)
					{
						Queue.Add(Dependency);
					}
				}
			}
		}
	}

	void RequestGraphDependencies(FMapForgePrepareContext& Ctx, const TArray<FSoftObjectPath>& Graphs)
	{
		GatherGraphDependencies(Graphs, [&Ctx](const FSoftObjectPath& Path) { Ctx.RequestAsset(Path); });
	}

	/** True if the polygon covers part of the rectangle (not just touches its bounding box). */
	bool PolygonOverlapsRect(TConstArrayView<FVector2D> Polygon, const FBox2D& Rect)
	{
		using namespace UE::MapForge::Geometry;
		TArray<FVector2D> Clipped(Polygon.GetData(), Polygon.Num());
		ClipPolygonByHalfPlane(Clipped, Rect.Min, FVector2D(-1.0, 0.0));
		ClipPolygonByHalfPlane(Clipped, Rect.Min, FVector2D(0.0, -1.0));
		ClipPolygonByHalfPlane(Clipped, Rect.Max, FVector2D(1.0, 0.0));
		ClipPolygonByHalfPlane(Clipped, Rect.Max, FVector2D(0.0, 1.0));
		return Clipped.Num() >= 3 && FMath::Abs(SignedArea(Clipped)) > 1.0;
	}
}

void UMapForgeRealizer_PCGScatter::GatherPrewarmAssets(TArray<FSoftObjectPath>& InOutPaths) const
{
	// What the PCG graphs among the pre-warmed assets spawn (meshes, materials, subgraphs).
	TArray<FSoftObjectPath> Graphs;
	const IAssetRegistry* AssetRegistry = IAssetRegistry::Get();
	for (const FSoftObjectPath& Path : InOutPaths)
	{
		FAssetData Asset;
		if (AssetRegistry && AssetRegistry->TryGetAssetByObjectPath(Path, Asset) == UE::AssetRegistry::EExists::Exists
			&& Asset.AssetClassPath.GetPackageName() == FName(TEXT("/Script/PCG")))
		{
			Graphs.Add(Path);
		}
	}
	UE::MapForge::PCG::Private::GatherGraphDependencies(Graphs, [&InOutPaths](const FSoftObjectPath& Path) { InOutPaths.AddUnique(Path); });
}

void UMapForgeRealizer_PCGScatter::GetDependencies(TArray<TSubclassOf<UMapForgeRealizer>>& OutDependencies) const
{
	OutDependencies.Add(UMapForgeRealizer_Terrain::StaticClass());
	OutDependencies.Add(UMapForgeRealizer_Prefabs::StaticClass());
}

void UMapForgeRealizer_PCGScatter::GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const
{
	if (bChunkScatter)
	{
		// The default for regions without their own graph. Those can be empty on purpose.
		OutEntries.Add({ EMapForgeThemeEntryKind::ScatterGraph, MapForgeTags::Theme_Scatter, /*bOptional*/ false });
	}
}

void UMapForgeRealizer_PCGScatter::Prepare(FMapForgePrepareContext& Ctx)
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::PCG::Private;

	const FMapLayout& Layout = Ctx.Layout;
	const FMapHeightField& HF = Layout.HeightField;
	const int32 InstanceSeed = Layout.Header.Seed;

	if (bChunkScatter && HF.IsValid())
	{
		// The graph of every region (null path = no scatter there).
		const int32 NumRegions = Layout.Regions.Num();
		TArray<FSoftObjectPath> RegionGraph;
		TArray<FBox2D> RegionBox;
		RegionGraph.SetNum(NumRegions);
		RegionBox.SetNum(NumRegions);
		bool bAnyGraph = false;
		for (int32 R = 0; R < NumRegions; ++R)
		{
			const FMapForgeThemeScatterGraph* Entry = Ctx.Theme ? Ctx.Theme->FindScatterGraph(Layout.Regions[R].Tags) : nullptr;
			RegionGraph[R] = Entry ? Entry->Graph.ToSoftObjectPath() : FSoftObjectPath();
			RegionBox[R] = Geometry::PolygonBounds(Layout.Regions[R].Polygon);
			bAnyGraph |= RegionGraph[R].IsValid();
		}
		if (!bAnyGraph)
		{
			Ctx.Warning(TEXT("The theme has no scatter graph for any region (add a MapForge.Theme.Scatter entry to ScatterGraphs)."));
		}

		const double ChunkSize = double(HF.ChunkCells) * HF.CellSize;
		const FVector2D FieldMax = HF.GetVertexPosition(HF.NumVertsX - 1, HF.NumVertsY - 1);
		for (int32 CY = 0; CY < HF.NumChunksY && bAnyGraph && !Ctx.IsCancelled(); ++CY)
		{
			for (int32 CX = 0; CX < HF.NumChunksX; ++CX)
			{
				const FVector2D Min = HF.Origin + FVector2D(CX, CY) * ChunkSize;
				// The last chunk row/column also owns the far edge of the field.
				const FVector2D Max(
					CX == HF.NumChunksX - 1 ? FieldMax.X + 1.0 : Min.X + ChunkSize,
					CY == HF.NumChunksY - 1 ? FieldMax.Y + 1.0 : Min.Y + ChunkSize);
				const FBox2D Rect(Min, Max);
				// Regions blending into this chunk from a neighbour count too.
				const double Blend = FMath::Max<double>(RegionBlendDistance, 0.0);
				const FBox2D Reach = Rect.ExpandBy(Blend);

				// Regions in this chunk, grouped by graph (group order = first region index: deterministic).
				TArray<int32> Overlapping;
				for (int32 R = 0; R < NumRegions; ++R)
				{
					if (RegionBox[R].Intersect(Reach) && PolygonOverlapsRect(Layout.Regions[R].Polygon, Reach))
					{
						Overlapping.Add(R);
					}
				}
				TArray<FSoftObjectPath> Graphs;
				TArray<TArray<int32>> Groups;
				for (const int32 R : Overlapping)
				{
					if (!RegionGraph[R].IsValid())
					{
						continue;
					}
					int32 Group = Graphs.IndexOfByKey(RegionGraph[R]);
					if (Group == INDEX_NONE)
					{
						Group = Graphs.Add(RegionGraph[R]);
						Groups.AddDefaulted();
					}
					Groups[Group].Add(R);
				}
				const int32 ChunkIndex = CY * HF.NumChunksX + CX;
				for (int32 G = 0; G < Graphs.Num(); ++G)
				{
					FSpec& Spec = Specs.AddDefaulted_GetRef();
					Spec.Graph = Graphs[G];
					Spec.Bounds = Rect;
					Spec.ChunkIndex = ChunkIndex;
					// One graph for the whole chunk: no per-point region test needed.
					if (Groups[G].Num() != Overlapping.Num())
					{
						Spec.RegionFilter = Groups[G];
						Spec.RegionBlend = Blend;
					}
					Spec.Seed = MakeComponentSeed(InstanceSeed, uint64(ChunkIndex), uint32(G));
					Ctx.RequestAsset(Spec.Graph);
				}
			}
		}
	}

	if (bPOIClearings)
	{
		TArray<int32> Order;
		for (int32 I = 0; I < Layout.POIs.Num(); ++I)
		{
			Order.Add(I);
		}
		Order.Sort([&Layout](int32 A, int32 B) { return Layout.POIs[A].Id < Layout.POIs[B].Id; });
		for (const int32 I : Order)
		{
			const FMapPOI& POI = Layout.POIs[I];
			FMapPOIContent Content;
			if (!UMapForgeTheme::ResolvePOIContent(Ctx.Theme, POI, Content) || Content.PCGGraph.IsNull())
			{
				continue;
			}
			const FVector2D Center = NodeUtil::Pos2D(POI.Transform);
			const double Radius = NodeUtil::FootprintRadius(POI.Footprint);
			FSpec& Spec = Specs.AddDefaulted_GetRef();
			Spec.Graph = Content.PCGGraph.ToSoftObjectPath();
			Spec.Bounds = FBox2D(Center - FVector2D(Radius), Center + FVector2D(Radius + 1.0));
			Spec.POIIndex = I;
			Spec.Seed = MakeComponentSeed(InstanceSeed, POI.Id.Value, 0x504f49u);
			Ctx.RequestAsset(Spec.Graph);
		}
	}
	TArray<FSoftObjectPath> UniqueGraphs;
	for (const FSpec& Spec : Specs)
	{
		UniqueGraphs.AddUnique(Spec.Graph);
	}
	RequestGraphDependencies(Ctx, UniqueGraphs);
	NextSpec = 0;
}

EMapForgeApplyResult UMapForgeRealizer_PCGScatter::Apply(FMapForgeApplyContext& Ctx)
{
	UWorld* World = Ctx.Instance.GetWorld();
	const TSharedPtr<const FMapLayout> Layout = Ctx.Instance.GetLayout();
	if (!World || !Layout)
	{
		return EMapForgeApplyResult::Done;
	}
	if (NextSpec == 0)
	{
		SetUpCutaway(Ctx);
	}
	while (Specs.IsValidIndex(NextSpec))
	{
		const FSpec& Spec = Specs[NextSpec++];
		UPCGGraphInterface* Graph = Cast<UPCGGraphInterface>(Spec.Graph.ResolveObject());
		if (!Graph)
		{
			UE_LOG(LogMapForgePCG, Warning, TEXT("%s: PCG graph %s is missing or not a PCG graph."), *Ctx.Instance.GetActorNameOrLabel(), *Spec.Graph.ToString());
			continue;
		}

		UPCGComponent* Component = CreateComponent<UPCGComponent>(Ctx);
		Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateOnDemand;
		Component->Seed = Spec.Seed;
		/**
		 * The graphs read the layout through the MapForge PCG nodes, not the owner's components.
		 * Parsing them would wrap every primitive of the instance (terrain chunks, cliffs, earlier ISMs) for each component on the game thread: about 1 s of
		 * the 1 km forest's realization at 60 Hz.
		 */
		Component->bParseActorComponents = false;
#if WITH_EDITORONLY_DATA
		// Only MapForge decides when this regenerates.
		Component->bRegenerateInEditor = false;
		Component->bOnlyTrackItself = true;
		Component->bIgnoreLandscapeTracking = true;
#endif
		if (!World->IsGameWorld())
		{
			// Editor preview: generated components are transient and generating never dirties the level.
			Component->SetEditingMode(EPCGEditorDirtyMode::Preview, EPCGEditorDirtyMode::Preview);
		}
		Component->SetGraphLocal(Graph);

		TSharedRef<FMapForgePCGSource> Source = MakeShared<FMapForgePCGSource>();
		Source->Layout = Layout;
		Source->InstanceTransform = Ctx.Instance.GetActorTransform();
		Source->Instance = &Ctx.Instance;
		Source->Bounds = Spec.Bounds;
		Source->ChunkIndex = Spec.ChunkIndex;
		Source->RegionFilter = Spec.RegionFilter;
		Source->RegionBlend = Spec.RegionBlend;
		Source->POIIndex = Spec.POIIndex;
		Source->Seed = Spec.Seed;
		UE::MapForge::PCG::RegisterSource(Component, Source);

		if (Cutaway)
		{
			Component->OnPCGGraphGeneratedDelegate.AddUObject(this, &UMapForgeRealizer_PCGScatter::HandleGenerated);
		}
		Component->RegisterComponent();
		PCGComponents.Add(Component);
		Component->GenerateLocal(/*bForce*/ true);

		if (Ctx.ShouldYield())
		{
			break;
		}
	}
	return Specs.IsValidIndex(NextSpec) ? EMapForgeApplyResult::Continue : EMapForgeApplyResult::Done;
}

void UMapForgeRealizer_PCGScatter::SetUpCutaway(FMapForgeApplyContext& Ctx)
{
	const UWorld* World = Ctx.Instance.GetWorld();
	if (!bCutaway || Cutaway || !World || !World->IsGameWorld() || World->GetNetMode() == NM_DedicatedServer || Specs.IsEmpty())
	{
		return;
	}
	const FMapHeightField& HF = Ctx.Layout.HeightField;
	const FBox2D LocalBounds = Ctx.Layout.Header.Bounds.bIsValid
		? Ctx.Layout.Header.Bounds
		: FBox2D(HF.Origin, HF.GetVertexPosition(HF.NumVertsX - 1, HF.NumVertsY - 1));
	if (!LocalBounds.bIsValid)
	{
		return;
	}
	Cutaway = CreateComponent<UMapForgeCutawayComponent>(Ctx);
	Cutaway->Radius = CutawayRadius;
	Cutaway->Height = CutawayHeight;
	Cutaway->Softness = CutawaySoftness;
	Cutaway->CameraOffset = CutawayCameraOffset;
	Cutaway->FadeTime = CutawayFadeTime;
	const FTransform& ToWorld = Ctx.Instance.GetActorTransform();
	FBox2D WorldBounds(ForceInit);
	for (const FVector2D& Corner : { LocalBounds.Min, LocalBounds.Max, FVector2D(LocalBounds.Min.X, LocalBounds.Max.Y), FVector2D(LocalBounds.Max.X, LocalBounds.Min.Y) })
	{
		const FVector P = ToWorld.TransformPosition(FVector(Corner.X, Corner.Y, 0.0));
		WorldBounds += FVector2D(P.X, P.Y);
	}
	Cutaway->Bounds = WorldBounds;
	Cutaway->RegisterComponent();
	Cutaway->ClearCut();
}

void UMapForgeRealizer_PCGScatter::HandleGenerated(UPCGComponent* Component)
{
	if (!Cutaway || !IsValid(Component))
	{
		return;
	}
	Component->ForEachManagedResource([this](UPCGManagedResource* Resource)
	{
		if (const UPCGManagedISMComponent* Managed = Cast<UPCGManagedISMComponent>(Resource))
		{
			Cutaway->AddPrimitive(Managed->GetComponent());
		}
	});
}

bool UMapForgeRealizer_PCGScatter::IsAsyncWorkPending() const
{
	return PCGComponents.ContainsByPredicate([](const UPCGComponent* C) { return IsValid(C) && C->IsGenerating(); });
}

void UMapForgeRealizer_PCGScatter::PumpAsyncWork(bool bBlocking)
{
	// Blocking runs happen inside one engine frame: run the PCG scheduler ourselves. Otherwise the engine ticks it.
	if (!bBlocking)
	{
		return;
	}
	const AMapForgeInstance* Instance = GetTypedOuter<AMapForgeInstance>();
	if (UPCGSubsystem* Subsystem = Instance ? UPCGSubsystem::GetInstance(Instance->GetWorld()) : nullptr)
	{
		Subsystem->Tick(0.f);
	}
}

void UMapForgeRealizer_PCGScatter::Teardown()
{
	for (UPCGComponent* Component : PCGComponents)
	{
		if (!Component)
		{
			continue;
		}
		UE::MapForge::PCG::UnregisterSource(Component);
		Component->OnPCGGraphGeneratedDelegate.RemoveAll(this);
		if (IsValid(Component))
		{
			if (Component->IsGenerating())
			{
				Component->CancelGeneration();
			}
			// Removes the ISM components the graph spawned on the instance.
			Component->CleanupLocalImmediate(/*bRemoveComponents*/ true, /*bCleanupLocalComponents*/ true);
		}
	}
	PCGComponents.Reset();
	Cutaway = nullptr;
	Super::Teardown();
}

int32 UMapForgeRealizer_PCGScatter::GetPreparedClearingCount() const
{
	return Specs.FilterByPredicate([](const FSpec& S) { return S.POIIndex != INDEX_NONE; }).Num();
}

void UMapForgeRealizer_PCGScatter::ResetPreparedData()
{
	Specs.Reset();
	NextSpec = 0;
}
