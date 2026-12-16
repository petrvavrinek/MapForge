#include "Preview/MapForgePreviewTools.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "EngineUtils.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/Selection.h"
#include "Engine/SkyLight.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/WorldSettings.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "MapForgeEditorModule.h"
#include "MapForgeMapType.h"
#include "Modules/ModuleManager.h"
#include "PlayInEditorDataTypes.h"
#include "Preview/MapForgePreviewActor.h"
#include "Realization/MapForgeInstance.h"
#include "SceneView.h"
#include "Settings/LevelEditorPlaySettings.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "MapForgePreviewTools"

namespace UE::MapForge::Editor::PreviewTools::Private
{
	/** The preview actor an actor belongs to: itself, or the preview whose instance (or its content) it is. */
	AMapForgePreviewActor* FindOwningPreview(AActor* Actor)
	{
		for (int32 Depth = 0; Actor && Depth < 16; ++Depth)
		{
			if (AMapForgePreviewActor* Preview = Cast<AMapForgePreviewActor>(Actor))
			{
				return Preview;
			}
			AActor* Next = Actor->GetAttachParentActor();
			Actor = Next ? Next : Actor->GetOwner();
		}
		return nullptr;
	}

	/** Ray under the mouse in the level viewport the user last clicked in. */
	bool GetMouseRay(FLevelEditorViewportClient& Client, FVector& OutOrigin, FVector& OutDirection)
	{
		if (!Client.Viewport || !Client.GetScene())
		{
			return false;
		}
		FIntPoint Mouse;
		Client.Viewport->GetMousePos(Mouse);
		const FIntPoint Size = Client.Viewport->GetSizeXY();
		if (Mouse.X < 0 || Mouse.Y < 0 || Mouse.X >= Size.X || Mouse.Y >= Size.Y)
		{
			return false;
		}
		FSceneViewFamilyContext ViewFamily(FSceneViewFamily::ConstructionValues(Client.Viewport, Client.GetScene(), Client.EngineShowFlags).SetRealtimeUpdate(Client.IsRealtime()));
		FSceneView* View = Client.CalcSceneView(&ViewFamily);
		const FViewportCursorLocation Cursor(View, &Client, Mouse.X, Mouse.Y);
		OutOrigin = Cursor.GetOrigin();
		OutDirection = Cursor.GetDirection();
		return true;
	}

	/** After the editor handled a click: let the preview the user clicked (or any, if nothing got selected) pick. */
	void PickAfterClick()
	{
		FLevelEditorViewportClient* Client = GCurrentLevelEditingViewportClient;
		UWorld* World = Client ? Client->GetWorld() : nullptr;
		if (!GEditor || !World || World->IsGameWorld())
		{
			return;
		}
		FVector Origin;
		FVector Direction;
		if (!GetMouseRay(*Client, Origin, Direction))
		{
			return;
		}

		TArray<AActor*> Selected;
		GEditor->GetSelectedActors()->GetSelectedObjects<AActor>(Selected);
		AMapForgePreviewActor* Target = nullptr;
		for (AActor* Actor : Selected)
		{
			if ((Target = FindOwningPreview(Actor)) != nullptr)
			{
				break;
			}
		}

		if (Target)
		{
			Target->PickOverlayElement(Origin, Direction);
		}
		else if (Selected.IsEmpty())
		{
			// Overlay lines have no hit proxy: a click on them selects nothing. Try every preview in the level.
			for (TActorIterator<AMapForgePreviewActor> It(World); It; ++It)
			{
				if (It->PickOverlayElement(Origin, Direction))
				{
					Target = *It;
					break;
				}
			}
		}
		else
		{
			return; // Another actor was clicked.
		}

		if (Target && !Target->SelectedElement.IsEmpty() && !Target->IsSelected())
		{
			// Select the preview so its details (Status > Selected Element) show what was clicked.
			GEditor->SelectNone(/*bNoteSelectionChange*/ false, /*bDeselectBSPSurfs*/ true);
			GEditor->SelectActor(Target, /*bInSelected*/ true, /*bNotify*/ true);
		}
	}

	/** Notices plain left clicks in level viewports (never consumes input). */
	class FClickProcessor : public IInputProcessor
	{
	public:
		virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}

		virtual bool HandleMouseButtonDownEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override
		{
			if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
			{
				bDown = true;
				DownPosition = Event.GetScreenSpacePosition();
			}
			return false;
		}

