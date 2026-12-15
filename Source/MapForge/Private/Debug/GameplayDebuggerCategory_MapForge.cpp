#include "Debug/GameplayDebuggerCategory_MapForge.h"

#if WITH_GAMEPLAY_DEBUGGER_MENU

#include "Debug/MapForgeDebug.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "InputCoreTypes.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeSubsystem.h"
#include "Realization/MapForgeInstance.h"
#include "World/MapForgeTravelComponent.h"

namespace UE::MapForge::GameplayDebuggerPrivate
{
	FString Hash(uint64 Value)
	{
		return Value ? UE::MapForge::LayoutHashToString(Value) : FString(TEXT("-"));
	}

	const TCHAR* LifecycleColor(EMapForgeInstanceLifecycle Lifecycle)
	{
		switch (Lifecycle)
		{
		case EMapForgeInstanceLifecycle::Active: return TEXT("{green}");
		case EMapForgeInstanceLifecycle::Generating: return TEXT("{yellow}");
		case EMapForgeInstanceLifecycle::Dormant: return TEXT("{cyan}");
		default: return TEXT("{grey}");
		}
	}

	const TCHAR* LifecycleName(EMapForgeInstanceLifecycle Lifecycle)
	{
		static const TCHAR* Names[] = { TEXT("Rolled"), TEXT("Generating"), TEXT("Active"), TEXT("Dormant"), TEXT("Unloaded") };
		return Names[FMath::Clamp(int32(Lifecycle), 0, 4)];
	}
}

FGameplayDebuggerCategory_MapForge::FGameplayDebuggerCategory_MapForge()
{
	bShowOnlyWithDebugActor = false;
	CollectDataInterval = 0.25f;
	SetDataPackReplication<FRepData>(&DataPack);
	BindKeyPress(FGameplayDebuggerInputHandlerConfig(TEXT("ToggleOverlay"), EKeys::O.GetFName(), FGameplayDebuggerInputModifier::Shift), this, &FGameplayDebuggerCategory_MapForge::ToggleOverlay);
	BindKeyPress(FGameplayDebuggerInputHandlerConfig(TEXT("ToggleTimings"), EKeys::T.GetFName(), FGameplayDebuggerInputModifier::Shift), this, &FGameplayDebuggerCategory_MapForge::ToggleRealizerTimings);
}

TSharedRef<FGameplayDebuggerCategory> FGameplayDebuggerCategory_MapForge::MakeInstance()
{
	return MakeShareable(new FGameplayDebuggerCategory_MapForge());
}

void FGameplayDebuggerCategory_MapForge::FRepData::Serialize(FArchive& Ar)
{
	Ar << Node;
	Ar << LayoutHash;
	Ar << CollisionHash;
	Ar << RealizerLines;
}

void FGameplayDebuggerCategory_MapForge::ToggleOverlay()
{
	if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(TEXT("MapForge.Debug.Overlay")))
	{
		Var->Set(!Var->GetBool(), ECVF_SetByConsole);
	}
}

void FGameplayDebuggerCategory_MapForge::ToggleRealizerTimings()
{
	bShowRealizerTimings = !bShowRealizerTimings;
}

