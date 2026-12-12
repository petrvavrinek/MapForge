#include "Preview/MapForgePreviewTools.h"

#include "Editor.h"
#include "EditorViewportClient.h"
#include "EngineUtils.h"
#include "Engine/Selection.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Notifications/NotificationManager.h"
#include "LevelEditor.h"
#include "LevelEditorViewport.h"
#include "MapForgeEditorModule.h"
#include "MapForgeMapType.h"
#include "Modules/ModuleManager.h"
#include "PlayInEditorDataTypes.h"
#include "Preview/MapForgePreviewActor.h"
#include "Realization/MapForgeInstance.h"
#include "SceneView.h"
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

	void Notify(const FText& Text)
	{
		FNotificationInfo Info(Text);
		Info.ExpireDuration = 5.f;
		FSlateNotificationManager::Get().AddNotification(Info);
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

void UE::MapForge::Editor::PreviewTools::Register()
{
	using namespace Private;
	if (FSlateApplication::IsInitialized())
	{
		ClickProcessor = MakeShared<FClickProcessor>();
		FSlateApplication::Get().RegisterInputPreProcessor(ClickProcessor);
	}
	AMapForgePreviewActor::OnPlaySeedRequested.BindStatic(&PlaySeed);
	EndPIEHandle = FEditorDelegates::EndPIE.AddLambda([](bool)
	{
		AMapForgePreviewActor::PlaySeedActorPath.Reset();
	});
	CancelPIEHandle = FEditorDelegates::CancelPIE.AddLambda([]()
	{
		AMapForgePreviewActor::PlaySeedActorPath.Reset();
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
	FEditorDelegates::EndPIE.Remove(EndPIEHandle);
	FEditorDelegates::CancelPIE.Remove(CancelPIEHandle);
}

#undef LOCTEXT_NAMESPACE
