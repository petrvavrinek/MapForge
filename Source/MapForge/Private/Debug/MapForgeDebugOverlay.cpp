#include "Debug/MapForgeDebugOverlay.h"

#include "Components/LineBatchComponent.h"
#include "Debug/DebugDrawService.h"
#include "Debug/MapForgeDebug.h"
#include "Debug/MapForgeStats.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Preview/MapForgePreviewActor.h"
#include "Realization/MapForgeInstance.h"
#include "SceneInterface.h"
#include "SceneView.h"

bool UMapForgeDebugOverlaySubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if UE_BUILD_SHIPPING
	return false;
#else
	return Super::ShouldCreateSubsystem(Outer);
#endif
}

bool UMapForgeDebugOverlaySubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UMapForgeDebugOverlaySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	DrawHandle = UDebugDrawService::Register(TEXT("Game"), FDebugDrawDelegate::CreateUObject(this, &UMapForgeDebugOverlaySubsystem::DrawLabels));
}

void UMapForgeDebugOverlaySubsystem::Deinitialize()
{
	UDebugDrawService::Unregister(DrawHandle);
	DrawHandle.Reset();
	while (!Entries.IsEmpty())
	{
		RemoveEntry(Entries.Num() - 1);
	}
	Super::Deinitialize();
}

TStatId UMapForgeDebugOverlaySubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UMapForgeDebugOverlaySubsystem, STATGROUP_Tickables);
}

void UMapForgeDebugOverlaySubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UpdateOverlay();
}

void UMapForgeDebugOverlaySubsystem::RemoveEntry(int32 Index)
{
	if (ULineBatchComponent* Lines = Entries[Index].Lines)
	{
		if (Lines->IsRegistered())
		{
			Lines->UnregisterComponent();
		}
		Lines->MarkAsGarbage();
	}
	Entries.RemoveAtSwap(Index);
}

void UMapForgeDebugOverlaySubsystem::UpdateOverlay()
{
	SCOPE_CYCLE_COUNTER(STAT_MapForge_DebugOverlay);
	UWorld* World = GetWorld();
	if (!UE::MapForge::Debug::IsOverlayEnabled() || !World || World->bIsTearingDown)
	{
		while (!Entries.IsEmpty())
		{
			RemoveEntry(Entries.Num() - 1);
		}
		return;
	}

	// Gone or emptied instances lose their overlay.
	for (int32 I = Entries.Num() - 1; I >= 0; --I)
	{
		const AMapForgeInstance* Instance = Entries[I].Instance.Get();
		if (!IsValid(Instance) || !Instance->GetLayout().IsValid())
		{
			RemoveEntry(I);
		}
	}

	const FMapForgeOverlayOptions Options = UE::MapForge::Debug::GetOverlayOptions();
	const uint32 Signature = Options.GetSignature();
	for (TActorIterator<AMapForgeInstance> It(World); It; ++It)
	{
		AMapForgeInstance* Instance = *It;
		// Server instance actors on clients carry no layout; previews draw their own overlay.
		if (!IsValid(Instance) || !Instance->GetLayout().IsValid() || Cast<AMapForgePreviewActor>(Instance->GetAttachParentActor()))
		{
			continue;
		}
		FMapForgeDebugOverlayEntry* Entry = Entries.FindByPredicate([Instance](const FMapForgeDebugOverlayEntry& E) { return E.Instance == Instance; });
		if (!Entry)
		{
			Entry = &Entries.AddDefaulted_GetRef();
			Entry->Instance = Instance;
		}
		if (!Entry->Lines || Entry->Layout != Instance->GetLayout() || Entry->Signature != Signature || Entry->bRealized != Instance->IsRealized())
		{
			Rebuild(*Entry, *Instance, Options);
			Entry->Signature = Signature;
		}
		const bool bVisible = !Instance->IsContentHidden();
		if (Entry->Lines->IsVisible() != bVisible)
		{
			Entry->Lines->SetVisibility(bVisible);
		}
	}
}

