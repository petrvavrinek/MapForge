#include "Preview/MapForgePreviewActor.h"

#include "Async/Async.h"
#include "Components/LineBatchComponent.h"
#include "Components/SceneComponent.h"
#include "Components/TextRenderComponent.h"
#include "Debug/MapForgeOverlay.h"
#include "MapForgeGameplayTags.h"
#include "Util/MapForgeGeometry.h"
#include "Util/MapForgeNodeUtil.h"
#include "Graph/MapForgeCompiledGraph.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeInspect.h"
#include "Layout/MapForgeLayoutHash.h"
#include "MapForgeMapType.h"
#include "MapForgeModule.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Realization/MapForgeInstance.h"
#include "Tasks/Task.h"

#if WITH_EDITOR
AMapForgePreviewActor::FOnPreviewGenerated AMapForgePreviewActor::OnPreviewGenerated;
AMapForgePreviewActor::FOnPreviewRealized AMapForgePreviewActor::OnPreviewRealized;
AMapForgePreviewActor::FOnPlaySeedRequested AMapForgePreviewActor::OnPlaySeedRequested;
FString AMapForgePreviewActor::PlaySeedActorPath;
#endif

AMapForgePreviewActor::AMapForgePreviewActor()
{
	PrimaryActorTick.bCanEverTick = false;
	bIsEditorOnlyActor = true;

	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	Overlay = CreateDefaultSubobject<ULineBatchComponent>(TEXT("Overlay"), /*bTransient*/ true);
	Overlay->SetupAttachment(RootComponent);
	Overlay->bCalculateAccurateBounds = true;
}

void AMapForgePreviewActor::Generate()
{
	CancelPending();
	// Regenerating removes the old realized content right away; the new layout is realized when it arrives.
	if (Instance)
	{
		Instance->Teardown();
	}
	RealizerTimings.Reset();
	GenerateStartSeconds = FPlatformTime::Seconds();

	UMapForgeGraph* Graph = GetPreviewGraph();
	if (!Graph)
	{
		Status = TEXT("No Map Type (or its Graph is empty).");
		UE_LOG(LogMapForge, Warning, TEXT("%s: %s"), *GetActorNameOrLabel(), *Status);
		return;
	}
	// The Map Type's settings belong to its graph; a graph override without that Map Type uses the request defaults.
	const UMapForgeMapType* Settings = MapType && MapType->Graph == Graph ? MapType.Get() : nullptr;

	TArray<FMapForgeDiagnostic> CompileDiagnostics;
	const TSharedPtr<const FMapForgeCompiledGraph> Compiled = Graph->Compile(CompileDiagnostics, Settings ? Settings->CombineOverrides(VariableOverrides) : VariableOverrides);
	UE::MapForge::LogDiagnostics(CompileDiagnostics, FString::Printf(TEXT("%s compile: "), *GetActorNameOrLabel()));
	if (!Compiled)
	{
		Status = TEXT("Graph failed to compile (see Messages / Output Log).");
		Messages.Reset();
		for (const FMapForgeDiagnostic& D : CompileDiagnostics)
		{
			Messages.Add(D.ToString());
		}
#if WITH_EDITOR
		FMapForgeGenerateResult Failed;
		Failed.Status = EMapForgeGenerateStatus::Error;
		Failed.Diagnostics = CompileDiagnostics;
		OnPreviewGenerated.Broadcast(this, Failed);
#endif
		return;
	}

	FMapForgeGenerateRequest Request;
	Request.Graph = Compiled;
	Request.Seed = Seed;
	if (Settings)
	{
		Request.MapTypeId = Settings->GetMapTypeId();
		Request.MaxAttempts = Settings->MaxAttempts;
	}
	else
	{
		Request.MapTypeId = Graph->GetFName();
	}
	Request.CancelFlag = MakeShared<std::atomic<bool>>(false);
	// Editor-only actor: keep every node's output shapes for the graph editor's "inspect node".
	Request.bCaptureInspectShapes = true;
	// And which node made each element, for clicking overlay elements.
	Request.bRecordProducers = true;
	PendingCancel = Request.CancelFlag;

	const int32 RequestId = ++LatestRequestId;
	Status = FString::Printf(TEXT("Generating seed %d..."), Seed);

	TWeakObjectPtr<AMapForgePreviewActor> WeakThis(this);
	UE::Tasks::Launch(TEXT("MapForgePreviewGenerate"), [Request = MoveTemp(Request), CompileDiagnostics, WeakThis, RequestId]()
	{
		TSharedRef<FMapForgeGenerateResult> Result = MakeShared<FMapForgeGenerateResult>(FMapForgeExecutor::Generate(Request));
		Result->Diagnostics.Insert(CompileDiagnostics, 0);
		AsyncTask(ENamedThreads::GameThread, [WeakThis, RequestId, Result]()
		{
			if (AMapForgePreviewActor* This = WeakThis.Get())
			{
				This->OnGenerationComplete(RequestId, Result);
			}
		});
	});
}