		virtual bool HandleMouseButtonUpEvent(FSlateApplication& SlateApp, const FPointerEvent& Event) override
		{
			const bool bClick = bDown && Event.GetEffectingButton() == EKeys::LeftMouseButton
				&& FVector2D::Distance(Event.GetScreenSpacePosition(), DownPosition) < 4.0
				&& !Event.IsAltDown() && !Event.IsControlDown() && !Event.IsShiftDown();
			bDown = false;
			if (bClick && IsOverLevelViewport(SlateApp, Event))
			{
				// The editor processes the click after this: pick once it has updated the selection.
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float)
				{
					PickAfterClick();
					return false;
				}));
			}
			return false;
		}

		virtual const TCHAR* GetDebugName() const override { return TEXT("MapForgePreviewClick"); }

	private:
		static bool IsOverLevelViewport(FSlateApplication& SlateApp, const FPointerEvent& Event)
		{
			const FWidgetPath Path = SlateApp.LocateWindowUnderMouse(Event.GetScreenSpacePosition(), SlateApp.GetInteractiveTopLevelWindows());
			static const FName LevelViewportType(TEXT("SLevelViewport"));
			for (int32 I = Path.Widgets.Num() - 1; I >= 0; --I)
			{
				if (Path.Widgets[I].Widget->GetType() == LevelViewportType)
				{
					return true;
				}
			}
			return false;
		}

		bool bDown = false;
		FVector2D DownPosition = FVector2D::ZeroVector;
	};

	TSharedPtr<FClickProcessor> ClickProcessor;
	FDelegateHandle EndPIEHandle;
	FDelegateHandle CancelPIEHandle;
	FDelegateHandle PostPIEStartedHandle;

	/** The Map Type the starting Play session shows. Empty for any other session. */
	struct FMapTypePlay
	{
		TStrongObjectPtr<const UMapForgeMapType> MapType;
		TStrongObjectPtr<ULevelEditorPlaySettings> Settings;
		int32 Seed = 0;
	};
	FMapTypePlay MapTypePlay;

	void Notify(const FText& Text)
	{
		FNotificationInfo Info(Text);
		Info.ExpireDuration = 5.f;
		FSlateNotificationManager::Get().AddNotification(Info);
	}

	void AddDaylight(UWorld& World)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		if (ADirectionalLight* Sun = World.SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-48.0, -60.0, 0.0), Params))
		{
			UDirectionalLightComponent* Light = CastChecked<UDirectionalLightComponent>(Sun->GetLightComponent());
			Light->SetMobility(EComponentMobility::Movable);
			Light->SetIntensity(6.f);
			Light->SetAtmosphereSunLight(true);
		}
		World.SpawnActor<ASkyAtmosphere>(Params);
		World.SpawnActor<AExponentialHeightFog>(Params);
		if (ASkyLight* Sky = World.SpawnActor<ASkyLight>(Params))
		{
			USkyLightComponent* Light = Sky->GetLightComponent();
			Light->SetMobility(EComponentMobility::Movable);
			Light->bRealTimeCapture = true;
			Light->MarkRenderStateDirty();
		}
	}

	/** The temporary level is running: add light and the preview actor, which generates the map and moves the player to its start. */
	void StartMapTypePlay()
	{
		UWorld* World = GEditor ? GEditor->PlayWorld.Get() : nullptr;
		const UMapForgeMapType* MapType = MapTypePlay.MapType.Get();
		if (!World || !MapType)
		{
			return;
		}
		AddDaylight(*World);
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		Params.bDeferConstruction = true;
		AMapForgePreviewActor* Actor = World->SpawnActor<AMapForgePreviewActor>(AMapForgePreviewActor::StaticClass(), FTransform::Identity, Params);
		if (Actor)
		{
			Actor->MapType = const_cast<UMapForgeMapType*>(MapType);
			Actor->Seed = MapTypePlay.Seed;
			Actor->Stage = EMapForgePreviewStage::Full;
			for (bool AMapForgePreviewActor::* Flag : { &AMapForgePreviewActor::bDrawBounds, &AMapForgePreviewActor::bDrawPoints, &AMapForgePreviewActor::bDrawRegions,
				&AMapForgePreviewActor::bDrawHeightField, &AMapForgePreviewActor::bDrawPaths, &AMapForgePreviewActor::bDrawPOIs, &AMapForgePreviewActor::bDrawPortals,
				&AMapForgePreviewActor::bDrawAnchors, &AMapForgePreviewActor::bDrawLabels })
			{
				Actor->*Flag = false;
			}
			// BeginPlay generates.
			Actor->FinishSpawning(FTransform::Identity);
		}
	}

	void PlaySeed(AMapForgePreviewActor* Actor)
	{
		if (!GEditor || !Actor)
		{
			return;
		}
		if (GEditor->PlayWorld || GEditor->IsPlaySessionInProgress())
		{
			Notify(LOCTEXT("AlreadyPlaying", "MapForge: stop the running Play session first."));
			return;
		}
		UWorld* EditorWorld = GEditor->GetEditorWorldContext().World();
		if (Actor->GetWorld() != EditorWorld || Actor->HasAnyFlags(RF_Transient))
		{
			Notify(LOCTEXT("NotInLevel", "MapForge: Play This Seed works on a preview actor saved in the open level (not the graph editor or network previews)."));
			return;
		}
		if (!Actor->MapType)
		{
			Notify(LOCTEXT("NoMapType", "MapForge: set a Map Type first."));
			return;
		}
		AMapForgePreviewActor::PlaySeedActorPath = Actor->GetPathName();
		UE_LOG(LogMapForgeEditor, Log, TEXT("Play This Seed: %s seed %d in %s"), *GetNameSafe(Actor->MapType.Get()), Actor->Seed, *EditorWorld->GetName());

		FRequestPlaySessionParams Params;
		Params.WorldType = EPlaySessionWorldType::PlayInEditor;
		FLevelEditorModule& LevelEditor = FModuleManager::LoadModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
		if (const TSharedPtr<IAssetViewport> Viewport = LevelEditor.GetFirstActiveViewport())
		{
			Params.DestinationSlateViewport = Viewport;
		}
		GEditor->RequestPlaySession(Params);
	}
}

