#include "Nodes/MapForgeNodes_Regions.h"

#include "Algo/Reverse.h"
#include "Graph/MapForgeNodeContext.h"
#include "MapForgeGameplayTags.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "Util/MapForgeNoise.h"

FMapForgeRegionTagRule::FMapForgeRegionTagRule()
{
	ExcludedTags.AddTag(MapForgeTags::Region_Rim);
}

// ---------------------------------------------------------------------------------------------------------------------
// Assign Region Tags

void UMapForgeNode_AssignRegionTags::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions);
	Pins.AddInput(TEXT("Portals"), EMapForgeDataType::Portals, /*bOptional*/ true);
	Pins.AddOutput(TEXT("Regions"), EMapForgeDataType::Regions);
}

EMapForgeNodeResult UMapForgeNode_AssignRegionTags::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeRegionsData> In = Ctx.GetInput<FMapForgeRegionsData>(TEXT("Regions"));
	const TSharedPtr<const FMapForgePortalsData> Portals = Ctx.GetInput<FMapForgePortalsData>(TEXT("Portals"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Regions."));
		return EMapForgeNodeResult::Error;
	}

	TSharedRef<FMapForgeRegionsData> Out = MakeShared<FMapForgeRegionsData>(*In);
	TArray<FMapRegion>& Regions = Out->Regions;
	const int32 Num = Regions.Num();

	TArray<TArray<FVector2D>> Polygons;
	TArray<FVector2D> Centroids;
	for (const FMapRegion& R : Regions)
	{
		Polygons.Add(R.Polygon);
		Centroids.Add(Geometry::Centroid(R.Polygon));
	}
	const TArray<TArray<int32>> Adjacency = Geometry::ComputeEdgeAdjacency(Polygons);

	// Entry region and its neighbours.
	TOptional<FVector2D> EntryPos;
	TArray<bool> NearEntry;
	NearEntry.SetNumZeroed(Num);
	if (Portals)
	{
		if (const FMapPortal* Entry = NodeUtil::FindPortal(Portals->Portals, EntryKey))
		{
			EntryPos = NodeUtil::Pos2D(Entry->Transform);
			const int32 EntryRegion = NodeUtil::FRegionLookup(Regions).Find(*EntryPos);
			if (EntryRegion != INDEX_NONE)
			{
				NearEntry[EntryRegion] = true;
				for (const int32 N : Adjacency[EntryRegion]) { NearEntry[N] = true; }
			}
		}
	}

	FRandomStream& Random = Ctx.GetRandom();
	TArray<bool> TaggedByNode;
	TaggedByNode.SetNumZeroed(Num);

	for (int32 RuleIndex = 0; RuleIndex < Rules.Num(); ++RuleIndex)
	{
		const FMapForgeRegionTagRule& Rule = Rules[RuleIndex];
		// Draw the per-rule seed even for skipped rules, so editing one rule never reshuffles the others.
		const uint32 RuleSeed = Random.GetUnsignedInt();
		if (!Rule.Tag.IsValid())
		{
			Ctx.Warning(FString::Printf(TEXT("Rule %d has no tag; skipped."), RuleIndex));
			continue;
		}
		if ((Rule.Mode == EMapForgeRegionTagMode::DistanceFromEntry || Rule.bNeverAdjacentToEntry) && !EntryPos)
		{
			Ctx.Warning(FString::Printf(TEXT("Rule %d (%s) needs the entry portal '%s' (connect Portals)."), RuleIndex, *Rule.Tag.ToString(), *EntryKey.ToString()));
			if (Rule.Mode == EMapForgeRegionTagMode::DistanceFromEntry)
			{
				continue;
			}
		}

		TArray<int32> Candidates;
		for (int32 Index = 0; Index < Num; ++Index)
		{
			if ((Rule.bExclusive && TaggedByNode[Index])
				|| (Rule.bNeverAdjacentToEntry && NearEntry[Index])
				|| !NodeUtil::PassesTagFilter(Regions[Index].Tags, Rule.RequiredTags, Rule.ExcludedTags))
			{
				continue;
			}
			Candidates.Add(Index);
		}

		TArray<int32> Selected;
		switch (Rule.Mode)
		{
		case EMapForgeRegionTagMode::Noise:
		{
			const double Frequency = 1.0 / FMath::Max<double>(Rule.NoiseWavelength, 100.0);
			const Noise::FFbmSettings Fbm{ 3, 2.0, 0.5, false };
			for (const int32 Index : Candidates)
			{
				const double N = 0.5 + 0.5 * Noise::Fbm2D(Centroids[Index].X * Frequency, Centroids[Index].Y * Frequency, RuleSeed, Fbm);
				if (N >= Rule.NoiseThreshold)
				{
					Selected.Add(Index);
				}
			}
			break;
		}
		case EMapForgeRegionTagMode::DistanceFromEntry:
			for (const int32 Index : Candidates)
			{
				const double D = FVector2D::Distance(Centroids[Index], *EntryPos);
				if (D >= Rule.MinDistance && D <= Rule.MaxDistance)
				{
					Selected.Add(Index);
				}
			}
			break;
		case EMapForgeRegionTagMode::Count:
		{
			FRandomStream RuleRandom{ int32(RuleSeed) };
			const int32 Lo = FMath::Max(Rule.CountMin, 0);
			const int32 Wanted = RuleRandom.RandRange(Lo, FMath::Max(Rule.CountMax, Lo));
			// Seeded shuffle, then take greedily.
			for (int32 I = Candidates.Num() - 1; I > 0; --I)
			{
				Candidates.Swap(I, RuleRandom.RandRange(0, I));
			}
			for (const int32 Index : Candidates)
			{
				if (Selected.Num() >= Wanted)
				{
					break;
				}
				if (Rule.bSpreadOut && Selected.ContainsByPredicate([&](int32 S) { return Adjacency[Index].Contains(S); }))
				{
					continue;
				}
				Selected.Add(Index);
			}
			if (Selected.Num() < Lo)
			{
				Ctx.Warning(FString::Printf(TEXT("Rule %d (%s): only %d of at least %d regions qualify."), RuleIndex, *Rule.Tag.ToString(), Selected.Num(), Lo));
			}
			break;
		}
		}

		for (const int32 Index : Selected)
		{
			Regions[Index].Tags.AddTag(Rule.Tag);
			TaggedByNode[Index] = true;
		}
	}

	Ctx.SetOutput(TEXT("Regions"), Out);
	return EMapForgeNodeResult::Success;
}