void AMapForgePreviewActor::PlayThisSeed()
{
#if WITH_EDITOR
	if (!OnPlaySeedRequested.ExecuteIfBound(this))
	{
		UE_LOG(LogMapForge, Warning, TEXT("%s: Play This Seed needs the MapForge editor module."), *GetActorNameOrLabel());
	}
#endif
}

void AMapForgePreviewActor::Reroll()
{
	Seed = int32(FPlatformTime::Cycles() ^ uint32(FMath::Rand()) ^ (uint32(Seed) * 0x9e3779b9u)) & 0x7fffffff;
	Generate();
}

void AMapForgePreviewActor::Clear()
{
	CancelPending();
	DestroyInstance();
	LastResult.Reset();
	RealizerTimings.Reset();
	GenerationStatus.Reset();
	Status = TEXT("Cleared.");
	LayoutHash.Reset();
	Attempts = 0;
	TotalMilliseconds = 0.f;
	NodeTimings.Reset();
	Messages.Reset();
	Redraw();
}

void AMapForgePreviewActor::RealizeAgain()
{
	Status = GenerationStatus;
	GenerateStartSeconds = 0.0;
	Realize();
	Redraw();
}

UMapForgeGraph* AMapForgePreviewActor::GetPreviewGraph() const
{
	if (GraphOverride)
	{
		return GraphOverride;
	}
	return MapType ? MapType->Graph.Get() : nullptr;
}

void AMapForgePreviewActor::SetGraphOverride(UMapForgeGraph* InGraph)
{
	GraphOverride = InGraph;
}

void AMapForgePreviewActor::SetInspectedNode(const FGuid& NodeGuid)
{
	if (InspectedNode != NodeGuid)
	{
		InspectedNode = NodeGuid;
		Redraw();
	}
}

TArray<FName> AMapForgePreviewActor::GetMaskNames() const
{
	TArray<FName> Names = { NAME_None };
	if (LastResult.IsValid())
	{
		for (const FMapMask& Mask : LastResult->Layout.Masks)
		{
			Names.Add(Mask.Name);
		}
	}
	return Names;
}

void AMapForgePreviewActor::PrintLayoutSummary()
{
	using namespace UE::MapForge;

	if (!LastResult.IsValid() || !LastResult->IsSuccess())
	{
		UE_LOG(LogMapForge, Log, TEXT("%s: no layout to print."), *GetActorNameOrLabel());
		return;
	}
	const FMapLayout& L = LastResult->Layout;
	UE_LOG(LogMapForge, Log, TEXT("%s: seed %d, hash %s, %d regions, %d paths, %d POIs, %d portals, %d anchors, %d masks"),
		*GetActorNameOrLabel(), L.Header.Seed, *LayoutHashToString(L.Header.LayoutHash),
		L.Regions.Num(), L.Paths.Num(), L.POIs.Num(), L.Portals.Num(), L.Anchors.Num(), L.Masks.Num());
	for (const FMapPortal& P : L.Portals)
	{
		const FVector2D Pos = NodeUtil::Pos2D(P.Transform);
		UE_LOG(LogMapForge, Log, TEXT("  Portal %s %-10s %s at (%.0f, %.0f) -> %s"), *P.Id.ToString(), *P.Key.ToString(), *P.Kind.ToString(), Pos.X, Pos.Y, *P.Link.TargetPortalKey.ToString());
	}
	for (const FMapPOI& P : L.POIs)
	{
		const FVector2D Pos = NodeUtil::Pos2D(P.Transform);
		UE_LOG(LogMapForge, Log, TEXT("  POI    %s %s r=%.0f L%d at (%.0f, %.0f), %d anchors"), *P.Id.ToString(), *P.Type.ToString(), P.Footprint.Radius, P.AreaLevel, Pos.X, Pos.Y, P.Anchors.Num());
	}
	for (const FMapPath& P : L.Paths)
	{
		double Length = 0.0;
		for (int32 I = 1; I < P.Points.Num(); ++I) { Length += FVector2D::Distance(P.Points[I - 1].Pos, P.Points[I].Pos); }
		UE_LOG(LogMapForge, Log, TEXT("  Path   %s %s %d points, %.0f m%s"), *P.Id.ToString(), *P.Type.ToString(), P.Points.Num(), Length / 100.0, P.bClosed ? TEXT(" (closed)") : TEXT(""));
	}
	for (const FMapAnchor& A : L.Anchors)
	{
		const FVector2D Pos = NodeUtil::Pos2D(A.Transform);
		UE_LOG(LogMapForge, Log, TEXT("  Anchor %s %s r=%.0f L%d at (%.0f, %.0f)"), *A.Id.ToString(), *A.Tag.ToString(), A.Radius, A.AreaLevel, Pos.X, Pos.Y);
	}
}

