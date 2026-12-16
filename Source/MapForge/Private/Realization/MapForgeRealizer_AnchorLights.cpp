#include "Realization/MapForgeRealizer_AnchorLights.h"

#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "MapForgeGameplayTags.h"
#include "MapForgeRealizeUtil.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeTheme.h"
#include "Util/MapForgeNodeUtil.h"

UMapForgeRealizer_AnchorLights::UMapForgeRealizer_AnchorLights()
{
	AnchorTag = MapForgeTags::Anchor_Light;
	MeshTag = MapForgeTags::Theme_Light;
}

void UMapForgeRealizer_AnchorLights::GetThemeEntries(TArray<FMapForgeThemeEntryUse>& OutEntries) const
{
	OutEntries.Add({ EMapForgeThemeEntryKind::MeshSet, MeshTag, /*bOptional*/ true });
}

void UMapForgeRealizer_AnchorLights::Prepare(FMapForgePrepareContext& Ctx)
{
	using namespace UE::MapForge;

	const FMapForgeThemeMeshSet* Set = Ctx.Theme && MeshTag.IsValid() ? Ctx.Theme->FindMeshSet(MeshTag) : nullptr;
	if (Set)
	{
		for (const FMapForgeThemeMesh& Mesh : Set->Meshes)
		{
			MeshPaths.Add(Mesh.Mesh.ToSoftObjectPath());
			Ctx.RequestAsset(MeshPaths.Last());
		}
	}

	const uint32 Seed = Realize::MakeSeed(Ctx.Layout, TEXT("AnchorLights"));
	for (int32 I = 0; I < Ctx.Layout.Anchors.Num(); ++I)
	{
		const FMapAnchor& Anchor = Ctx.Layout.Anchors[I];
		if (!Anchor.Tag.MatchesTag(AnchorTag))
		{
			continue;
		}
		const FVector2D P = NodeUtil::Pos2D(Anchor.Transform);
		const double Floor = Ctx.Layout.HeightField.IsValid() ? Ctx.Layout.HeightField.SampleHeight(P) : 0.0;
		FPlannedLight& Light = Planned.AddDefaulted_GetRef();
		Light.Transform = FTransform(Anchor.Transform.GetRotation(), FVector(P.X, P.Y, Floor));
		Light.Radius = Anchor.Radius > 0.f ? Anchor.Radius : DefaultRadius;
		Light.Intensity = Intensity * (1.f + IntensityVariation * (2.f * Realize::Hash01(Seed, I, 0) - 1.f));
		Light.Mesh = Set ? Set->PickVariant(Realize::Hash01(Seed, I, 1)) : INDEX_NONE;
	}
	Next = 0;
}

EMapForgeApplyResult UMapForgeRealizer_AnchorLights::Apply(FMapForgeApplyContext& Ctx)
{
	while (Planned.IsValidIndex(Next))
	{
		const FPlannedLight& Plan = Planned[Next++];

		UPointLightComponent* Light = CreateComponent<UPointLightComponent>(Ctx);
		Light->SetRelativeLocation(Plan.Transform.GetLocation() + FVector(0.0, 0.0, LightHeight));
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Light->SetIntensity(Plan.Intensity);
		Light->SetLightColor(Color);
		Light->SetAttenuationRadius(Plan.Radius);
		Light->SetCastShadows(bCastShadows);
		Light->RegisterComponent();
		Lights.Add(Light);

		UStaticMesh* Mesh = MeshPaths.IsValidIndex(Plan.Mesh) ? Cast<UStaticMesh>(MeshPaths[Plan.Mesh].ResolveObject()) : nullptr;
		if (Mesh)
		{
			UStaticMeshComponent* Component = CreateComponent<UStaticMeshComponent>(Ctx);
			Component->SetRelativeTransform(Plan.Transform);
			Component->SetStaticMesh(Mesh);
			Component->SetCollisionProfileName(UCollisionProfile::NoCollision_ProfileName);
			Component->SetCanEverAffectNavigation(false);
			Component->RegisterComponent();
		}

		if (Ctx.ShouldYield())
		{
			return Planned.IsValidIndex(Next) ? EMapForgeApplyResult::Continue : EMapForgeApplyResult::Done;
		}
	}
	return EMapForgeApplyResult::Done;
}

void UMapForgeRealizer_AnchorLights::SetContentHidden(bool bHide)
{
	// The instance hides primitives; lights are not primitives.
	for (UPointLightComponent* Light : Lights)
	{
		if (IsValid(Light))
		{
			Light->SetVisibility(!bHide);
		}
	}
}

void UMapForgeRealizer_AnchorLights::ResetPreparedData()
{
	Planned.Reset();
	MeshPaths.Reset();
	Next = 0;
	Lights.Reset();
}
