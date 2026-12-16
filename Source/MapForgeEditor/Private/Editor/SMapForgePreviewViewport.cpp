#include "Editor/SMapForgePreviewViewport.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "EditorViewportClient.h"
#include "Engine/Engine.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "Graph/MapForgeExecutor.h"
#include "Misc/ConfigCacheIni.h"
#include "Settings/EditorViewportSettings.h"
#include "Graph/MapForgeGraph.h"
#include "MapForgeMapType.h"
#include "Preview/MapForgePreviewActor.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MapForgePreviewViewport"

namespace UE::MapForge::Editor::Private
{
	const TCHAR* PreviewConfigSection = TEXT("MapForge.GraphEditorPreview");
	const TCHAR* CameraSpeedKey = TEXT("CameraSpeed");
	constexpr float MinCameraSpeed = 1.f;
	constexpr float MaxCameraSpeed = 1000.f;
	/** Maps are hundreds of metres across; the level editor's default (1) crawls. */
	constexpr float DefaultCameraSpeed = 64.f;
}

/**
 * A preview scene whose world has the same subsystems as a level open in the editor.
 * Asset preview worlds do not create them, and without UPCGSubsystem the scatter realizer builds nothing.
 */
class FMapForgeMapPreviewScene : public FPreviewScene
{
public:
	FMapForgeMapPreviewScene()
		: FPreviewScene(ConstructionValues().SetCreateDefaultLighting(false))
	{
		UWorld* Unused = PreviewWorld;
		Unused->CleanupWorld();
		GEngine->DestroyWorldContext(Unused);
		Unused->ReleasePhysicsScene();

		PreviewWorld = NewObject<UWorld>(GetTransientPackage(), NAME_None, RF_Transient);
		// Subsystems look at the world type while the world initializes. Afterwards it is an ordinary asset preview world.
		PreviewWorld->WorldType = EWorldType::Editor;
		GEngine->CreateNewWorldContext(EWorldType::EditorPreview).SetCurrentWorld(PreviewWorld);
		PreviewWorld->InitializeNewWorld(UWorld::InitializationValues()
			.AllowAudioPlayback(false)
			.CreatePhysicsScene(true)
			.RequiresHitProxies(true)
			.CreateNavigation(false)
			.CreateAISystem(false)
			.ShouldSimulatePhysics(false)
			.EnableTraceCollision(true)
			.SetTransactional(false));
		PreviewWorld->WorldType = EWorldType::EditorPreview;
		PreviewWorld->InitializeActorsForPlay(FURL());

		DirectionalLight = NewObject<UDirectionalLightComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		DirectionalLight->Intensity = UE_PI;
		DirectionalLight->LightColor = FColor(255, 246, 232);
		DirectionalLight->Mobility = EComponentMobility::Movable;
		// Seen from far above: cover the whole map.
		DirectionalLight->DynamicShadowDistanceMovableLight = 80000.f;
		AddComponent(DirectionalLight, FTransform(FRotator(-48.f, -60.f, 0.f)));

		SkyLight = NewObject<USkyLightComponent>(GetTransientPackage(), NAME_None, RF_Transient);
		SkyLight->bLowerHemisphereIsBlack = false;
		SkyLight->SourceType = ESkyLightSourceType::SLS_SpecifiedCubemap;
		SkyLight->Cubemap = LoadObject<UTextureCube>(nullptr, TEXT("/Engine/EngineResources/GrayLightTextureCube.GrayLightTextureCube"));
		SkyLight->Intensity = 2.f;
		SkyLight->Mobility = EComponentMobility::Movable;
		AddComponent(SkyLight, FTransform::Identity);
	}
};

/** Perspective camera over the preview scene; ticks the scene's world (labels, line batches). */
class FMapForgePreviewViewportClient : public FEditorViewportClient
{
public:
	void SetPreviewCameraSpeed(float Speed)
	{
		using namespace UE::MapForge::Editor::Private;
		FEditorViewportCameraSpeedSettings Settings = GetCameraSpeedSettings();
		Settings.SetAbsoluteSpeedRange(MinCameraSpeed * 0.1f, MaxCameraSpeed);
		Settings.SetUISpeedRange(MinCameraSpeed, MaxCameraSpeed);
		Settings.SetCurrentSpeed(FMath::Clamp(Speed, MinCameraSpeed, MaxCameraSpeed));
		SetCameraSpeedSettings(Settings);
	}