void AMapForgePreviewActor::ClearLabels()
{
	for (UTextRenderComponent* Label : Labels)
	{
		if (Label)
		{
			Label->DestroyComponent();
		}
	}
	Labels.Reset();
}

void AMapForgePreviewActor::AddLabel(const FVector& WorldLocation, const FString& Text, const FColor& Color)
{
	if (Labels.Num() >= 512)
	{
		return;
	}
	// Transient and not an instance component: never saved, never dirties the level.
	UTextRenderComponent* Label = NewObject<UTextRenderComponent>(this, NAME_None, RF_Transient);
	Label->SetupAttachment(RootComponent);
	Label->SetHorizontalAlignment(EHTA_Center);
	Label->SetVerticalAlignment(EVRTA_TextCenter);
	Label->SetWorldSize(LabelSize);
	Label->SetTextRenderColor(Color);
	Label->SetText(FText::FromString(Text));
	Label->RegisterComponent();
	// Lying flat, readable from above.
	Label->SetWorldLocationAndRotation(WorldLocation, FRotator(90.0, 180.0, 0.0));
	Labels.Add(Label);
}

void AMapForgePreviewActor::BeginPlay()
{
	Super::BeginPlay();
	// The editor preview's content is never copied into PIE; regenerate the same seed in the game world.
	if (!GetWorld() || !GetWorld()->IsGameWorld())
	{
		return;
	}
#if WITH_EDITOR
	if (!PlaySeedActorPath.IsEmpty())
	{
		// "Play this seed": only the preview that asked plays, in full, with the players at its start.
		if (UWorld::RemovePIEPrefix(GetPathName()) != PlaySeedActorPath)
		{
			return;
		}
		Stage = EMapForgePreviewStage::Full;
		bPlacePlayersAtStart = true;
		Generate();
		return;
	}
#endif
	if (bGenerateOnBeginPlay)
	{
		Generate();
	}
}

void AMapForgePreviewActor::Destroyed()
{
	CancelPending();
	DestroyInstance();
	Super::Destroyed();
}

void AMapForgePreviewActor::BeginDestroy()
{
	CancelPending();
	Super::BeginDestroy();
}

#if WITH_EDITOR
void AMapForgePreviewActor::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	if (PropertyChangedEvent.GetMemberPropertyName() == GET_MEMBER_NAME_CHECKED(ThisClass, Stage))
	{
		// Re-realize the cached layout at the new stage; no need to regenerate it.
		RealizeAgain();
		return;
	}
	// Overlay toggles and draw settings only need a redraw of the cached result.
	Redraw();
}

void AMapForgePreviewActor::PostEditMove(bool bFinished)
{
	Super::PostEditMove(bFinished);
	if (bFinished)
	{
		Redraw();
	}
}
#endif

void AMapForgePreviewActor::CancelPending()
{
	if (PendingCancel)
	{
		PendingCancel->store(true);
		PendingCancel.Reset();
	}
}