// ---------------------------------------------------------------------------------------------------------------------
// Merge Regions

void UMapForgeNode_MergeRegions::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions);
	Pins.AddOutput(TEXT("Regions"), EMapForgeDataType::Regions);
}

EMapForgeNodeResult UMapForgeNode_MergeRegions::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeRegionsData> In = Ctx.GetInput<FMapForgeRegionsData>(TEXT("Regions"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Regions."));
		return EMapForgeNodeResult::Error;
	}

	const TArray<FMapRegion>& Regions = In->Regions;
	const int32 Num = Regions.Num();
	const double Tol = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Tolerance), Tolerance), 0.01);

	TArray<TArray<FVector2D>> Polygons;
	for (const FMapRegion& R : Regions) { Polygons.Add(R.Polygon); }
	const TArray<TArray<int32>> Adjacency = Geometry::ComputeEdgeAdjacency(Polygons, Tol);

	auto Mergeable = [&](int32 Index)
	{
		return !Regions[Index].Tags.IsEmpty() && (TagsToMerge.IsEmpty() || Regions[Index].Tags.HasAny(TagsToMerge));
	};

	// Union-find, smallest index as the root so groups are ordered deterministically.
	TArray<int32> Parent;
	for (int32 I = 0; I < Num; ++I) { Parent.Add(I); }
	auto FindRoot = [&Parent](int32 I)
	{
		while (Parent[I] != I) { Parent[I] = Parent[Parent[I]]; I = Parent[I]; }
		return I;
	};
	for (int32 I = 0; I < Num; ++I)
	{
		if (!Mergeable(I))
		{
			continue;
		}
		for (const int32 J : Adjacency[I])
		{
			if (J > I && Mergeable(J) && Regions[I].Tags == Regions[J].Tags)
			{
				const int32 A = FindRoot(I);
				const int32 B = FindRoot(J);
				Parent[FMath::Max(A, B)] = FMath::Min(A, B);
			}
		}
	}

	TArray<TArray<int32>> Groups;
	TArray<int32> GroupOfRoot;
	GroupOfRoot.Init(INDEX_NONE, Num);
	for (int32 I = 0; I < Num; ++I)
	{
		const int32 Root = FindRoot(I);
		if (GroupOfRoot[Root] == INDEX_NONE)
		{
			GroupOfRoot[Root] = Groups.Num();
			Groups.AddDefaulted();
		}
		Groups[GroupOfRoot[Root]].Add(I);
	}

	TSharedRef<FMapForgeRegionsData> Out = MakeShared<FMapForgeRegionsData>();
	int32 NumMerged = 0;
	int32 NumKeptApart = 0;
	for (int32 GroupIndex = 0; GroupIndex < Groups.Num(); ++GroupIndex)
	{
		const TArray<int32>& Group = Groups[GroupIndex];
		if (Group.Num() == 1)
		{
			Out->Regions.Add(Regions[Group[0]]);
			continue;
		}

		TArray<const TArray<FVector2D>*> Members;
		for (const int32 I : Group) { Members.Add(&Regions[I].Polygon); }
		TArray<FVector2D> Merged;
		if (!Geometry::MergeAdjacentPolygons(Members, Tol, Merged))
		{
			// The union has a hole (a ring of cells): keep the cells as they are.
			for (const int32 I : Group) { Out->Regions.Add(Regions[I]); }
			++NumKeptApart;
			continue;
		}

		FMapRegion& Region = Out->Regions.AddDefaulted_GetRef();
		Region.Id = Ctx.MakeId(GroupIndex);
		Region.Polygon = MoveTemp(Merged);
		Region.Tags = Regions[Group[0]].Tags;
		for (const int32 I : Group) { Region.AreaLevel = FMath::Max(Region.AreaLevel, Regions[I].AreaLevel); }
		NumMerged += Group.Num();
	}

	Ctx.Info(FString::Printf(TEXT("Merged %d regions into %d; %d regions total."), NumMerged, Out->Regions.Num() - (Num - NumMerged), Out->Regions.Num()));
	if (NumKeptApart > 0)
	{
		Ctx.Info(FString::Printf(TEXT("%d groups enclose other regions and were left unmerged."), NumKeptApart));
	}
	Ctx.SetOutput(TEXT("Regions"), Out);
	return EMapForgeNodeResult::Success;
}

