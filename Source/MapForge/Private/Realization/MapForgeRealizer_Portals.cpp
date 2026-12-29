#include "Realization/MapForgeRealizer_Portals.h"

#include "Engine/StaticMesh.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeMapType.h"
#include "MapForgeModule.h"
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
	Ctx.RequestAsset(PortalClass.ToSoftObjectPath());
	for (const TPair<TSoftObjectPtr<UMapForgeMapType>, TSoftClassPtr<AMapForgePortal>>& Pair : PortalClassByDestination)
	{
		Ctx.RequestAsset(Pair.Value.ToSoftObjectPath());
	}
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
		const FMapForgeRolledLink* Link = Subsystem && !Node.IsNone() ? Subsystem->FindLink(Node, Portal.Key) : nullptr;
		const FMapForgeRolledNode* Destination = Link ? Subsystem->GetRolledWorld().FindNode(Link->ToNode) : nullptr;
		AMapForgePortal* Actor = Cast<AMapForgePortal>(SpawnActor(Ctx, FindPortalClass(Destination ? Destination->MapType : nullptr), Local,
			FString::Printf(TEXT("Portal_%s_%s"), *Node.ToString(), *Portal.Key.ToString())));
		if (!Actor)
		{
			continue;
		}
		Actor->InitPortal(Node, Portal.Key, Link, Mesh);
		Portals.Add(Actor);
	}
	return EMapForgeApplyResult::Done;
}

UClass* UMapForgeRealizer_Portals::FindPortalClass(const UMapForgeMapType* DestinationType) const
{
	const TSoftClassPtr<AMapForgePortal>* ByDestination = DestinationType ? PortalClassByDestination.Find(TSoftObjectPtr<UMapForgeMapType>(FSoftObjectPath(DestinationType))) : nullptr;
	for (const TSoftClassPtr<AMapForgePortal>* Candidate : { ByDestination, &PortalClass })
	{
		if (!Candidate || Candidate->IsNull())
		{
			continue;
		}
		if (UClass* Class = Candidate->Get())
		{
			return Class;
		}
		UE_LOG(LogMapForge, Warning, TEXT("Portals: the portal class %s did not load."), *Candidate->ToString());
	}
	return AMapForgePortal::StaticClass();
}

void UMapForgeRealizer_Portals::ResetPreparedData()
{
	Portals.Reset();
	MeshPath.Reset();
}