void FGameplayDebuggerCategory_MapForge::CollectData(APlayerController* OwnerPC, AActor* DebugActor)
{
	using namespace UE::MapForge::GameplayDebuggerPrivate;

	UMapForgeSubsystem* Subsystem = OwnerPC ? UMapForgeSubsystem::Get(OwnerPC) : nullptr;
	if (!Subsystem)
	{
		return;
	}
	// A selected player pawn is debugged instead of the debugging player.
	APlayerController* Target = OwnerPC;
	if (const APawn* Pawn = Cast<APawn>(DebugActor))
	{
		if (APlayerController* PC = Cast<APlayerController>(Pawn->GetController()))
		{
			Target = PC;
		}
	}
	const FMapForgePlayerDebugReport Report = UE::MapForge::Debug::MakePlayerReport(*Subsystem, *Target);

	if (Subsystem->HasSession())
	{
		AddTextLine(FString::Printf(TEXT("{white}Session {yellow}%s{white}, world seed {yellow}%d"), *GetNameSafe(Subsystem->GetWorldAsset()), Subsystem->GetRolledWorld().WorldSeed));
		for (const FMapForgeInstanceInfo& Info : Subsystem->GetAllInstanceInfos())
		{
			AddTextLine(FString::Printf(TEXT("%s %s%s{white}  %s  seed %d  slot %d  players %d  travellers %d  hash %s"),
				Info.WorldNode == Report.Node ? TEXT("{yellow}>") : TEXT(" "), LifecycleColor(Info.Lifecycle), *Info.WorldNode.ToString(),
				LifecycleName(Info.Lifecycle), Info.Seed, Info.Slot, Info.PlayerCount, Info.TravellerCount, *Hash(Info.LayoutHash)));
		}
		if (Subsystem->IsReadyCheckRunning())
		{
			AddTextLine(TEXT("{orange}Ready check running"));
		}
	}
	else
	{
		AddTextLine(TEXT("{grey}No MapForge session on the server."));
	}

	AddTextLine(FString::Printf(TEXT("{white}Player {yellow}%s{white}%s"), *Report.PlayerName,
		Report.bHasPawn ? *FString::Printf(TEXT(" at %s"), *Report.PawnLocation.ToCompactString()) : TEXT(" (no pawn)")));
	if (!Report.Travel.IsEmpty())
	{
		AddTextLine(FString::Printf(TEXT("{white}Travel (server): %s%s"), Report.Travel == TEXT("idle") ? TEXT("{grey}") : TEXT("{orange}"), *Report.Travel));
	}
	if (Report.MapTypeName.IsEmpty())
	{
		AddTextLine(TEXT("{grey}Not in a MapForge instance."));
	}
	else
	{
		AddTextLine(FString::Printf(TEXT("{white}Instance {yellow}%s{white} (%s), layout %s, collision %s"), Report.Node.IsNone() ? TEXT("(preview)") : *Report.Node.ToString(),
			*Report.MapTypeName, *Hash(Report.LayoutHash), *Hash(Report.CollisionHash)));
		AddTextLine(FString::Printf(TEXT("{white}Realization: {yellow}%s%s"), *Report.Realization,
			Report.NavMesh.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("{white}, NavMesh %s%s"), Report.NavMesh == TEXT("ready") ? TEXT("{green}") : TEXT("{orange}"), *Report.NavMesh)));
		if (Report.bInRegion)
		{
			AddTextLine(FString::Printf(TEXT("{white}Region {yellow}%s{white}: area level {yellow}%d{white}, %s"), *Report.RegionId.ToString(), Report.RegionAreaLevel,
				Report.RegionTags.IsEmpty() ? TEXT("no tags") : *Report.RegionTags));
		}
		else if (Report.bHasPawn)
		{
			AddTextLine(TEXT("{grey}No region under the pawn."));
		}
		if (Report.bHasPortal)
		{
			AddTextLine(FString::Printf(TEXT("{white}Nearest portal {yellow}%s{white} %.0f m %s%s"), *Report.PortalKey.ToString(), Report.PortalDistance / 100.0, *Report.PortalLink,
				Report.bPortalLocked ? *FString::Printf(TEXT(" {red}[locked: %s]"), *Report.PortalLockReason) : TEXT("")));
		}
	}

	if (Report.RegionOutline.Num() >= 3)
	{
		TArray<FVector> Closed;
		Closed.Reserve(Report.RegionOutline.Num() + 1);
		Closed.Append(Report.RegionOutline);
		Closed.Add(Report.RegionOutline[0]);
		AddShape(FGameplayDebuggerShape::MakePolyline(Closed, 6.f, FColor::Yellow));
	}
	if (Report.bHasPortal && Report.bHasPawn)
	{
		AddShape(FGameplayDebuggerShape::MakeArrow(Report.PawnLocation, Report.PortalLocation, 80.f, 4.f, Report.bPortalLocked ? FColor::Red : FColor::Cyan,
			Report.PortalKey.ToString()));
	}
	if (const AMapForgeInstance* Instance = Report.bHasInfo ? Report.Info.Instance.Get() : nullptr)
	{
		const FBox Box = UE::MapForge::Debug::GetInstanceWorldBox(*Instance);
		if (Box.IsValid)
		{
			AddShape(FGameplayDebuggerShape::MakeBox(Box.GetCenter(), Box.GetExtent(), 4.f, FColor::Green));
		}
	}

	DataPack.Node = Report.Node;
	DataPack.LayoutHash = Report.LayoutHash;
	DataPack.CollisionHash = Report.CollisionHash;
	DataPack.RealizerLines = Report.RealizerLines;
}