void AMapForgePreviewActor::OnGenerationComplete(int32 RequestId, TSharedRef<FMapForgeGenerateResult> Result)
{
	if (RequestId != LatestRequestId)
	{
		return; // A newer request superseded this one.
	}
	PendingCancel.Reset();

	if (Result->Status == EMapForgeGenerateStatus::Cancelled)
	{
		return;
	}

	Attempts = Result->Attempts;
	TotalMilliseconds = float(Result->TotalMilliseconds);
	LayoutHash = Result->IsSuccess() ? UE::MapForge::LayoutHashToString(Result->Layout.Header.LayoutHash) : FString();
	Status = FString::Printf(TEXT("%s: seed %d, %d attempt(s), %.1f ms"),
		UE::MapForge::GenerateStatusToString(Result->Status), Seed, Result->Attempts, Result->TotalMilliseconds);

	NodeTimings.Reset();
	for (const FMapForgeNodeTiming& Timing : Result->NodeTimings)
	{
		NodeTimings.Add(FString::Printf(TEXT("%-40s %8.2f ms"), *Timing.NodeTitle, Timing.Milliseconds));
	}
	Messages.Reset();
	for (const FMapForgeDiagnostic& D : Result->Diagnostics)
	{
		if (D.NodeGuid.IsValid() || D.Severity != EMapForgeSeverity::Info)
		{
			Messages.Add(D.ToString());
		}
	}

	const FString Prefix = FString::Printf(TEXT("%s seed %d: "), *GetActorNameOrLabel(), Seed);
	UE::MapForge::LogDiagnostics(Result->Diagnostics, Prefix);
	UE_LOG(LogMapForge, Log, TEXT("%s%s, hash %s"), *Prefix, *Status, LayoutHash.IsEmpty() ? TEXT("-") : *LayoutHash);
	for (const FString& Line : NodeTimings)
	{
		UE_LOG(LogMapForge, Log, TEXT("%s  %s"), *Prefix, *Line);
	}

	LastResult = Result;
	GenerationStatus = Status;
	SelectedElementId = FMapForgeId();
	SelectedElement.Reset();
	Realize();
	Redraw();

#if WITH_EDITOR
	OnPreviewGenerated.Broadcast(this, *Result);
#endif
}

