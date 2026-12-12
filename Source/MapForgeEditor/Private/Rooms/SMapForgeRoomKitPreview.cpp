#include "Rooms/SMapForgeRoomKitPreview.h"

#include "CanvasTypes.h"
#include "EditorViewportClient.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Graph/MapForgeExecutor.h"
#include "Graph/MapForgeGraph.h"
#include "Nodes/MapForgeNode_LayoutOutput.h"
#include "Nodes/MapForgeNodes_Rooms.h"
#include "PrimitiveDrawingUtils.h"
#include "Rooms/MapForgeRoomEditorUtil.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Rooms/MapForgeRoomPlacement.h"
#include "SceneView.h"
#include "Styling/AppStyle.h"
#include "UObject/Package.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MapForgeRoomKitPreview"

namespace UE::MapForge::Editor::RoomKitPreviewPrivate
{
	const FName GrammarName(TEXT("Grammar"));
	const FName PlaceName(TEXT("Place"));
	const FName OutputName(TEXT("Output"));

	const UMapForgeRoomModule* ResolveModule(const FMapRoomPlacement& Room)
	{
		return Cast<UMapForgeRoomModule>(Room.Module.ResolveObject());
	}

	/** Socket transform in layout space: as the Room Kit realizer places caps and doors. */
	FTransform SocketTransform(const UMapForgeRoomModule& Module, const FTransform& Room, int32 Socket)
	{
		using namespace UE::MapForge;
		const FMapForgeRoomSocket& S = Module.Sockets[Socket];
		const Rooms::FPose Pose = Rooms::FPose::FromTransform(Room);
		const FVector2D Location = Pose.TransformPoint(S.Location);
		return FTransform(FRotator(0.0, Rooms::NormalizeYaw(Pose.Yaw + S.Yaw), 0.0), FVector(Location.X, Location.Y, 0.0));
	}

	FString ShortTag(const FGameplayTag& Tag)
	{
		return Tag.IsValid() ? Tag.GetTagName().ToString().Replace(TEXT("MapForge.Room."), TEXT("")) : TEXT("?");
	}
}

class FMapForgeRoomKitPreviewClient : public FEditorViewportClient
{
public:
	FMapForgeRoomKitPreviewClient(FPreviewScene& InPreviewScene, const TSharedRef<SMapForgeRoomKitPreview>& InViewport)
		: FEditorViewportClient(nullptr, &InPreviewScene, StaticCastSharedRef<SEditorViewport>(InViewport))
		, Preview(&InViewport.Get())
	{
		SetRealtime(true);
		EngineShowFlags.SetGrid(false);
		DrawHelper.bDrawGrid = false;
		DrawHelper.bDrawPivot = false;
		bUsingOrbitCamera = true;
		SetViewLocation(FVector(-5000.0, -5000.0, 6000.0));
		SetViewRotation(FRotator(-45.0, 45.0, 0.0));
	}

	virtual void Tick(float DeltaSeconds) override
	{
		FEditorViewportClient::Tick(DeltaSeconds);
		if (DeltaSeconds > 0.f && PreviewScene && PreviewScene->GetWorld())
		{
			PreviewScene->GetWorld()->Tick(LEVELTICK_All, DeltaSeconds);
		}
	}

	virtual bool ShouldScaleCameraSpeedByDistance() const override { return true; }
	virtual FLinearColor GetBackgroundColor() const override { return FLinearColor(0.03f, 0.03f, 0.035f); }