void FGameplayDebuggerCategory_MapForge::DrawData(APlayerController* OwnerPC, FGameplayDebuggerCanvasContext& CanvasContext)
{
	using namespace UE::MapForge::GameplayDebuggerPrivate;

	if (bShowRealizerTimings)
	{
		for (const FString& Line : DataPack.RealizerLines)
		{
			CanvasContext.Printf(TEXT("{grey}  %s"), *Line);
		}
	}

	// On a client: the local copy against the server's.
	const UWorld* World = OwnerPC ? OwnerPC->GetWorld() : nullptr;
	const UMapForgeSubsystem* Subsystem = OwnerPC ? UMapForgeSubsystem::Get(OwnerPC) : nullptr;
	if (World && Subsystem && World->GetNetMode() == NM_Client)
	{
		if (const UMapForgeTravelComponent* Travel = OwnerPC->FindComponentByClass<UMapForgeTravelComponent>())
		{
			CanvasContext.Printf(TEXT("{white}Travel (client): %s"), *Travel->GetDebugString());
		}
		const FName Node = DataPack.Node.IsNone() ? Subsystem->GetLocalPlayerNode() : DataPack.Node;
		if (const FMapForgeClientInstance* Client = Subsystem->FindClientInstance(Node))
		{
			const bool bLayoutMatch = Client->LayoutHash == DataPack.LayoutHash;
			const bool bCollisionMatch = Client->CollisionHash == DataPack.CollisionHash;
			CanvasContext.Printf(TEXT("{white}Local copy of {yellow}%s{white}: %s%s"), *Node.ToString(),
				Client->bRealized ? TEXT("realized") : Client->Instance ? *Client->Instance->GetRealizationProgress() : TEXT("generating"),
				Client->bFromSnapshot ? TEXT(" {orange}(from the server's snapshot)") : TEXT(""));
			CanvasContext.Printf(TEXT("{white}  layout %s%s{white}, collision %s%s"), bLayoutMatch ? TEXT("{green}") : TEXT("{red}"), *Hash(Client->LayoutHash),
				bCollisionMatch ? TEXT("{green}") : TEXT("{red}"), *Hash(Client->CollisionHash));
			if (!bLayoutMatch || !bCollisionMatch)
			{
				CanvasContext.Printf(TEXT("{red}  server: layout %s, collision %s"), *Hash(DataPack.LayoutHash), *Hash(DataPack.CollisionHash));
			}
		}
		else if (!Node.IsNone())
		{
			CanvasContext.Printf(TEXT("{red}No local copy of %s."), *Node.ToString());
		}
	}

	CanvasContext.Printf(TEXT("{grey}Shift+O: overlay %s, Shift+T: realizer timings %s"), UE::MapForge::Debug::IsOverlayEnabled() ? TEXT("on") : TEXT("off"),
		bShowRealizerTimings ? TEXT("on") : TEXT("off"));
}

#endif // WITH_GAMEPLAY_DEBUGGER_MENU