	virtual void SetCameraSpeedSettings(const FEditorViewportCameraSpeedSettings& InSettings) override
	{
		FEditorViewportClient::SetCameraSpeedSettings(InSettings);
		// Remembered between sessions (also when changed with right mouse + wheel).
		GConfig->SetFloat(UE::MapForge::Editor::Private::PreviewConfigSection, UE::MapForge::Editor::Private::CameraSpeedKey,
			InSettings.GetCurrentSpeed(), GEditorPerProjectIni);
	}

	/** Pan and zoom speed grow with distance, so both close-ups and the whole map stay usable. */
	virtual bool ShouldScaleCameraSpeedByDistance() const override { return true; }

	FMapForgePreviewViewportClient(FPreviewScene& InPreviewScene, const TSharedRef<SMapForgePreviewViewport>& InViewport)
		: FEditorViewportClient(nullptr, &InPreviewScene, StaticCastSharedRef<SEditorViewport>(InViewport))
	{
		SetRealtime(true);
		EngineShowFlags.SetGrid(false);
		DrawHelper.bDrawGrid = false;
		DrawHelper.bDrawPivot = false;
		bUsingOrbitCamera = true;
		// Maps are hundreds of metres across.
		OverrideFarClipPlane(0.f);
		SetViewLocation(FVector(-40000.0, -40000.0, 40000.0));
		SetViewRotation(FRotator(-40.0, 45.0, 0.0));

		using namespace UE::MapForge::Editor::Private;
		float Speed = DefaultCameraSpeed;
		GConfig->GetFloat(PreviewConfigSection, CameraSpeedKey, Speed, GEditorPerProjectIni);
		SetPreviewCameraSpeed(Speed);
	}

	virtual void Tick(float DeltaSeconds) override
	{
		FEditorViewportClient::Tick(DeltaSeconds);
		if (DeltaSeconds > 0.f && PreviewScene && PreviewScene->GetWorld())
		{
			PreviewScene->GetWorld()->Tick(LEVELTICK_All, DeltaSeconds);
		}
	}

	virtual FLinearColor GetBackgroundColor() const override
	{
		return FLinearColor(0.02f, 0.02f, 0.025f);
	}

	/** Left click: select the overlay element under the cursor (its info shows in the viewport's corner). */
	virtual void ProcessClick(FSceneView& View, HHitProxy* HitProxy, FKey Key, EInputEvent Event, uint32 HitX, uint32 HitY) override
	{
		AMapForgePreviewActor* Actor = PreviewActor.Get();
		if (Key == EKeys::LeftMouseButton && Event == IE_Released && Actor)
		{
			const FViewportCursorLocation Cursor(&View, this, int32(HitX), int32(HitY));
			Actor->PickOverlayElement(Cursor.GetOrigin(), Cursor.GetDirection());
			return;
		}
		FEditorViewportClient::ProcessClick(View, HitProxy, Key, Event, HitX, HitY);
	}

	TWeakObjectPtr<AMapForgePreviewActor> PreviewActor;
};

void SMapForgePreviewViewport::Construct(const FArguments& InArgs, UMapForgeGraph* InGraph, UMapForgeMapType* InMapType)
{
	// Layout overlays are unlit lines: the default scene's light is enough for their labels.
	PreviewScene = InMapType ? MakeUnique<FMapForgeMapPreviewScene>() : MakeUnique<FPreviewScene>();
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	Params.Name = MakeUniqueObjectName(PreviewScene->GetWorld()->PersistentLevel, AMapForgePreviewActor::StaticClass(), TEXT("MapForgeGraphPreview"));
	AMapForgePreviewActor* Actor = PreviewScene->GetWorld()->SpawnActor<AMapForgePreviewActor>(Params);
	Actor->SetGraphOverride(InGraph);
	if (InMapType)
	{
		Actor->MapType = InMapType;
		Actor->Stage = EMapForgePreviewStage::Full;
	}
	PreviewActor = Actor;

	PreviewGeneratedHandle = AMapForgePreviewActor::OnPreviewGenerated.AddSP(this, &SMapForgePreviewViewport::OnPreviewGenerated);

	SEditorViewport::Construct(SEditorViewport::FArguments());
}