void AMapForgePreviewActor::Realize()
{
	RealizerTimings.Reset();
	if (Stage == EMapForgePreviewStage::LayoutOnly || !LastResult.IsValid() || !LastResult->IsSuccess())
	{
		DestroyInstance();
		return;
	}
	// The realizer stack and theme come from the Map Type (also when the graph editor overrides the graph).
	if (!MapType || MapType->Realizers.IsEmpty())
	{
		DestroyInstance();
		Status = GenerationStatus + TEXT(" | no realizers (set the Map Type's Realizers, e.g. Reset To Default Realizers)");
		return;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	if (!Instance)
	{
		FActorSpawnParameters Params;
		// Transient: never saved and never dirties the level. DuplicateTransient: not copied into PIE.
		Params.ObjectFlags = RF_Transient | RF_DuplicateTransient;
		Params.OverrideLevel = GetLevel();
		Params.bNoFail = true;
		Instance = World->SpawnActor<AMapForgeInstance>(AMapForgeInstance::StaticClass(), GetActorTransform(), Params);
		if (!Instance)
		{
			Status = GenerationStatus + TEXT(" | could not spawn the map instance");
			return;
		}
#if WITH_EDITOR
		Instance->SetActorLabel(GetActorLabel() + TEXT("_Instance"), /*bMarkDirty*/ false);
#endif
		Instance->AttachToActor(this, FAttachmentTransformRules::KeepWorldTransform);
		Instance->OnRealized.AddUObject(this, &AMapForgePreviewActor::OnInstanceRealized);
	}

	FMapForgeRealizeOptions Options;
	Options.MaxStage = Stage == EMapForgePreviewStage::Terrain ? EMapForgeRealizerStage::Terrain : EMapForgeRealizerStage::Full;
	Options.BudgetMilliseconds = World->IsGameWorld() ? PlayBudgetMilliseconds : 0.f;
	// Aliasing pointer: the instance keeps the whole result alive while it uses the layout.
	const TSharedPtr<const FMapLayout> Layout(LastResult, &LastResult->Layout);
	if (Instance->StartRealization(Layout, *MapType, Options))
	{
		Status = GenerationStatus + TEXT(" | realizing...");
	}
	else
	{
		Status = GenerationStatus + TEXT(" | no realizer enabled for this stage");
	}
}

void AMapForgePreviewActor::OnInstanceRealized(AMapForgeInstance* InInstance)
{
	if (InInstance != Instance)
	{
		return;
	}
	const FMapForgeRealizationStats& Stats = InInstance->GetStats();
	RealizerTimings = Stats.ToLines();
	if (GenerateStartSeconds > 0.0 && LastResult.IsValid())
	{
		// Wall time includes waiting for frames (the realization is driven by the ticker and the world tick).
		constexpr double BudgetMilliseconds = 3000.0;
		const double WallMilliseconds = (FPlatformTime::Seconds() - GenerateStartSeconds) * 1000.0;
		RealizerTimings.Add(FString::Printf(TEXT("Generate -> fully realized: %.1f ms wall (layout %.1f ms + realization %.1f ms) | budget %.0f ms: %s"),
			WallMilliseconds, LastResult->TotalMilliseconds, Stats.TotalMilliseconds, BudgetMilliseconds, WallMilliseconds <= BudgetMilliseconds ? TEXT("OK") : TEXT("OVER")));
		GenerateStartSeconds = 0.0;
	}
	for (const FString& Message : Stats.Messages)
	{
		Messages.Add(Message);
	}
	Status = FString::Printf(TEXT("%s | realized in %.1f ms (%d components, %d prefab actors)"), *GenerationStatus, Stats.TotalMilliseconds, InInstance->GetRealizedComponentCount(), InInstance->GetRealizedActorCount());
	const FString Prefix = FString::Printf(TEXT("%s seed %d: "), *GetActorNameOrLabel(), Seed);
	for (const FString& Line : RealizerTimings)
	{
		UE_LOG(LogMapForge, Log, TEXT("%s  %s"), *Prefix, *Line);
	}
	// Terrain replaces the heightfield grid overlay.
	Redraw();
#if WITH_EDITOR
	OnPreviewRealized.Broadcast(this);
#endif

	UWorld* World = GetWorld();
	if (bPlacePlayersAtStart && World && World->IsGameWorld() && LastResult.IsValid())
	{
		const FMapLayout& Layout = LastResult->Layout;
		const FMapAnchor* Start = Layout.Anchors.FindByPredicate([](const FMapAnchor& A) { return A.Tag.MatchesTag(MapForgeTags::Anchor_PlayerStart); });
		if (Start)
		{
			const FVector2D P = UE::MapForge::NodeUtil::Pos2D(Start->Transform);
			const FTransform& Origin = InInstance->GetActorTransform();
			const FVector Location = Origin.TransformPosition(FVector(P.X, P.Y, Layout.HeightField.SampleHeight(P) + 150.0));
			const FRotator Rotation = Origin.TransformRotation(Start->Transform.GetRotation()).Rotator();
			int32 Index = 0;
			for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* PC = It->Get();
				APawn* Pawn = PC ? PC->GetPawn() : nullptr;
				if (!Pawn)
				{
					continue;
				}
				// Side by side for several local players.
				const FVector Offset = Rotation.RotateVector(FVector(0.0, 150.0 * Index++, 0.0));
				Pawn->TeleportTo(Location + Offset, FRotator(0.0, Rotation.Yaw, 0.0), /*bIsATest*/ false, /*bNoCheck*/ true);
				if (UPawnMovementComponent* Movement = Pawn->GetMovementComponent())
				{
					Movement->StopMovementImmediately();
				}
				PC->SetControlRotation(FRotator(0.0, Rotation.Yaw, 0.0));
			}
		}
	}
}

void AMapForgePreviewActor::DestroyInstance()
{
	if (Instance)
	{
		Instance->OnRealized.RemoveAll(this);
		Instance->Teardown();
		if (!Instance->IsActorBeingDestroyed())
		{
			Instance->Destroy(/*bNetForce*/ false, /*bShouldModifyLevel*/ false);
		}
		Instance = nullptr;
	}
}

