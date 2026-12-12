#include "Debug/MapForgeDebug.h"

#include "Debug/MapForgeStats.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeMapType.h"
#include "Realization/MapForgeInstance.h"
#include "Realization/MapForgeRealizer_NavMesh.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "World/MapForgeTravelComponent.h"

DEFINE_STAT(STAT_MapForge_SubsystemTick);
DEFINE_STAT(STAT_MapForge_RealizationStep);
DEFINE_STAT(STAT_MapForge_Generate);
DEFINE_STAT(STAT_MapForge_DebugOverlay);
DEFINE_STAT(STAT_MapForge_LiveInstances);
DEFINE_STAT(STAT_MapForge_GeneratingInstances);
DEFINE_STAT(STAT_MapForge_ClientInstances);
DEFINE_STAT(STAT_MapForge_RealizingInstances);
DEFINE_STAT(STAT_MapForge_Travellers);
DEFINE_STAT(STAT_MapForge_Prewarms);
DEFINE_STAT(STAT_MapForge_RealizationApplyMs);
DEFINE_STAT(STAT_MapForge_RealizationBudgetMs);

namespace UE::MapForge::Debug::Private
{
	static bool bOverlay = false;
	static bool bRegions = true;
	static bool bPaths = true;
	static bool bPOIs = true;
	static bool bPortals = true;
	static bool bAnchors = true;
	static bool bBounds = true;
	static bool bLabels = true;
	static bool bHeightField = false;
	static FString Mask;
	static float LabelDistance = 15000.f;
	static float HeightOffset = 60.f;
	static float Thickness = 0.f;

	static FAutoConsoleVariableRef CVarOverlay(TEXT("MapForge.Debug.Overlay"), bOverlay,
		TEXT("Draws the layout of every live MapForge instance in game worlds (regions, paths, POIs, portals, anchors). The MapForge.Debug.Overlay.* variables pick what."));
	static FAutoConsoleVariableRef CVarRegions(TEXT("MapForge.Debug.Overlay.Regions"), bRegions, TEXT("Runtime overlay: region outlines."));
	static FAutoConsoleVariableRef CVarPaths(TEXT("MapForge.Debug.Overlay.Paths"), bPaths, TEXT("Runtime overlay: paths with their width."));
	static FAutoConsoleVariableRef CVarPOIs(TEXT("MapForge.Debug.Overlay.POIs"), bPOIs, TEXT("Runtime overlay: POI footprints."));
	static FAutoConsoleVariableRef CVarPortals(TEXT("MapForge.Debug.Overlay.Portals"), bPortals, TEXT("Runtime overlay: portal pads and directions."));
	static FAutoConsoleVariableRef CVarAnchors(TEXT("MapForge.Debug.Overlay.Anchors"), bAnchors, TEXT("Runtime overlay: anchors (including those realizers added) with their radius."));
	static FAutoConsoleVariableRef CVarBounds(TEXT("MapForge.Debug.Overlay.Bounds"), bBounds, TEXT("Runtime overlay: layout bounds and playable boundary."));
	static FAutoConsoleVariableRef CVarLabels(TEXT("MapForge.Debug.Overlay.Labels"), bLabels, TEXT("Runtime overlay: text labels near the camera (see LabelDistance)."));
	static FAutoConsoleVariableRef CVarHeightField(TEXT("MapForge.Debug.Overlay.HeightField"), bHeightField, TEXT("Runtime overlay: heightfield grid coloured by height."));
	static FAutoConsoleVariableRef CVarMask(TEXT("MapForge.Debug.Overlay.Mask"), Mask, TEXT("Runtime overlay: colours a grid by this layout mask (empty = none)."));
	static FAutoConsoleVariableRef CVarLabelDistance(TEXT("MapForge.Debug.Overlay.LabelDistance"), LabelDistance, TEXT("Runtime overlay: labels farther than this from the camera are hidden, cm."));
	static FAutoConsoleVariableRef CVarHeightOffset(TEXT("MapForge.Debug.Overlay.HeightOffset"), HeightOffset, TEXT("Runtime overlay: height of the lines above the terrain, cm."));
	static FAutoConsoleVariableRef CVarThickness(TEXT("MapForge.Debug.Overlay.Thickness"), Thickness, TEXT("Runtime overlay: line thickness (0 = one pixel)."));

	const TCHAR* LifecycleName(EMapForgeInstanceLifecycle Lifecycle)
	{
		static const TCHAR* Names[] = { TEXT("Rolled"), TEXT("Generating"), TEXT("Active"), TEXT("Dormant"), TEXT("Unloaded") };
		return Names[FMath::Clamp(int32(Lifecycle), 0, 4)];
	}

	FString HashText(uint64 Hash)
	{
		return Hash ? UE::MapForge::LayoutHashToString(Hash) : FString(TEXT("-"));
	}
}