	virtual void Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI) override
	{
		FEditorViewportClient::Draw(View, PDI);
		if (!bShowOverlay)
		{
			return;
		}
		using namespace UE::MapForge;
		using namespace UE::MapForge::Editor::RoomKitPreviewPrivate;
		const FMapRoomGraph& Placed = Preview->Rooms;
		constexpr uint8 Depth = SDPG_Foreground;
		constexpr double Z = 3.0;
		for (int32 R = 0; R < Placed.Rooms.Num(); ++R)
		{
			const FMapRoomPlacement& Room = Placed.Rooms[R];
			const UMapForgeRoomModule* Module = ResolveModule(Room);
			if (!Module)
			{
				continue;
			}
			const Rooms::FPose Pose = Rooms::FPose::FromTransform(Room.Transform);
			const TArray<FVector2D> Outline = Rooms::TransformPolygon(Module->Footprint, Pose);
			const FLinearColor RoomColor = Room.MainPathIndex != INDEX_NONE ? FLinearColor(0.3f, 0.85f, 0.45f) : FLinearColor(0.45f, 0.6f, 0.85f);
			for (int32 I = 0; I < Outline.Num(); ++I)
			{
				const FVector2D& A = Outline[I];
				const FVector2D& B = Outline[(I + 1) % Outline.Num()];
				PDI->DrawLine(FVector(A.X, A.Y, Z), FVector(B.X, B.Y, Z), RoomColor, Depth, 2.f);
			}
			for (int32 S = 0; S < Module->Sockets.Num(); ++S)
			{
				const FTransform T = SocketTransform(*Module, Room.Transform, S);
				const bool bUsed = Room.UsedSockets.Contains(S);
				const bool bPortal = Room.PortalSocket == S;
				const FLinearColor Color = bPortal ? FLinearColor(0.2f, 0.6f, 1.f) : bUsed ? FLinearColor(0.2f, 1.f, 0.3f) : FLinearColor(0.5f, 0.5f, 0.5f);
				const FVector Side = T.GetRotation().GetRightVector() * Module->Sockets[S].Width * 0.5;
				const FVector Center = T.GetLocation() + FVector(0.0, 0.0, Z);
				PDI->DrawLine(Center - Side, Center + Side, Color, Depth, bUsed ? 4.f : 2.f);
				if (bPortal)
				{
					DrawDirectionalArrow(PDI, T.ToMatrixNoScale() * FTranslationMatrix(FVector(0.0, 0.0, Z)), Color, 200.f, 30.f, Depth, 2.f);
				}
			}
		}
	}

	virtual void DrawCanvas(FViewport& InViewport, FSceneView& View, FCanvas& Canvas) override
	{
		FEditorViewportClient::DrawCanvas(InViewport, View, Canvas);
		if (!bShowOverlay || !GEngine)
		{
			return;
		}
		using namespace UE::MapForge;
		using namespace UE::MapForge::Editor::RoomKitPreviewPrivate;
		const float DPI = Canvas.GetDPIScale();
		const FMapRoomGraph& Placed = Preview->Rooms;
		for (int32 R = 0; R < Placed.Rooms.Num(); ++R)
		{
			const FMapRoomPlacement& Room = Placed.Rooms[R];
			const UMapForgeRoomModule* Module = ResolveModule(Room);
			if (!Module || Module->Footprint.IsEmpty())
			{
				continue;
			}
			FBox2D Bounds(ForceInit);
			for (const FVector2D& P : Rooms::TransformPolygon(Module->Footprint, Rooms::FPose::FromTransform(Room.Transform)))
			{
				Bounds += P;
			}
			FVector2D Pixel;
			if (View.WorldToPixel(FVector(Bounds.GetCenter().X, Bounds.GetCenter().Y, 20.0), Pixel))
			{
				const FString Portal = Room.PortalKey.IsNone() ? FString() : FString::Printf(TEXT(" -> %s"), *Room.PortalKey.ToString());
				const FString Text = FString::Printf(TEXT("%d %s: %s%s"), R, *ShortTag(Room.Role), *Module->GetName(), *Portal);
				Canvas.DrawShadowedString(float(Pixel.X / DPI), float(Pixel.Y / DPI), *Text, GEngine->GetSmallFont(), FLinearColor(0.9f, 0.9f, 0.85f));
			}
		}
	}

	SMapForgeRoomKitPreview* Preview;
	bool bShowOverlay = true;
};