void AMapForgePreviewActor::Redraw()
{
	if (!Overlay)
	{
		return;
	}
	Overlay->Flush();
	ClearLabels();

	if (!LastResult.IsValid() || !LastResult->IsSuccess())
	{
		return;
	}

	const FMapLayout& Layout = LastResult->Layout;
	// Inspecting a node: only its output shapes (plus the bounds for orientation).
	const bool bInspecting = InspectedNode.IsValid();
	// Realized terrain shows the heightfield itself; a mask overlay is still drawn on request.
	const bool bTerrainRealized = Instance && Instance->IsRealized();

	// Once realized, the anchors include those realizers added (markers inside prefabs).
	TArray<FMapAnchor> RealizedAnchors;
	if (bTerrainRealized)
	{
		Instance->GatherAnchors(RealizedAnchors);
	}

	FMapForgeOverlayOptions Options;
	Options.bBounds = bDrawBounds;
	Options.bRegions = bDrawRegions && !bInspecting;
	Options.bHeightField = bDrawHeightField && !bTerrainRealized && !bInspecting;
	Options.Mask = bInspecting ? NAME_None : OverlayMask;
	Options.bPaths = bDrawPaths && !bInspecting;
	Options.bPOIs = bDrawPOIs && !bInspecting;
	Options.bPortals = bDrawPortals && !bInspecting;
	Options.bAnchors = bDrawAnchors && !bInspecting;
	Options.bLabels = bDrawLabels;
	Options.HeightFieldResolution = HeightFieldDrawResolution;
	Options.HeightOffset = OverlayHeightOffset;
	Options.Thickness = LineThickness;
	Options.AnchorsOverride = bTerrainRealized ? &RealizedAnchors : nullptr;

	FMapForgeOverlayBuilder Builder(Layout, GetActorTransform(), Options);
	Builder.BuildLayout();

	for (const FMapForgeDebugShape& Shape : LastResult->DebugShapes)
	{
		if (bInspecting)
		{
			if (Shape.SourceNode != InspectedNode)
			{
				continue;
			}
		}
		else
		{
			const bool bIsPoints = Shape.Category == TEXT("Points");
			if (Shape.Category == UE::MapForge::Inspect::ShapeCategory || (bIsPoints && !bDrawPoints) || (!bIsPoints && !bDrawOtherDebugShapes))
			{
				continue;
			}
		}

		if (Shape.Type == EMapForgeDebugShapeType::Points)
		{
			for (const FVector2D& P : Shape.Points)
			{
				Overlay->DrawPoint(Builder.ToWorld(P, OverlayHeightOffset * 2.f), Shape.Color, FMath::Max(Shape.Size, 4.f), SDPG_World);
			}
		}
		else
		{
			Builder.AddStrip(Shape.Points, Shape.Type == EMapForgeDebugShapeType::Polygon, Shape.Color);
		}
	}

	// The clicked element: a thick ring (or outline) above everything else.
	if (SelectedElementId.IsValid())
	{
		using UE::MapForge::NodeUtil::Pos2D;
		TArray<FVector2D> Outline;
		bool bClosed = true;
		if (const FMapRegion* Region = Layout.Regions.FindByPredicate([&](const FMapRegion& E) { return E.Id == SelectedElementId; }))
		{
			Outline = Region->Polygon;
		}
		else if (const FMapPath* Path = Layout.Paths.FindByPredicate([&](const FMapPath& E) { return E.Id == SelectedElementId; }))
		{
			for (const FMapPathPoint& Point : Path->Points)
			{
				Outline.Add(Point.Pos);
			}
			bClosed = Path->bClosed;
		}
		else if (const FMapPOI* POI = Layout.POIs.FindByPredicate([&](const FMapPOI& E) { return E.Id == SelectedElementId; }))
		{
			Outline = FMapForgeOverlayBuilder::MakeCircle(Pos2D(POI->Transform), FMath::Max(POI->Footprint.Radius, 600.f) + 150.0);
		}
		else if (const FMapPortal* Portal = Layout.Portals.FindByPredicate([&](const FMapPortal& E) { return E.Id == SelectedElementId; }))
		{
			Outline = FMapForgeOverlayBuilder::MakeCircle(Pos2D(Portal->Transform), 1100.0);
		}
		else if (const FMapRoomPlacement* Room = Layout.Rooms.Rooms.FindByPredicate([&](const FMapRoomPlacement& E) { return E.Id == SelectedElementId; }))
		{
			Outline = FMapForgeOverlayBuilder::MakeCircle(Pos2D(Room->Transform), 800.0);
		}
		else
		{
			const TArray<FMapAnchor>& AllAnchors = bTerrainRealized ? RealizedAnchors : Layout.Anchors;
			if (const FMapAnchor* Anchor = AllAnchors.FindByPredicate([&](const FMapAnchor& E) { return E.Id == SelectedElementId; }))
			{
				Outline = FMapForgeOverlayBuilder::MakeCircle(Pos2D(Anchor->Transform), FMath::Max(Anchor->Radius, 300.f) + 100.0);
			}
		}
		if (Outline.Num() >= 2)
		{
			const int32 First = Builder.Lines.Num();
			Builder.AddStrip(Outline, bClosed, FLinearColor(1.f, 1.f, 0.1f));
			for (int32 I = First; I < Builder.Lines.Num(); ++I)
			{
				Builder.Lines[I].Thickness = FMath::Max(LineThickness, 1.f) * 6.f;
				Builder.Lines[I].Start.Z += OverlayHeightOffset;
				Builder.Lines[I].End.Z += OverlayHeightOffset;
			}
		}
	}

	for (const FMapForgeOverlayLabel& Label : Builder.Labels)
	{
		AddLabel(Label.Location, Label.Text, Label.Color);
	}
	Overlay->DrawLines(Builder.Lines);
	Overlay->UpdateBounds();
}