bool UE::MapForge::Debug::IsOverlayEnabled()
{
	return Private::bOverlay;
}

FMapForgeOverlayOptions UE::MapForge::Debug::GetOverlayOptions()
{
	using namespace Private;
	FMapForgeOverlayOptions Options;
	Options.bRegions = bRegions;
	Options.bPaths = bPaths;
	Options.bPOIs = bPOIs;
	Options.bPortals = bPortals;
	Options.bAnchors = bAnchors;
	Options.bBounds = bBounds;
	Options.bLabels = bLabels;
	Options.bHeightField = bHeightField;
	Options.Mask = Mask.IsEmpty() ? NAME_None : FName(*Mask);
	Options.HeightOffset = HeightOffset;
	Options.Thickness = FMath::Max(Thickness, 0.f);
	return Options;
}

float UE::MapForge::Debug::GetLabelDistance()
{
	return Private::LabelDistance;
}

FBox UE::MapForge::Debug::GetInstanceWorldBox(const AMapForgeInstance& Instance)
{
	const TSharedPtr<const FMapLayout> Layout = Instance.GetLayout();
	if (!Layout.IsValid() || !Layout->Header.Bounds.bIsValid)
	{
		return FBox(ForceInit);
	}
	const FBox2D& B = Layout->Header.Bounds;
	const FVector2f Range = Layout->HeightField.IsValid() ? Layout->HeightField.GetHeightRange() : FVector2f(0.f, 0.f);
	const FBox Local(FVector(B.Min.X, B.Min.Y, Range.X), FVector(B.Max.X, B.Max.Y, FMath::Max(Range.Y, Range.X + 100.f)));
	return Local.TransformBy(Instance.GetActorTransform());
}

FMapForgePlayerDebugReport UE::MapForge::Debug::MakePlayerReport(const UMapForgeSubsystem& Subsystem, const APlayerController& Player)
{
	using namespace Private;
	using UE::MapForge::NodeUtil::Pos2D;

	FMapForgePlayerDebugReport Report;
	Report.PlayerName = Player.GetName();
	const APawn* Pawn = Player.GetPawn();
	Report.bHasPawn = Pawn != nullptr;
	Report.PawnLocation = Pawn ? Pawn->GetActorLocation() : FVector::ZeroVector;

	const UWorld* World = Subsystem.GetWorld();
	const bool bClient = World && World->GetNetMode() == NM_Client;
	AMapForgeInstance* Instance = nullptr;
	if (bClient)
	{
		Report.Node = Subsystem.GetLocalPlayerNode();
		if (const FMapForgeClientInstance* Client = Subsystem.FindClientInstance(Report.Node))
		{
			Instance = Client->Instance;
			Report.LayoutHash = Client->LayoutHash;
			Report.CollisionHash = Client->CollisionHash;
		}
	}
	else if (Subsystem.HasSession())
	{
		Report.Node = Subsystem.GetPlayerInstance(&Player);
		if (!Report.Node.IsNone())
		{
			Report.bHasInfo = true;
			Report.Info = Subsystem.GetInstanceInfo(Report.Node);
			Instance = Report.Info.Instance;
			Report.LayoutHash = Report.Info.LayoutHash;
			Report.CollisionHash = Subsystem.GetCollisionHash(Report.Node);
		}
	}

	// Outside a session (a preview's PIE copy) or between instances: the instance whose bounds hold the pawn.
	if (!Instance && Pawn && World)
	{
		for (TActorIterator<AMapForgeInstance> It(const_cast<UWorld*>(World)); It; ++It)
		{
			const FBox Box = GetInstanceWorldBox(**It);
			const FVector& P = Report.PawnLocation;
			if (Box.IsValid && P.X >= Box.Min.X && P.X <= Box.Max.X && P.Y >= Box.Min.Y && P.Y <= Box.Max.Y)
			{
				Instance = *It;
				Report.LayoutHash = Instance->GetLayout()->Header.LayoutHash;
				break;
			}
		}
	}

	if (UMapForgeTravelComponent* Travel = Player.FindComponentByClass<UMapForgeTravelComponent>())
	{
		Report.Travel = Travel->GetDebugString();
	}

	if (!Instance)
	{
		return Report;
	}
	Report.MapTypeName = GetNameSafe(Instance->GetMapType());
	Report.Realization = Instance->GetRealizationProgress();
	Report.RealizerLines = Instance->GetStats().ToLines();
	if (const UMapForgeRealizer_NavMesh* NavMesh = Instance->FindRealizer<UMapForgeRealizer_NavMesh>())
	{
		Report.NavMesh = NavMesh->IsNavMeshReady() ? TEXT("ready") : TEXT("building");
	}

	const TSharedPtr<const FMapLayout> Layout = Instance->GetLayout();
	if (!Layout.IsValid() || !Pawn)
	{
		return Report;
	}
	const FTransform InstanceTransform = Instance->GetActorTransform();
	const FVector Local3 = InstanceTransform.InverseTransformPosition(Report.PawnLocation);
	const FVector2D Local(Local3.X, Local3.Y);
	auto OnTerrain = [&](const FVector2D& P, float ZOffset)
	{
		return InstanceTransform.TransformPosition(FVector(P.X, P.Y, Layout->HeightField.SampleHeight(P) + ZOffset));
	};

	for (const FMapRegion& Region : Layout->Regions)
	{
		if (UE::MapForge::Geometry::IsPointInPolygon(Region.Polygon, Local))
		{
			Report.bInRegion = true;
			Report.RegionId = Region.Id;
			Report.RegionTags = Region.Tags.ToStringSimple();
			Report.RegionAreaLevel = Region.AreaLevel;
			for (const FVector2D& P : Region.Polygon)
			{
				Report.RegionOutline.Add(OnTerrain(P, 100.f));
			}
			break;
		}
	}

	const FMapPortal* Nearest = nullptr;
	double NearestDistSq = TNumericLimits<double>::Max();
	for (const FMapPortal& Portal : Layout->Portals)
	{
		const double DistSq = FVector2D::DistSquared(Pos2D(Portal.Transform), Local);
		if (DistSq < NearestDistSq)
		{
			NearestDistSq = DistSq;
			Nearest = &Portal;
		}
	}
	if (Nearest)
	{
		Report.bHasPortal = true;
		Report.PortalKey = Nearest->Key;
		Report.PortalLocation = OnTerrain(Pos2D(Nearest->Transform), 100.f);
		Report.PortalDistance = FMath::Sqrt(NearestDistSq);
		if (!Subsystem.HasSession() || Report.Node.IsNone())
		{
			Report.PortalLink = bClient ? TEXT("(links are known to the server)") : TEXT("(no session)");
		}
		else if (const FMapForgeRolledLink* Link = Subsystem.FindLink(Report.Node, Nearest->Key))
		{
			Report.PortalLink = FString::Printf(TEXT("-> %s.%s"), *Link->ToNode.ToString(), *Link->ToPortal.ToString());
			Report.bPortalLocked = !Subsystem.AreLinkConditionsMet(*Link, &Player, &Report.PortalLockReason);
		}
		else
		{
			Report.PortalLink = TEXT("sealed");
		}
	}
	return Report;
}