void UMapForgeNode_WarpRegionBorders::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Regions"), EMapForgeDataType::Regions);
	Pins.AddOutput(TEXT("Regions"), EMapForgeDataType::Regions);
}

EMapForgeNodeResult UMapForgeNode_WarpRegionBorders::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeRegionsData> In = Ctx.GetInput<FMapForgeRegionsData>(TEXT("Regions"));
	if (!In)
	{
		Ctx.Error(TEXT("Missing Regions."));
		return EMapForgeNodeResult::Error;
	}
	const double Amp = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Amplitude), Amplitude), 0.0);
	const double Wave = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Wavelength), Wavelength), 100.0);
	const double Segment = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, SegmentLength), SegmentLength), 25.0);
	const double MaxFraction = FMath::Clamp<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, MaxFractionOfEdge), MaxFractionOfEdge), 0.0, 0.4);
	const double Tol = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Tolerance), Tolerance), 0.01);
	Noise::FFbmSettings Fbm;
	Fbm.Octaves = FMath::Clamp(int32(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Octaves), double(Octaves))), 1, 6);
	const uint32 Seed = Ctx.GetRandom().GetUnsignedInt();

	// Vertices within Tolerance become one vertex (the first seen), so both sides of a border use identical points.
	using FKey = TPair<int64, int64>;
	auto KeyOf = [Tol](const FVector2D& P) { return FKey(FMath::RoundToInt64(P.X / Tol), FMath::RoundToInt64(P.Y / Tol)); };
	TMap<FKey, FVector2D> Canonical;
	auto Snap = [&](const FVector2D& P) -> FVector2D { return Canonical.FindOrAdd(KeyOf(P), P); };
	auto EdgeKey = [](const FKey& A, const FKey& B) { return A < B ? TPair<FKey, FKey>(A, B) : TPair<FKey, FKey>(B, A); };

	// Shared borders appear in two regions; the map's outer edge in one (it stays straight).
	TMap<TPair<FKey, FKey>, int32> EdgeCount;
	for (const FMapRegion& Region : In->Regions)
	{
		const int32 N = Region.Polygon.Num();
		for (int32 I = 0; I < N; ++I)
		{
			const FKey A = KeyOf(Snap(Region.Polygon[I]));
			const FKey B = KeyOf(Snap(Region.Polygon[(I + 1) % N]));
			if (A != B)
			{
				++EdgeCount.FindOrAdd(EdgeKey(A, B));
			}
		}
	}

	TSharedRef<FMapForgeRegionsData> Out = MakeShared<FMapForgeRegionsData>();
	Out->Regions.Reserve(In->Regions.Num());
	int32 NumWarped = 0;
	int32 NumVertices = 0;
	for (const FMapRegion& Region : In->Regions)
	{
		FMapRegion& Warped = Out->Regions.Add_GetRef(Region);
		Warped.Polygon.Reset();
		const int32 N = Region.Polygon.Num();
		for (int32 I = 0; I < N; ++I)
		{
			const FVector2D A = Snap(Region.Polygon[I]);
			const FVector2D B = Snap(Region.Polygon[(I + 1) % N]);
			const FKey KA = KeyOf(A);
			const FKey KB = KeyOf(B);
			if (KA == KB)
			{
				continue;
			}
			Warped.Polygon.Add(A);
			const double Length = FVector2D::Distance(A, B);
			const int32* Count = EdgeCount.Find(EdgeKey(KA, KB));
			if (!Count || *Count < 2 || Amp <= 0.0 || Length < 2.0 * Segment)
			{
				continue;
			}
			// Sampled from the canonical end, so both regions compute bit-identical points.
			const bool bForward = KA < KB;
			const FVector2D C0 = bForward ? A : B;
			const FVector2D C1 = bForward ? B : A;
			const FVector2D Dir = (C1 - C0) / Length;
			const FVector2D Perp(-Dir.Y, Dir.X);
			const double EdgeAmp = FMath::Min(Amp, MaxFraction * Length);
			const int32 Steps = FMath::CeilToInt32(Length / Segment);
			TArray<FVector2D> Points;
			for (int32 K = 1; K < Steps; ++K)
			{
				const double T = double(K) / Steps;
				const FVector2D P = FMath::Lerp(C0, C1, T);
				const double Offset = Noise::Fbm2D(P.X / Wave, P.Y / Wave, Seed, Fbm) * EdgeAmp * FMath::Sin(UE_DOUBLE_PI * T);
				Points.Add(P + Perp * Offset);
			}
			if (!bForward)
			{
				Algo::Reverse(Points);
			}
			Warped.Polygon.Append(Points);
			++NumWarped;
		}
		NumVertices += Warped.Polygon.Num();
	}

	Ctx.Info(FString::Printf(TEXT("Warped %d border edges (each counted per side); %d vertices."), NumWarped, NumVertices));
	Ctx.SetOutput(TEXT("Regions"), Out);
	return EMapForgeNodeResult::Success;
}
