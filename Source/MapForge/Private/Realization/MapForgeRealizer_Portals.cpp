#include "Realization/MapForgeRealizer_Portals.h"

#include "Engine/StaticMesh.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeSubsystem.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeTheme.h"
#include "Util/MapForgeNodeUtil.h"
#include "World/MapForgePortal.h"

void UMapForgeRealizer_Portals::GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const
{
	OutEntries.Add({ EMapForgeThemeEntryKind::MeshSet, MapForgeTags::Theme_Portal, /*bOptional*/ true });
}

void UMapForgeRealizer_Portals::Prepare(FMapForgePrepareContext& Ctx)
{
	MeshPath.Reset();
	if (const FMapForgeThemeMeshSet* Set = Ctx.Theme ? Ctx.Theme->FindMeshSet(MapForgeTags::Theme_Portal) : nullptr)
	{
		if (!Set->Meshes.IsEmpty())
		{
			MeshPath = Set->Meshes[0].Mesh.ToSoftObjectPath();
			Ctx.RequestAsset(MeshPath);
		}
	}
}

EMapForgeApplyResult UMapForgeRealizer_Portals::Apply(FMapForgeApplyContext& Ctx)
{
	/**
	 * Portals are replicated gameplay actors: only the server (or standalone) spawns them.
	 * Clients realize their own local copy of an instance: never spawn replicated actors there.
	 */
	if (Ctx.Instance.GetNetMode() == NM_Client)
	{
		return EMapForgeApplyResult::Done;
	}
	UStaticMesh* Mesh = Cast<UStaticMesh>(MeshPath.ResolveObject());
	const UMapForgeSubsystem* Subsystem = UMapForgeSubsystem::Get(&Ctx.Instance);
	const FName Node = Ctx.Instance.GetWorldNode();
	for (const FMapPortal& Portal : Ctx.Layout.Portals)
	{
		const FVector2D P = UE::MapForge::NodeUtil::Pos2D(Portal.Transform);
		const FTransform Local(Portal.Transform.GetRotation(), FVector(P.X, P.Y, Ctx.Layout.HeightField.SampleHeight(P) + HeightOffset));
		AMapForgePortal* Actor = Cast<AMapForgePortal>(SpawnActor(Ctx, AMapForgePortal::StaticClass(), Local,
			FString::Printf(TEXT("Portal_%s_%s"), *Node.ToString(), *Portal.Key.ToString())));
		if (!Actor)
		{
			continue;
		}
		const FMapForgeRolledLink* Link = Subsystem && !Node.IsNone() ? Subsystem->FindLink(Node, Portal.Key) : nullptr;
		Actor->InitPortal(Node, Portal.Key, Link, Mesh);
		Portals.Add(Actor);
	}
	return EMapForgeApplyResult::Done;
}

void UMapForgeRealizer_Portals::ResetPreparedData()
{
	Portals.Reset();
	MeshPath.Reset();
}