void UE::MapForge::Editor::PreviewTools::PlayMapType(const UMapForgeMapType& MapType, int32 Seed)
{
	using namespace Private;
	if (!GEditor)
	{
		return;
	}
	if (GEditor->PlayWorld || GEditor->IsPlaySessionInProgress())
	{
		Notify(LOCTEXT("AlreadyPlaying", "MapForge: stop the running Play session first."));
		return;
	}
	MapTypePlay.MapType.Reset(&MapType);
	MapTypePlay.Seed = Seed;
	// One standalone player, whatever the Play menu is set to: the temporary level has no session to join.
	MapTypePlay.Settings.Reset(DuplicateObject<ULevelEditorPlaySettings>(GetDefault<ULevelEditorPlaySettings>(), GetTransientPackage()));
	MapTypePlay.Settings->SetPlayNetMode(EPlayNetMode::PIE_Standalone);
	MapTypePlay.Settings->SetPlayNumberOfClients(1);
	MapTypePlay.Settings->SetRunUnderOneProcess(true);

	FRequestPlaySessionParams Params;
	Params.WorldType = EPlaySessionWorldType::PlayInEditor;
	Params.EditorPlaySettings = MapTypePlay.Settings.Get();
	Params.GlobalMapOverride = TEXT("/Engine/Maps/Entry");
	const UWorld* OpenWorld = GEditor->GetEditorWorldContext().World();
	if (const AWorldSettings* Settings = OpenWorld ? OpenWorld->GetWorldSettings() : nullptr)
	{
		Params.GameModeOverride = Settings->DefaultGameMode;
	}
	UE_LOG(LogMapForgeEditor, Log, TEXT("Play This Map: %s seed %d"), *MapType.GetName(), Seed);
	GEditor->RequestPlaySession(Params);
}

void UE::MapForge::Editor::PreviewTools::Register()
{
	using namespace Private;
	if (FSlateApplication::IsInitialized())
	{
		ClickProcessor = MakeShared<FClickProcessor>();
		FSlateApplication::Get().RegisterInputPreProcessor(ClickProcessor);
	}
	AMapForgePreviewActor::OnPlaySeedRequested.BindStatic(&PlaySeed);
	PostPIEStartedHandle = FEditorDelegates::PostPIEStarted.AddLambda([](bool)
	{
		StartMapTypePlay();
	});
	EndPIEHandle = FEditorDelegates::EndPIE.AddLambda([](bool)
	{
		AMapForgePreviewActor::PlaySeedActorPath.Reset();
		MapTypePlay = FMapTypePlay();
	});
	CancelPIEHandle = FEditorDelegates::CancelPIE.AddLambda([]()
	{
		AMapForgePreviewActor::PlaySeedActorPath.Reset();
		MapTypePlay = FMapTypePlay();
	});
}

void UE::MapForge::Editor::PreviewTools::Unregister()
{
	using namespace Private;
	if (ClickProcessor && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(ClickProcessor);
	}
	ClickProcessor.Reset();
	AMapForgePreviewActor::OnPlaySeedRequested.Unbind();
	MapTypePlay = FMapTypePlay();
	FEditorDelegates::PostPIEStarted.Remove(PostPIEStartedHandle);
	FEditorDelegates::EndPIE.Remove(EndPIEHandle);
	FEditorDelegates::CancelPIE.Remove(CancelPIEHandle);
}

#undef LOCTEXT_NAMESPACE