TArray<FString> FMapForgePlayerDebugReport::ToLines() const
{
	using namespace UE::MapForge::Debug::Private;
	TArray<FString> Lines;
	Lines.Add(FString::Printf(TEXT("Player %s%s"), *PlayerName, bHasPawn ? *FString::Printf(TEXT(" at %s"), *PawnLocation.ToCompactString()) : TEXT(" (no pawn)")));
	if (!Travel.IsEmpty())
	{
		Lines.Add(FString::Printf(TEXT("Travel: %s"), *Travel));
	}
	if (Node.IsNone() && MapTypeName.IsEmpty())
	{
		Lines.Add(TEXT("Not in a MapForge instance."));
		return Lines;
	}
	Lines.Add(FString::Printf(TEXT("Instance %s (%s)%s"), Node.IsNone() ? TEXT("(preview)") : *Node.ToString(), *MapTypeName,
		bHasInfo ? *FString::Printf(TEXT(": %s, seed %d, slot %d, %d player(s), %d traveller(s)"), LifecycleName(Info.Lifecycle), Info.Seed, Info.Slot, Info.PlayerCount, Info.TravellerCount) : TEXT("")));
	Lines.Add(FString::Printf(TEXT("Layout hash %s, collision hash %s"), *HashText(LayoutHash), *HashText(CollisionHash)));
	if (!Realization.IsEmpty())
	{
		Lines.Add(FString::Printf(TEXT("Realization: %s%s"), *Realization, NavMesh.IsEmpty() ? TEXT("") : *FString::Printf(TEXT(", NavMesh %s"), *NavMesh)));
	}
	if (bInRegion)
	{
		Lines.Add(FString::Printf(TEXT("Region %s: area level %d, %s"), *RegionId.ToString(), RegionAreaLevel, RegionTags.IsEmpty() ? TEXT("no tags") : *RegionTags));
	}
	else if (bHasPawn)
	{
		Lines.Add(TEXT("Region: none under the pawn"));
	}
	if (bHasPortal)
	{
		Lines.Add(FString::Printf(TEXT("Nearest portal '%s' %.0f m away %s%s"), *PortalKey.ToString(), PortalDistance / 100.0, *PortalLink,
			bPortalLocked ? *FString::Printf(TEXT(" [locked: %s]"), *PortalLockReason) : TEXT("")));
	}
	return Lines;
}
