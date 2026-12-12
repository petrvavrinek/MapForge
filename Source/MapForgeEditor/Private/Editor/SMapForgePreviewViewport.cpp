#include "Editor/SMapForgePreviewViewport.h"

#include "EditorViewportClient.h"
#include "Engine/World.h"
#include "Graph/MapForgeExecutor.h"
#include "Misc/ConfigCacheIni.h"
#include "Settings/EditorViewportSettings.h"
#include "Graph/MapForgeGraph.h"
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

void SMapForgePreviewViewport::Construct(const FArguments& InArgs, UMapForgeGraph* InGraph)
{
	// The preview scene's directional light is enough for the labels; the overlays are unlit lines.
	FActorSpawnParameters Params;
	Params.ObjectFlags = RF_Transient;
	Params.Name = MakeUniqueObjectName(PreviewScene.GetWorld()->PersistentLevel, AMapForgePreviewActor::StaticClass(), TEXT("MapForgeGraphPreview"));
	AMapForgePreviewActor* Actor = PreviewScene.GetWorld()->SpawnActor<AMapForgePreviewActor>(Params);
	Actor->SetGraphOverride(InGraph);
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
	ViewportClient = MakeShared<FMapForgePreviewViewportClient>(PreviewScene, SharedThis(this));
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
	const FVector Origin = Actor->GetActorLocation();
	const FBox Box(Origin + FVector(Bounds.Min.X, Bounds.Min.Y, MinZ), Origin + FVector(Bounds.Max.X, Bounds.Max.Y, MaxZ));
	ViewportClient->FocusViewportOnBox(Box, /*bInstant*/ true);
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