void AMapForgePreviewActor::ClearSelectedElement()
{
	if (SelectedElementId.IsValid() || !SelectedElement.IsEmpty())
	{
		SelectedElementId = FMapForgeId();
		SelectedElement.Reset();
		Redraw();
	}
}

bool AMapForgePreviewActor::PickOverlayElement(const FVector& RayOrigin, const FVector& RayDirection)
{
	using UE::MapForge::NodeUtil::Pos2D;

	if (!LastResult.IsValid() || !LastResult->IsSuccess())
	{
		ClearSelectedElement();
		return false;
	}
	const FMapLayout& Layout = LastResult->Layout;
	const FMapHeightField& HF = Layout.HeightField;
	const FTransform ActorTransform = GetActorTransform();
	const FVector Origin = ActorTransform.InverseTransformPosition(RayOrigin);
	const FVector Dir = ActorTransform.InverseTransformVector(RayDirection).GetSafeNormal();
	const bool bRealized = Instance && Instance->IsRealized();

	auto Ground = [&](const FVector2D& P) { return double(HF.SampleHeight(P)); };

	struct FHit
	{
		FMapForgeId Id;
		double Score = TNumericLimits<double>::Max();
		FString Info;
	};
	FHit Best;
	/**
	 * Score = distance between the ray and the element, relative to the click tolerance there (< 1 is a hit).
	 * A small bias per kind prefers portals and anchors over the POI or room around them.
	 */
	auto Consider = [&](const FMapForgeId& Id, const FVector2D& P, double Radius, double Bias, TFunctionRef<FString()> MakeInfo)
	{
		const FVector Point(P.X, P.Y, Ground(P) + OverlayHeightOffset);
		const double Along = FMath::Max(FVector::DotProduct(Point - Origin, Dir), 1.0);
		const double Distance = FVector::Dist(Origin + Dir * Along, Point);
		const double Tolerance = FMath::Max(Radius, Along * 0.015);
		const double Score = Distance / Tolerance + Bias;
		if (Distance <= Tolerance && Score < Best.Score)
		{
			Best.Id = Id;
			Best.Score = Score;
			Best.Info = MakeInfo();
		}
	};
	const TMap<FMapForgeId, FString>& Producers = LastResult->ElementProducers;
	auto Common = [&](const TCHAR* Kind, const FMapForgeId& Id, int32 AreaLevel, const FString& TagText)
	{
		const FString* Producer = Producers.Find(Id);
		FString Out = FString::Printf(TEXT("%s %s\nTags: %s\nArea level: %d\nMade by: %s"), Kind, *Id.ToString(), TagText.IsEmpty() ? TEXT("-") : *TagText,
			AreaLevel, Producer ? **Producer : TEXT("a realizer (prefab marker)"));
		return Out;
	};

	if (bDrawPortals)
	{
		for (const FMapPortal& Portal : Layout.Portals)
		{
			Consider(Portal.Id, Pos2D(Portal.Transform), 900.0, 0.0, [&]()
			{
				FString Info = Common(TEXT("Portal"), Portal.Id, 0, Portal.Kind.ToString());
				Info += FString::Printf(TEXT("\nKey: %s"), *Portal.Key.ToString());
				if (!Portal.Link.WorldNodeId.IsNone() || !Portal.Link.TargetPortalKey.IsNone())
				{
					Info += FString::Printf(TEXT("\nLeads to: %s.%s"), *Portal.Link.WorldNodeId.ToString(), *Portal.Link.TargetPortalKey.ToString());
				}
				return Info;
			});
		}
	}
	if (bDrawAnchors)
	{
		TArray<FMapAnchor> AllAnchors;
		if (bRealized)
		{
			Instance->GatherAnchors(AllAnchors);
		}
		else
		{
			AllAnchors = Layout.Anchors;
		}
		for (const FMapAnchor& Anchor : AllAnchors)
		{
			Consider(Anchor.Id, Pos2D(Anchor.Transform), FMath::Max(double(Anchor.Radius), 250.0), 0.05, [&]()
			{
				FString Info = Common(TEXT("Anchor"), Anchor.Id, Anchor.AreaLevel, Anchor.Tag.ToString());
				Info += FString::Printf(TEXT("\nRadius: %.0f cm"), Anchor.Radius);
				if (const UScriptStruct* ParamsType = Anchor.Params.GetScriptStruct())
				{
					Info += FString::Printf(TEXT("\nParams: %s"), *ParamsType->GetName());
				}
				return Info;
			});
		}
	}
	if (bDrawPOIs)
	{
		for (const FMapPOI& POI : Layout.POIs)
		{
			Consider(POI.Id, Pos2D(POI.Transform), FMath::Max(double(POI.Footprint.Radius), 500.0), 0.2, [&]()
			{
				FString Info = Common(TEXT("POI"), POI.Id, POI.AreaLevel, POI.Type.ToString());
				Info += FString::Printf(TEXT("\nFootprint radius: %.0f cm, %d anchor(s)"), POI.Footprint.Radius, POI.Anchors.Num());
				const FString Content = !POI.Content.PrefabLevel.IsNull() ? POI.Content.PrefabLevel.GetAssetName()
					: (!POI.Content.PrefabActor.IsNull() ? POI.Content.PrefabActor.GetAssetName()
					: (POI.Content.ThemeKey.IsValid() ? POI.Content.ThemeKey.ToString() : FString()));
				if (!Content.IsEmpty())
				{
					Info += TEXT("\nContent: ") + Content;
				}
				return Info;
			});
		}
	}
	for (const FMapRoomPlacement& Room : Layout.Rooms.Rooms)
	{
		Consider(Room.Id, Pos2D(Room.Transform), 700.0, 0.3, [&]()
		{
			FString Info = Common(TEXT("Room"), Room.Id, 0, Room.Role.ToString());
			Info += FString::Printf(TEXT("\nModule: %s\nMain path index: %d, progress %.2f"), *Room.Module.GetAssetName(), Room.MainPathIndex, Room.Progress);
			if (!Room.PortalKey.IsNone())
			{
				Info += TEXT("\nPortal: ") + Room.PortalKey.ToString();
			}
			return Info;
		});
	}
	if (bDrawPaths)
	{
		for (const FMapPath& Path : Layout.Paths)
		{
			for (int32 I = 0; I < Path.Points.Num(); ++I)
			{
				Consider(Path.Id, Path.Points[I].Pos, FMath::Max(double(Path.Points[I].Width) * 0.5, 200.0), 0.4, [&]()
				{
					FString Info = Common(TEXT("Path"), Path.Id, 0, Path.Type.ToString());
					Info += FString::Printf(TEXT("\n%d points, width here %.0f cm%s"), Path.Points.Num(), Path.Points[I].Width, Path.bClosed ? TEXT(", closed") : TEXT(""));
					return Info;
				});
			}
		}
	}
	// Regions: where the ray meets the ground, if nothing else is close.
	if (!Best.Id.IsValid() && bDrawRegions && FMath::Abs(Dir.Z) > KINDA_SMALL_NUMBER)
	{
		double T = (0.0 - Origin.Z) / Dir.Z;
		for (int32 Iteration = 0; Iteration < 8 && T > 0.0; ++Iteration)
		{
			const FVector P = Origin + Dir * T;
			T = (Ground(FVector2D(P.X, P.Y)) - Origin.Z) / Dir.Z;
		}
		if (T > 0.0)
		{
			const FVector P = Origin + Dir * T;
			for (const FMapRegion& Region : Layout.Regions)
			{
				if (UE::MapForge::Geometry::IsPointInPolygon(Region.Polygon, FVector2D(P.X, P.Y)))
				{
					Best.Id = Region.Id;
					Best.Info = Common(TEXT("Region"), Region.Id, Region.AreaLevel, Region.Tags.ToStringSimple());
					break;
				}
			}
		}
	}

	if (!Best.Id.IsValid())
	{
		ClearSelectedElement();
		return false;
	}
	SelectedElementId = Best.Id;
	SelectedElement = MoveTemp(Best.Info);
	UE_LOG(LogMapForge, Log, TEXT("%s: selected %s"), *GetActorNameOrLabel(), *SelectedElement.Replace(TEXT("\n"), TEXT(" | ")));
	Redraw();
	return true;
}