void UMapForgeDebugOverlaySubsystem::Rebuild(FMapForgeDebugOverlayEntry& Entry, AMapForgeInstance& Instance, const FMapForgeOverlayOptions& InOptions)
{
	if (!Entry.Lines)
	{
		// Owned by the subsystem, not the instance: the instance's components feed its collision hash and its hiding.
		Entry.Lines = NewObject<ULineBatchComponent>(this, NAME_None, RF_Transient);
		Entry.Lines->bCalculateAccurateBounds = false;
		Entry.Lines->RegisterComponentWithWorld(GetWorld());
	}
	Entry.Layout = Instance.GetLayout();
	Entry.bRealized = Instance.IsRealized();

	// Once realized, the anchors include those realizers added (markers inside prefabs).
	TArray<FMapAnchor> Anchors;
	FMapForgeOverlayOptions Options = InOptions;
	if (Entry.bRealized)
	{
		Instance.GatherAnchors(Anchors);
		Options.AnchorsOverride = &Anchors;
	}
	FMapForgeOverlayBuilder Builder(*Entry.Layout, Instance.GetActorTransform(), Options);
	Builder.BuildLayout();

	Entry.Lines->Flush();
	Entry.Lines->DrawLines(Builder.Lines);
	Entry.Lines->UpdateBounds();
	Entry.LineCount = Builder.Lines.Num();
	Entry.Labels = MoveTemp(Builder.Labels);
}

void UMapForgeDebugOverlaySubsystem::DrawLabels(UCanvas* Canvas, APlayerController* PC)
{
	if (!Canvas || !Canvas->SceneView || Entries.IsEmpty() || !UE::MapForge::Debug::IsOverlayEnabled())
	{
		return;
	}
	// The service is global: draw only into views of this world.
	const FSceneViewFamily* Family = Canvas->SceneView->Family;
	if (!Family || !Family->Scene || Family->Scene->GetWorld() != GetWorld())
	{
		return;
	}
	const FVector ViewOrigin = Canvas->SceneView->ViewMatrices.GetViewOrigin();
	const double MaxDistSq = FMath::Square(double(UE::MapForge::Debug::GetLabelDistance()));
	UFont* Font = GEngine ? GEngine->GetSmallFont() : nullptr;
	for (const FMapForgeDebugOverlayEntry& Entry : Entries)
	{
		const AMapForgeInstance* Instance = Entry.Instance.Get();
		if (!Instance || Instance->IsContentHidden())
		{
			continue;
		}
		for (const FMapForgeOverlayLabel& Label : Entry.Labels)
		{
			if (FVector::DistSquared(Label.Location, ViewOrigin) > MaxDistSq)
			{
				continue;
			}
			const FVector Screen = Canvas->Project(Label.Location);
			if (Screen.Z <= 0.0)
			{
				continue; // Behind the camera.
			}
			float Width = 0.f, Height = 0.f;
			Canvas->StrLen(Font, Label.Text, Width, Height);
			Canvas->SetDrawColor(Label.Color);
			Canvas->DrawText(Font, Label.Text, Screen.X - Width * 0.5f, Screen.Y - Height * 0.5f);
		}
	}
}

int32 UMapForgeDebugOverlaySubsystem::GetLineCount(const AMapForgeInstance* Instance) const
{
	const FMapForgeDebugOverlayEntry* Entry = Entries.FindByPredicate([Instance](const FMapForgeDebugOverlayEntry& E) { return E.Instance == Instance; });
	return Entry ? Entry->LineCount : 0;
}

TConstArrayView<FMapForgeOverlayLabel> UMapForgeDebugOverlaySubsystem::GetLabels(const AMapForgeInstance* Instance) const
{
	const FMapForgeDebugOverlayEntry* Entry = Entries.FindByPredicate([Instance](const FMapForgeDebugOverlayEntry& E) { return E.Instance == Instance; });
	return Entry ? TConstArrayView<FMapForgeOverlayLabel>(Entry->Labels) : TConstArrayView<FMapForgeOverlayLabel>();
}