SMapForgePreviewViewport::~SMapForgePreviewViewport()
{
	AMapForgePreviewActor::OnPreviewGenerated.Remove(PreviewGeneratedHandle);
	if (AMapForgePreviewActor* Actor = PreviewActor.Get())
	{
		Actor->Clear(); // Cancels a running generation.
	}
	if (ViewportClient)
	{
		ViewportClient->Viewport = nullptr;
	}
}

AMapForgePreviewActor* SMapForgePreviewViewport::GetPreviewActor() const
{
	return PreviewActor.Get();
}

TSharedRef<FEditorViewportClient> SMapForgePreviewViewport::MakeEditorViewportClient()
{
	ViewportClient = MakeShared<FMapForgePreviewViewportClient>(*PreviewScene, SharedThis(this));
	ViewportClient->PreviewActor = PreviewActor;
	return ViewportClient.ToSharedRef();
}

void SMapForgePreviewViewport::PopulateViewportOverlays(TSharedRef<SOverlay> Overlay)
{
	SEditorViewport::PopulateViewportOverlays(Overlay);

	// What the last click selected (id, tags, area level, producing node).
	Overlay->AddSlot()
	.VAlign(VAlign_Bottom)
	.HAlign(HAlign_Left)
	.Padding(6.f)
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("FloatingBorder"))
		.Padding(6.f)
		.Visibility_Lambda([this] { const AMapForgePreviewActor* Actor = PreviewActor.Get(); return Actor && !Actor->SelectedElement.IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
		[
			SNew(STextBlock)
			.Text_Lambda([this] { const AMapForgePreviewActor* Actor = PreviewActor.Get(); return Actor ? FText::FromString(Actor->SelectedElement) : FText::GetEmpty(); })
		]
	];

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
				SNew(SBox).MinDesiredWidth(90.f)
				[
					SNew(SSpinBox<int32>)
					.MinValue(0)
					.Delta(1)
					.Value_Lambda([this] { const AMapForgePreviewActor* Actor = PreviewActor.Get(); return Actor ? Actor->Seed : 0; })
					.OnValueCommitted_Lambda([this](int32 Value, ETextCommit::Type)
					{
						if (AMapForgePreviewActor* Actor = PreviewActor.Get(); Actor && Actor->Seed != Value)
						{
							Actor->Seed = Value;
							Generate();
						}
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Reroll", "Reroll"))
				.ToolTipText(LOCTEXT("RerollTip", "Generate with a new random seed."))
				.OnClicked_Lambda([this]
				{
					if (AMapForgePreviewActor* Actor = PreviewActor.Get())
					{
						Actor->Reroll();
					}
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4.f, 0.f, 0.f, 0.f)
			[
				SNew(SButton)
				.Text(LOCTEXT("Frame", "Frame"))
				.ToolTipText(LOCTEXT("FrameTip", "Frame the whole map (F)."))
				.OnClicked_Lambda([this] { FrameMap(); return FReply::Handled(); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10.f, 0.f, 4.f, 0.f)
			[
				SNew(STextBlock)
				.Text(LOCTEXT("CameraSpeed", "Speed"))
				.ToolTipText(LOCTEXT("CameraSpeedTip", "Camera speed. Also: hold the right mouse button and use the wheel."))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).MinDesiredWidth(70.f)
				[
					SNew(SSpinBox<float>)
					.MinValue(UE::MapForge::Editor::Private::MinCameraSpeed)
					.MaxValue(UE::MapForge::Editor::Private::MaxCameraSpeed)
					.SliderExponent(3.f)
					.MinFractionalDigits(0)
					.MaxFractionalDigits(1)
					.ToolTipText(LOCTEXT("CameraSpeedTip", "Camera speed. Also: hold the right mouse button and use the wheel."))
					.Value_Lambda([this] { return ViewportClient ? ViewportClient->GetCameraSpeed() : UE::MapForge::Editor::Private::DefaultCameraSpeed; })
					.OnValueChanged_Lambda([this](float Value)
					{
						if (ViewportClient) { ViewportClient->SetPreviewCameraSpeed(Value); }
					})
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 2.f, 0.f)
			[
				SNew(STextBlock).Text(this, &SMapForgePreviewViewport::GetStatusText)
			]
		]
	];
}

FText SMapForgePreviewViewport::GetStatusText() const
{
	const AMapForgePreviewActor* Actor = PreviewActor.Get();
	if (!Actor)
	{
		return FText::GetEmpty();
	}
	const FString Inspect = Actor->GetInspectedNode().IsValid() ? TEXT("   |   inspecting the selected node") : TEXT("");
	return FText::FromString(Actor->Status + Inspect);
}

void SMapForgePreviewViewport::Generate()
{
	if (AMapForgePreviewActor* Actor = PreviewActor.Get())
	{
		Actor->Generate();
	}
}

void SMapForgePreviewViewport::FrameMap()
{
	const AMapForgePreviewActor* Actor = PreviewActor.Get();
	const TSharedPtr<const FMapForgeGenerateResult> Result = Actor ? Actor->GetLastResult() : nullptr;
	if (!Result || !Result->IsSuccess() || !Result->Layout.Header.Bounds.bIsValid || !ViewportClient)
	{
		return;
	}
	const FBox2D& Bounds = Result->Layout.Header.Bounds;
	double MinZ = 0.0;
	double MaxZ = 0.0;
	if (Result->Layout.HeightField.NumVertsX > 0)
	{
		const FVector2f Range = Result->Layout.HeightField.GetHeightRange();
		MinZ = Range.X;
		MaxZ = Range.Y;
	}
	FBox2D Area = Bounds;
	const FMapHeightField& Field = Result->Layout.HeightField;
	if (Field.NumVertsX > 1 && Field.NumVertsY > 1)
	{
		// The ground reaches past the playable bounds.
		Area += Field.Origin;
		Area += Field.GetVertexPosition(Field.NumVertsX - 1, Field.NumVertsY - 1);
	}
	const FVector Origin = Actor->GetActorLocation();
	const FBox Box(Origin + FVector(Area.Min.X, Area.Min.Y, MinZ), Origin + FVector(Area.Max.X, Area.Max.Y, MaxZ));

	// The nearest distance, looking the current way, at which every corner of the box is in view. FocusViewportOnBox fits a sphere, which cuts flat maps off.
	const FIntPoint Size = ViewportClient->Viewport ? ViewportClient->Viewport->GetSizeXY() : FIntPoint::ZeroValue;
	const double Aspect = Size.X > 0 && Size.Y > 0 ? double(Size.X) / Size.Y : 1.6;
	constexpr double Margin = 0.92;
	const double TanX = FMath::Tan(FMath::DegreesToRadians(ViewportClient->ViewFOV * 0.5)) * Margin;
	const double TanY = TanX / Aspect;
	const FRotationMatrix Axes(ViewportClient->GetViewRotation());
	double Distance = 1000.0;
	for (int32 I = 0; I < 8; ++I)
	{
		const FVector Corner = FVector((I & 1) ? Box.Max.X : Box.Min.X, (I & 2) ? Box.Max.Y : Box.Min.Y, (I & 4) ? Box.Max.Z : Box.Min.Z) - Box.GetCenter();
		const double Forward = FVector::DotProduct(Corner, Axes.GetScaledAxis(EAxis::X));
		const double Right = FMath::Abs(FVector::DotProduct(Corner, Axes.GetScaledAxis(EAxis::Y)));
		const double Up = FMath::Abs(FVector::DotProduct(Corner, Axes.GetScaledAxis(EAxis::Z)));
		Distance = FMath::Max3(Distance, Right / TanX - Forward, Up / TanY - Forward);
	}
	ViewportClient->ToggleOrbitCamera(false);
	ViewportClient->SetViewLocation(Box.GetCenter() - Axes.GetScaledAxis(EAxis::X) * Distance);
	ViewportClient->SetLookAtLocation(Box.GetCenter());
	ViewportClient->Invalidate();
}

void SMapForgePreviewViewport::SetSunShadows(bool bCast)
{
	if (PreviewScene->DirectionalLight)
	{
		PreviewScene->DirectionalLight->SetCastShadows(bCast);
	}
}

void SMapForgePreviewViewport::OnPreviewGenerated(AMapForgePreviewActor* Actor, const FMapForgeGenerateResult& Result)
{
	if (Actor == PreviewActor.Get() && Result.IsSuccess() && !bFramedOnce)
	{
		bFramedOnce = true;
		FrameMap();
	}
}

#undef LOCTEXT_NAMESPACE