void SMapForgeRoomKitPreview::Construct(const FArguments& InArgs, UMapForgeRoomKit* InKit)
{
	Kit = InKit;
	BuildGraph();
	SEditorViewport::Construct(SEditorViewport::FArguments());
	Assemble();
}

SMapForgeRoomKitPreview::~SMapForgeRoomKitPreview()
{
	ClearSpawned();
	if (ViewportClient)
	{
		ViewportClient->Viewport = nullptr;
	}
}

void SMapForgeRoomKitPreview::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(Graph);
	Collector.AddReferencedObject(Grammar);
	Collector.AddReferencedObject(Placement);
}

TSharedRef<FEditorViewportClient> SMapForgeRoomKitPreview::MakeEditorViewportClient()
{
	ViewportClient = MakeShared<FMapForgeRoomKitPreviewClient>(PreviewScene, SharedThis(this));
	return ViewportClient.ToSharedRef();
}

void SMapForgeRoomKitPreview::BuildGraph()
{
	using namespace UE::MapForge::Editor::RoomKitPreviewPrivate;
	Graph = NewObject<UMapForgeGraph>(GetTransientPackage(), NAME_None, RF_Transient);
	Grammar = Cast<UMapForgeNode_RoomGrammar>(Graph->AddNode(UMapForgeNode_RoomGrammar::StaticClass(), GrammarName));
	Placement = Cast<UMapForgeNode_PlaceRoomModules>(Graph->AddNode(UMapForgeNode_PlaceRoomModules::StaticClass(), PlaceName));
	Graph->AddNode(UMapForgeNode_LayoutOutput::StaticClass(), OutputName);
	if (Placement)
	{
		Placement->Kit = Kit.Get();
	}
	Graph->AddLink(GrammarName, TEXT("RoomGraph"), PlaceName, TEXT("RoomGraph"));
	for (const TCHAR* Pin : { TEXT("RoomGraph"), TEXT("Domain"), TEXT("HeightField"), TEXT("Portals"), TEXT("Regions"), TEXT("Anchors") })
	{
		Graph->AddLink(PlaceName, Pin, OutputName, Pin);
	}
	Graph->AddLink(PlaceName, TEXT("Walkable"), OutputName, TEXT("Masks"));
}

void SMapForgeRoomKitPreview::Assemble()
{
	Rooms = FMapRoomGraph();
	ClearSpawned();
	if (!Graph || !Placement || !Kit.IsValid())
	{
		Status = LOCTEXT("NoKit", "No kit.");
		return;
	}
	Placement->Kit = Kit.Get();

	// Compiling snapshots the kit and its modules, so edits made since the last run are picked up.
	TArray<FMapForgeDiagnostic> Diagnostics;
	FMapForgeGenerateRequest Request;
	Request.Graph = Graph->Compile(Diagnostics);
	Request.Seed = Seed;
	Request.MapTypeId = TEXT("RoomKitTestAssembly");
	Request.bParallel = false;
	Request.MaxAttempts = 8;
	auto FirstProblem = [](TConstArrayView<FMapForgeDiagnostic> List)
	{
		for (EMapForgeSeverity Severity : { EMapForgeSeverity::Error, EMapForgeSeverity::Warning })
		{
			for (const FMapForgeDiagnostic& D : List)
			{
				if (D.Severity == Severity)
				{
					return D.Message;
				}
			}
		}
		return FString();
	};
	if (!Request.Graph)
	{
		Status = FText::Format(LOCTEXT("CompileFailed", "The kit cannot be used: {0}"), FText::FromString(FirstProblem(Diagnostics)));
		if (ViewportClient) { ViewportClient->Invalidate(); }
		return;
	}

	const FMapForgeGenerateResult Result = FMapForgeExecutor::Generate(Request);
	if (!Result.IsSuccess())
	{
		Status = FText::Format(LOCTEXT("AssemblyFailed", "Seed {0}: {1} after {2} attempts. {3}"), Seed,
			FText::FromString(UE::MapForge::GenerateStatusToString(Result.Status)), Result.Attempts, FText::FromString(FirstProblem(Result.Diagnostics)));
		if (ViewportClient) { ViewportClient->Invalidate(); }
		return;
	}
	Rooms = Result.Layout.Rooms;
	int32 Capped = 0;
	for (const FMapRoomPlacement& Room : Rooms.Rooms)
	{
		if (const UMapForgeRoomModule* Module = UE::MapForge::Editor::RoomKitPreviewPrivate::ResolveModule(Room))
		{
			Capped += Module->Sockets.Num() - Room.UsedSockets.Num();
		}
	}
	Status = FText::Format(LOCTEXT("AssemblyDone", "Seed {0}: {1} rooms, {2} connections, {3} capped sockets   |   {4} search steps, {5} backtracks, attempt {6}, {7} ms"),
		Seed, Rooms.Rooms.Num(), Rooms.Connections.Num(), Capped, Rooms.PlacementSteps, Rooms.PlacementBacktracks, Result.Attempts,
		FText::AsNumber(FMath::RoundToInt(Result.TotalMilliseconds)));
	if (bShowPrefabs)
	{
		SpawnPieces();
	}
	if (!bFramedOnce)
	{
		bFramedOnce = true;
		FrameDungeon();
	}
	if (ViewportClient)
	{
		ViewportClient->Invalidate();
	}
}

void SMapForgeRoomKitPreview::ClearSpawned()
{
	for (const TWeakObjectPtr<AActor>& Actor : Spawned)
	{
		if (Actor.IsValid())
		{
			Actor->Destroy();
		}
	}
	Spawned.Reset();
}

AActor* SMapForgeRoomKitPreview::SpawnPiece(const TSoftClassPtr<AActor>& Class, const FTransform& Transform)
{
	UClass* Loaded = Class.LoadSynchronous();
	if (!Loaded || Loaded->HasAnyClassFlags(CLASS_Abstract))
	{
		return nullptr;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AActor* Actor = PreviewScene.GetWorld()->SpawnActor<AActor>(Loaded, Transform, Params);
	if (Actor)
	{
		Spawned.Add(Actor);
	}
	return Actor;
}

void SMapForgeRoomKitPreview::SpawnPieces()
{
	using namespace UE::MapForge::Editor::RoomKitPreviewPrivate;
	const UMapForgeRoomKit* K = Kit.Get();
	if (!K)
	{
		return;
	}
	for (const FMapRoomPlacement& Room : Rooms.Rooms)
	{
		const UMapForgeRoomModule* Module = ResolveModule(Room);
		if (!Module)
		{
			continue;
		}
		SpawnPiece(Module->Prefab, Room.Transform);
		for (int32 S = 0; S < Module->Sockets.Num(); ++S)
		{
			if (Room.UsedSockets.Contains(S))
			{
				continue;
			}
			if (const FMapForgeRoomCap* Cap = K->FindCap(Module->Sockets[S].SizeTag))
			{
				SpawnPiece(Cap->WallCap, SocketTransform(*Module, Room.Transform, S));
			}
		}
	}
	for (const FMapRoomConnection& Connection : Rooms.Connections)
	{
		if (!Rooms.Rooms.IsValidIndex(Connection.RoomA))
		{
			continue;
		}
		const FMapRoomPlacement& Room = Rooms.Rooms[Connection.RoomA];
		const UMapForgeRoomModule* Module = ResolveModule(Room);
		if (!Module || !Module->Sockets.IsValidIndex(Connection.SocketA))
		{
			continue;
		}
		if (const FMapForgeRoomCap* Cap = K->FindCap(Module->Sockets[Connection.SocketA].SizeTag); Cap && !Cap->Door.IsNull())
		{
			SpawnPiece(Cap->Door, SocketTransform(*Module, Room.Transform, Connection.SocketA));
		}
	}
}

void SMapForgeRoomKitPreview::FrameDungeon()
{
	if (!ViewportClient)
	{
		return;
	}
	using namespace UE::MapForge;
	FBox Box(ForceInit);
	for (const FMapRoomPlacement& Room : Rooms.Rooms)
	{
		if (const UMapForgeRoomModule* Module = Editor::RoomKitPreviewPrivate::ResolveModule(Room))
		{
			for (const FVector2D& P : UE::MapForge::Rooms::TransformPolygon(Module->Footprint, UE::MapForge::Rooms::FPose::FromTransform(Room.Transform)))
			{
				Box += FVector(P.X, P.Y, 0.0);
			}
		}
	}
	if (Box.IsValid)
	{
		ViewportClient->FocusViewportOnBox(Box.ExpandBy(FVector(200.0, 200.0, 400.0)), /*bInstant*/ true);
	}
}

void SMapForgeRoomKitPreview::PopulateViewportOverlays(TSharedRef<SOverlay> Overlay)
{
	SEditorViewport::PopulateViewportOverlays(Overlay);

	Overlay->AddSlot()
	.VAlign(VAlign_Top)
	.HAlign(HAlign_Left)
	.Padding(6.f)
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("FloatingBorder"))
		.Padding(4.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.f, 0.f, 4.f, 0.f)
			[
				SNew(STextBlock).Text(LOCTEXT("Seed", "Seed"))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).MinDesiredWidth(80.f)
				[
					SNew(SSpinBox<int32>)
					.MinValue(0)
					.Delta(1)
					.Value_Lambda([this] { return Seed; })
					.OnValueCommitted_Lambda([this](int32 Value, ETextCommit::Type)
					{
						if (Value != Seed)
						{
							Seed = Value;
							Assemble();
						}
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Reroll", "Reroll"))
				.ToolTipText(LOCTEXT("RerollTip", "Assemble with a new random seed."))
				.OnClicked_Lambda([this] { Seed = FMath::Rand() & 0xFFFFF; Assemble(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Assemble", "Assemble"))
				.ToolTipText(LOCTEXT("AssembleTip", "Assemble again with the current seed."))
				.OnClicked_Lambda([this] { Assemble(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Frame", "Frame"))
				.ToolTipText(LOCTEXT("FrameTip", "Frame the dungeon (F)."))
				.OnClicked_Lambda([this] { FrameDungeon(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10.f, 0.f, 0.f, 0.f)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("AutoTip", "Assemble again whenever the kit, one of its modules or the settings change."))
				.IsChecked_Lambda([this] { return bAutoAssemble ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bAutoAssemble = State == ECheckBoxState::Checked; })
				[
					SNew(STextBlock).Text(LOCTEXT("Auto", "Auto"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 0.f, 0.f)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("PrefabsTip", "Spawn the module prefabs, wall caps and door frames."))
				.IsChecked_Lambda([this] { return bShowPrefabs ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					bShowPrefabs = State == ECheckBoxState::Checked;
					ClearSpawned();
					if (bShowPrefabs)
					{
						SpawnPieces();
					}
				})
				[
					SNew(STextBlock).Text(LOCTEXT("Prefabs", "Prefabs"))
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 0.f, 0.f)
			[
				SNew(SCheckBox)
				.ToolTipText(LOCTEXT("OverlayTip", "Draw the placed footprints, the sockets (green: connected, grey: capped, blue: portal) and room labels."))
				.IsChecked_Lambda([this] { return !ViewportClient || ViewportClient->bShowOverlay ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					if (ViewportClient)
					{
						ViewportClient->bShowOverlay = State == ECheckBoxState::Checked;
						ViewportClient->Invalidate();
					}
				})
				[
					SNew(STextBlock).Text(LOCTEXT("Overlay", "Overlay"))
				]
			]
		]
	];

	Overlay->AddSlot()
	.VAlign(VAlign_Bottom)
	.HAlign(HAlign_Left)
	.Padding(6.f)
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("FloatingBorder"))
		.Padding(6.f)
		[
			SNew(STextBlock)
			.AutoWrapText(true)
			.Text_Lambda([this] { return Status; })
		]
	];
}

#undef LOCTEXT_NAMESPACE
