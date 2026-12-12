#include "Rooms/SMapForgeRoomModuleViewport.h"

#include "CanvasTypes.h"
#include "Editor.h"
#include "EditorViewportClient.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HitProxies.h"
#include "Misc/ConfigCacheIni.h"
#include "PrimitiveDrawingUtils.h"
#include "Rooms/MapForgeRoomEditorUtil.h"
#include "SceneView.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "UnrealWidget.h"
#include "Util/MapForgeGeometry.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MapForgeRoomModuleViewport"

using EKind = FMapForgeRoomModuleEditState::EKind;

namespace UE::MapForge::Editor::RoomModulePrivate
{
	const TCHAR* ConfigSection = TEXT("MapForge.RoomModuleEditor");
	/** Overlay lines sit just above the floor plane. */
	constexpr double DrawZ = 2.0;

	FVector To3D(const FVector2D& P, double Z = DrawZ)
	{
		return FVector(P.X, P.Y, Z);
	}

	double YawOf(const FVector2D& Direction)
	{
		return FMath::RadiansToDegrees(FMath::Atan2(Direction.Y, Direction.X));
	}

	FText KindName(EKind Kind)
	{
		switch (Kind)
		{
		case EKind::Point: return LOCTEXT("KindPoint", "Footprint point");
		case EKind::Socket: return LOCTEXT("KindSocket", "Socket");
		case EKind::Marker: return LOCTEXT("KindMarker", "Marker");
		default: return FText::GetEmpty();
		}
	}
}

/** A clickable footprint point, edge midpoint (insert handle), socket or marker. */
struct HMapForgeRoomItemProxy : public HHitProxy
{
	DECLARE_HIT_PROXY();

	EKind Kind;
	int32 Index;
	/** The midpoint handle of edge Index: clicking it inserts a point. */
	bool bInsertHandle;

	HMapForgeRoomItemProxy(EKind InKind, int32 InIndex, bool bInInsertHandle = false)
		: HHitProxy(HPP_UI)
		, Kind(InKind)
		, Index(InIndex)
		, bInsertHandle(bInInsertHandle)
	{
	}

	virtual EMouseCursor::Type GetMouseCursor() override { return EMouseCursor::Crosshairs; }
};
IMPLEMENT_HIT_PROXY(HMapForgeRoomItemProxy, HHitProxy);

// Edit state

void FMapForgeRoomModuleEditState::Select(EKind Kind, int32 Index)
{
	if (Kind == EKind::None)
	{
		Index = INDEX_NONE;
	}
	if (SelectedKind != Kind || SelectedIndex != Index)
	{
		SelectedKind = Kind;
		SelectedIndex = Index;
		OnSelectionChanged.Broadcast();
	}
}

bool FMapForgeRoomModuleEditState::HasValidSelection() const
{
	const UMapForgeRoomModule* M = Module.Get();
	if (!M)
	{
		return false;
	}
	switch (SelectedKind)
	{
	case EKind::Point: return M->Footprint.IsValidIndex(SelectedIndex);
	case EKind::Socket: return M->Sockets.IsValidIndex(SelectedIndex);
	case EKind::Marker: return M->Markers.IsValidIndex(SelectedIndex);
	default: return false;
	}
}

int32 FMapForgeRoomModuleEditState::GetIssueLevel(EKind Kind, int32 Index) const
{
	using ESubject = FMapForgeRoomIssue::ESubject;
	const ESubject Subject = Kind == EKind::Point ? ESubject::Footprint : Kind == EKind::Socket ? ESubject::Socket : ESubject::Marker;
	int32 Level = 0;
	for (const FMapForgeRoomIssue& Issue : Issues)
	{
		if (Issue.Subject == Subject && (Issue.Index == Index || (Subject == ESubject::Footprint && Issue.Index == INDEX_NONE)))
		{
			Level = FMath::Max(Level, Issue.bError ? 2 : 1);
		}
	}
	return Level;
}

void FMapForgeRoomModuleEditState::RefreshIssues()
{
	Issues.Reset();
	if (const UMapForgeRoomModule* M = Module.Get())
	{
		M->CollectIssues(Issues);
	}
}

FVector2D FMapForgeRoomModuleEditState::Snap(const FVector2D& P) const
{
	if (!bGridSnap || GridSize <= 0.f)
	{
		return P;
	}
	return FVector2D(FMath::GridSnap(P.X, double(GridSize)), FMath::GridSnap(P.Y, double(GridSize)));
}

double FMapForgeRoomModuleEditState::SnapYaw(double Yaw) const
{
	return bGridSnap && RotationSnap > 0.f ? FMath::GridSnap(Yaw, double(RotationSnap)) : Yaw;
}

void FMapForgeRoomModuleEditState::LoadSettings()
{
	using namespace UE::MapForge::Editor::RoomModulePrivate;
	GConfig->GetBool(ConfigSection, TEXT("GridSnap"), bGridSnap, GEditorPerProjectIni);
	GConfig->GetFloat(ConfigSection, TEXT("GridSize"), GridSize, GEditorPerProjectIni);
	GConfig->GetFloat(ConfigSection, TEXT("RotationSnap"), RotationSnap, GEditorPerProjectIni);
	GConfig->GetBool(ConfigSection, TEXT("SnapSocketsToEdges"), bSnapSocketsToEdges, GEditorPerProjectIni);
	GridSize = FMath::Max(GridSize, 1.f);
}

void FMapForgeRoomModuleEditState::SaveSettings() const
{
	using namespace UE::MapForge::Editor::RoomModulePrivate;
	GConfig->SetBool(ConfigSection, TEXT("GridSnap"), bGridSnap, GEditorPerProjectIni);
	GConfig->SetFloat(ConfigSection, TEXT("GridSize"), GridSize, GEditorPerProjectIni);
	GConfig->SetFloat(ConfigSection, TEXT("RotationSnap"), RotationSnap, GEditorPerProjectIni);
	GConfig->SetBool(ConfigSection, TEXT("SnapSocketsToEdges"), bSnapSocketsToEdges, GEditorPerProjectIni);
}

bool FMapForgeRoomModuleEditState::SnapSocketToEdge(const UMapForgeRoomModule& InModule, FMapForgeRoomSocket& Socket)
{
	int32 Edge = INDEX_NONE;
	double Alpha = 0.0;
	double Distance = 0.0;
	if (!InModule.FindNearestEdge(Socket.Location, Edge, Alpha, Distance))
	{
		return false;
	}
	const int32 N = InModule.Footprint.Num();
	Socket.Location = FMath::Lerp(InModule.Footprint[Edge], InModule.Footprint[(Edge + 1) % N], Alpha);
	Socket.Yaw = float(UE::MapForge::Editor::RoomModulePrivate::YawOf(InModule.GetEdgeOutwardNormal(Edge)));
	return true;
}

// Viewport client

class FMapForgeRoomModuleViewportClient : public FEditorViewportClient
{
public:
	FMapForgeRoomModuleViewportClient(FPreviewScene& InPreviewScene, const TSharedRef<SMapForgeRoomModuleViewport>& InViewport, const TSharedRef<FMapForgeRoomModuleEditState>& InState)
		: FEditorViewportClient(nullptr, &InPreviewScene, StaticCastSharedRef<SEditorViewport>(InViewport))
		, State(InState)
	{
		SetRealtime(true);
		EngineShowFlags.SetGrid(true);
		DrawHelper.bDrawGrid = true;
		DrawHelper.bDrawPivot = false;
		SetViewLocation(FVector(-1600.0, -1600.0, 1400.0));
		SetViewRotation(FRotator(-35.0, 45.0, 0.0));
	}

	virtual void Tick(float DeltaSeconds) override
	{
		FEditorViewportClient::Tick(DeltaSeconds);
		if (DeltaSeconds > 0.f && PreviewScene && PreviewScene->GetWorld())
		{
			PreviewScene->GetWorld()->Tick(LEVELTICK_All, DeltaSeconds);
		}
	}

	virtual FLinearColor GetBackgroundColor() const override { return FLinearColor(0.03f, 0.03f, 0.035f); }

	virtual void Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI) override
	{
		FEditorViewportClient::Draw(View, PDI);
		const UMapForgeRoomModule* Module = State->Module.Get();
		if (!Module)
		{
			return;
		}
		using namespace UE::MapForge::Editor::RoomModulePrivate;
		const FLinearColor Selected(1.f, 0.85f, 0.1f);
		const FLinearColor Error(1.f, 0.15f, 0.1f);
		const FLinearColor Warning(1.f, 0.55f, 0.1f);
		auto Tint = [&](EKind Kind, int32 Index, const FLinearColor& Base)
		{
			if (State->IsSelected(Kind, Index))
			{
				return Selected;
			}
			const int32 Level = State->GetIssueLevel(Kind, Index);
			return Level == 2 ? Error : Level == 1 ? Warning : Base;
		};
		constexpr uint8 Depth = SDPG_Foreground;

		// Footprint, wall line, points and insert handles.
		const TArray<FVector2D>& F = Module->Footprint;
		const int32 N = F.Num();
		for (int32 I = 0; I < N && N >= 2; ++I)
		{
			const FVector2D A = F[I];
			const FVector2D B = F[(I + 1) % N];
			PDI->DrawLine(To3D(A), To3D(B), Tint(EKind::Point, I, FLinearColor(0.2f, 0.9f, 0.45f)), Depth, 2.f);
			if (N >= 3 && Module->WallThickness > 0.f)
			{
				const FVector2D Inward = -Module->GetEdgeOutwardNormal(I) * Module->WallThickness;
				DrawDashedLine(PDI, To3D(A + Inward), To3D(B + Inward), FLinearColor(0.2f, 0.5f, 0.3f), 20.0, Depth);
			}
			PDI->SetHitProxy(new HMapForgeRoomItemProxy(EKind::Point, I, /*bInsertHandle*/ true));
			PDI->DrawPoint(To3D((A + B) * 0.5), FLinearColor(0.4f, 0.6f, 0.45f), 7.f, Depth);
			PDI->SetHitProxy(nullptr);
		}
		for (int32 I = 0; I < N; ++I)
		{
			PDI->SetHitProxy(new HMapForgeRoomItemProxy(EKind::Point, I));
			PDI->DrawPoint(To3D(F[I]), Tint(EKind::Point, I, FLinearColor::White), 12.f, Depth);
			PDI->SetHitProxy(nullptr);
		}

		// Sockets: the doorway (with posts), and an arrow out of the room.
		for (int32 S = 0; S < Module->Sockets.Num(); ++S)
		{
			const FMapForgeRoomSocket& Socket = Module->Sockets[S];
			const FLinearColor Color = Tint(EKind::Socket, S, UE::MapForge::Editor::RoomUtil::SocketSizeColor(Socket.SizeTag));
			const FVector2D Dir = Socket.GetDirection();
			const FVector2D Side(-Dir.Y, Dir.X);
			const FVector2D L = Socket.Location - Side * Socket.Width * 0.5;
			const FVector2D R = Socket.Location + Side * Socket.Width * 0.5;
			PDI->DrawLine(To3D(L), To3D(R), Color, Depth, 4.f);
			PDI->DrawLine(To3D(L), To3D(L, 250.0), Color, Depth, 1.5f);
			PDI->DrawLine(To3D(R), To3D(R, 250.0), Color, Depth, 1.5f);
			PDI->DrawLine(To3D(L, 250.0), To3D(R, 250.0), Color, Depth, 1.5f);
			DrawDirectionalArrow(PDI, FRotationTranslationMatrix(FRotator(0.0, Socket.Yaw, 0.0), To3D(Socket.Location)), Color, 150.f, 25.f, Depth, 2.f);
			PDI->SetHitProxy(new HMapForgeRoomItemProxy(EKind::Socket, S));
			PDI->DrawPoint(To3D(Socket.Location), Color, 16.f, Depth);
			PDI->SetHitProxy(nullptr);
		}

		// Markers: radius, facing.
		for (int32 M = 0; M < Module->Markers.Num(); ++M)
		{
			const FMapForgeRoomMarker& Marker = Module->Markers[M];
			const FLinearColor Color = Tint(EKind::Marker, M, FLinearColor(0.95f, 0.8f, 0.25f));
			DrawCircle(PDI, To3D(Marker.Location), FVector::XAxisVector, FVector::YAxisVector, Color, FMath::Max(Marker.Radius, 10.f), 32, Depth, 1.5f);
			DrawDirectionalArrow(PDI, FRotationTranslationMatrix(FRotator(0.0, Marker.Yaw, 0.0), To3D(Marker.Location)), Color, 90.f, 15.f, Depth, 1.5f);
			PDI->SetHitProxy(new HMapForgeRoomItemProxy(EKind::Marker, M));
			PDI->DrawPoint(To3D(Marker.Location), Color, 14.f, Depth);
			PDI->SetHitProxy(nullptr);
		}
	}

	virtual void DrawCanvas(FViewport& InViewport, FSceneView& View, FCanvas& Canvas) override
	{
		FEditorViewportClient::DrawCanvas(InViewport, View, Canvas);
		const UMapForgeRoomModule* Module = State->Module.Get();
		if (!Module || !GEngine)
		{
			return;
		}
		using namespace UE::MapForge::Editor::RoomModulePrivate;
		const float DPI = Canvas.GetDPIScale();
		auto Label = [&](const FVector& World, const FString& Text, const FLinearColor& Color)
		{
			FVector2D Pixel;
			if (View.WorldToPixel(World, Pixel))
			{
				Canvas.DrawShadowedString(float(Pixel.X / DPI) + 8.f, float(Pixel.Y / DPI) - 14.f, *Text, GEngine->GetSmallFont(), Color);
			}
		};
		for (int32 S = 0; S < Module->Sockets.Num(); ++S)
		{
			const FMapForgeRoomSocket& Socket = Module->Sockets[S];
			const FString Size = Socket.SizeTag.IsValid() ? Socket.SizeTag.GetTagName().ToString().Replace(TEXT("MapForge.Socket."), TEXT("")) : TEXT("no size");
			Label(To3D(Socket.Location), FString::Printf(TEXT("%s (%s)"), Socket.Name.IsNone() ? *FString::Printf(TEXT("#%d"), S) : *Socket.Name.ToString(), *Size),
				UE::MapForge::Editor::RoomUtil::SocketSizeColor(Socket.SizeTag));
		}
		for (int32 M = 0; M < Module->Markers.Num(); ++M)
		{
			const FMapForgeRoomMarker& Marker = Module->Markers[M];
			const FString Tag = Marker.Tag.IsValid() ? Marker.Tag.GetTagName().ToString().Replace(TEXT("MapForge.Anchor."), TEXT("")) : TEXT("no tag");
			Label(To3D(Marker.Location), FString::Printf(TEXT("%s [%s]"), Marker.Name.IsNone() ? *FString::Printf(TEXT("#%d"), M) : *Marker.Name.ToString(), *Tag),
				FLinearColor(0.95f, 0.85f, 0.4f));
		}
	}

	virtual void ProcessClick(FSceneView& View, HHitProxy* HitProxy, FKey Key, EInputEvent Event, uint32 HitX, uint32 HitY) override
	{
		if (Key != EKeys::LeftMouseButton || Event != IE_Released)
		{
			FEditorViewportClient::ProcessClick(View, HitProxy, Key, Event, HitX, HitY);
			return;
		}
		if (HitProxy && HitProxy->IsA(HMapForgeRoomItemProxy::StaticGetType()))
		{
			const HMapForgeRoomItemProxy* Item = static_cast<HMapForgeRoomItemProxy*>(HitProxy);
			if (Item->bInsertHandle)
			{
				InsertPoint(Item->Index);
			}
			else
			{
				State->Select(Item->Kind, Item->Index);
			}
		}
		else
		{
			State->Select(EKind::None, INDEX_NONE);
		}
		Invalidate();
	}

	virtual bool InputKey(const FInputKeyEventArgs& EventArgs) override
	{
		if (EventArgs.Event == IE_Pressed && (EventArgs.Key == EKeys::Delete || EventArgs.Key == EKeys::BackSpace) && !bManipulating)
		{
			if (DeleteSelected())
			{
				return true;
			}
		}
		return FEditorViewportClient::InputKey(EventArgs);
	}

	//~ Transform gizmo

	virtual UE::Widget::EWidgetMode GetWidgetMode() const override
	{
		if (!State->HasValidSelection())
		{
			return UE::Widget::WM_None;
		}
		return CanRotate() ? WidgetMode : UE::Widget::WM_Translate;
	}

	virtual void SetWidgetMode(UE::Widget::EWidgetMode NewMode) override
	{
		WidgetMode = NewMode;
		Invalidate();
	}

	virtual bool CanSetWidgetMode(UE::Widget::EWidgetMode NewMode) const override
	{
		if (!State->HasValidSelection() || (Widget && Widget->IsDragging()))
		{
			return false;
		}
		return NewMode == UE::Widget::WM_Translate || (NewMode == UE::Widget::WM_Rotate && CanRotate());
	}

	virtual bool CanCycleWidgetMode() const override { return State->HasValidSelection() && CanRotate(); }

	virtual FVector GetWidgetLocation() const override
	{
		using namespace UE::MapForge::Editor::RoomModulePrivate;
		return State->HasValidSelection() ? To3D(GetItemLocation(*State->Module, State->SelectedKind, State->SelectedIndex)) : FVector::ZeroVector;
	}

	virtual FMatrix GetWidgetCoordSystem() const override { return FMatrix::Identity; }
	virtual ECoordSystem GetWidgetCoordSystemSpace() const override { return COORD_World; }

	virtual void TrackingStarted(const FInputEventState& InInputState, bool bIsDraggingWidget, bool bNudge) override
	{
		UMapForgeRoomModule* Module = State->Module.Get();
		if (bManipulating || !bIsDraggingWidget || !Module || !State->HasValidSelection())
		{
			return;
		}
		bManipulating = true;
		GEditor->BeginTransaction(FText::Format(LOCTEXT("MoveItem", "Move {0}"), UE::MapForge::Editor::RoomModulePrivate::KindName(State->SelectedKind)));
		Module->Modify();
		DragLocation = GetItemLocation(*Module, State->SelectedKind, State->SelectedIndex);
		DragYaw = State->SelectedKind == EKind::Socket ? Module->Sockets[State->SelectedIndex].Yaw
			: State->SelectedKind == EKind::Marker ? Module->Markers[State->SelectedIndex].Yaw : 0.0;

		// Sockets on the edges next to a dragged point keep their place along the edge.
		Attached.Reset();
		const int32 N = Module->Footprint.Num();
		if (State->SelectedKind == EKind::Point && State->bSnapSocketsToEdges && N >= 3)
		{
			const int32 Previous = (State->SelectedIndex + N - 1) % N;
			for (int32 S = 0; S < Module->Sockets.Num(); ++S)
			{
				int32 Edge = INDEX_NONE;
				double Alpha = 0.0;
				double Distance = 0.0;
				if (Module->FindNearestEdge(Module->Sockets[S].Location, Edge, Alpha, Distance)
					&& Distance <= UMapForgeRoomModule::SocketEdgeTolerance && (Edge == Previous || Edge == State->SelectedIndex))
				{
					Attached.Add({ S, Edge, Alpha });
				}
			}
		}
	}

	virtual void TrackingStopped() override
	{
		if (!bManipulating)
		{
			return;
		}
		bManipulating = false;
		Attached.Reset();
		GEditor->EndTransaction();
		if (UMapForgeRoomModule* Module = State->Module.Get())
		{
			Module->PostEditChange();
		}
		State->OnModuleEdited.Broadcast();
	}

	virtual bool InputWidgetDelta(FViewport* InViewport, EAxisList::Type CurrentAxis, FVector& Drag, FRotator& Rot, FVector& Scale) override
	{
		UMapForgeRoomModule* Module = State->Module.Get();
		if (!bManipulating || CurrentAxis == EAxisList::None || !Module || !State->HasValidSelection())
		{
			return FEditorViewportClient::InputWidgetDelta(InViewport, CurrentAxis, Drag, Rot, Scale);
		}
		using namespace UE::MapForge::Editor::RoomModulePrivate;
		const int32 Index = State->SelectedIndex;
		if (GetWidgetMode() == UE::Widget::WM_Rotate)
		{
			DragYaw += Rot.Yaw;
			const float Yaw = float(FRotator::NormalizeAxis(State->SnapYaw(DragYaw)));
			if (State->SelectedKind == EKind::Socket)
			{
				Module->Sockets[Index].Yaw = Yaw;
			}
			else if (State->SelectedKind == EKind::Marker)
			{
				Module->Markers[Index].Yaw = Yaw;
			}
		}
		else
		{
			DragLocation += FVector2D(Drag.X, Drag.Y);
			const FVector2D P = State->Snap(DragLocation);
			switch (State->SelectedKind)
			{
			case EKind::Point:
			{
				Module->Footprint[Index] = P;
				const int32 N = Module->Footprint.Num();
				for (const FAttachedSocket& A : Attached)
				{
					FMapForgeRoomSocket& Socket = Module->Sockets[A.Socket];
					Socket.Location = FMath::Lerp(Module->Footprint[A.Edge], Module->Footprint[(A.Edge + 1) % N], A.Alpha);
					Socket.Yaw = float(YawOf(Module->GetEdgeOutwardNormal(A.Edge)));
				}
				break;
			}
			case EKind::Socket:
				Module->Sockets[Index].Location = P;
				if (State->bSnapSocketsToEdges)
				{
					FMapForgeRoomModuleEditState::SnapSocketToEdge(*Module, Module->Sockets[Index]);
				}
				break;
			case EKind::Marker:
				Module->Markers[Index].Location = P;
				break;
			default:
				break;
			}
		}
		State->RefreshIssues();
		Invalidate();
		return true;
	}

	static FVector2D GetItemLocation(const UMapForgeRoomModule& Module, EKind Kind, int32 Index)
	{
		switch (Kind)
		{
		case EKind::Point: return Module.Footprint.IsValidIndex(Index) ? Module.Footprint[Index] : FVector2D::ZeroVector;
		case EKind::Socket: return Module.Sockets.IsValidIndex(Index) ? Module.Sockets[Index].Location : FVector2D::ZeroVector;
		case EKind::Marker: return Module.Markers.IsValidIndex(Index) ? Module.Markers[Index].Location : FVector2D::ZeroVector;
		default: return FVector2D::ZeroVector;
		}
	}

private:
	/** Markers turn freely; sockets only when they are not held facing out of their edge. */
	bool CanRotate() const
	{
		return State->SelectedKind == EKind::Marker || (State->SelectedKind == EKind::Socket && !State->bSnapSocketsToEdges);
	}

	void InsertPoint(int32 Edge)
	{
		UMapForgeRoomModule* Module = State->Module.Get();
		const int32 N = Module ? Module->Footprint.Num() : 0;
		if (!Module || !Module->Footprint.IsValidIndex(Edge) || N < 2)
		{
			return;
		}
		{
			const FScopedTransaction Transaction(LOCTEXT("InsertPoint", "Insert Footprint Point"));
			Module->Modify();
			Module->Footprint.Insert((Module->Footprint[Edge] + Module->Footprint[(Edge + 1) % N]) * 0.5, Edge + 1);
			Module->PostEditChange();
		}
		State->Select(EKind::Point, Edge + 1);
		State->OnModuleEdited.Broadcast();
	}

	bool DeleteSelected()
	{
		UMapForgeRoomModule* Module = State->Module.Get();
		if (!Module || !State->HasValidSelection())
		{
			return false;
		}
		const int32 Index = State->SelectedIndex;
		if (State->SelectedKind == EKind::Point && Module->Footprint.Num() <= 3)
		{
			return true; // A footprint keeps at least 3 points.
		}
		{
			const FScopedTransaction Transaction(FText::Format(LOCTEXT("DeleteItem", "Delete {0}"), UE::MapForge::Editor::RoomModulePrivate::KindName(State->SelectedKind)));
			Module->Modify();
			switch (State->SelectedKind)
			{
			case EKind::Point: Module->Footprint.RemoveAt(Index); break;
			case EKind::Socket: Module->Sockets.RemoveAt(Index); break;
			case EKind::Marker: Module->Markers.RemoveAt(Index); break;
			default: break;
			}
			Module->PostEditChange();
		}
		State->Select(EKind::None, INDEX_NONE);
		State->OnModuleEdited.Broadcast();
		Invalidate();
		return true;
	}

	struct FAttachedSocket
	{
		int32 Socket;
		int32 Edge;
		double Alpha;
	};

	TSharedRef<FMapForgeRoomModuleEditState> State;
	UE::Widget::EWidgetMode WidgetMode = UE::Widget::WM_Translate;
	bool bManipulating = false;
	FVector2D DragLocation = FVector2D::ZeroVector;
	double DragYaw = 0.0;
	TArray<FAttachedSocket> Attached;
};

// Viewport widget

void SMapForgeRoomModuleViewport::Construct(const FArguments& InArgs, const TSharedRef<FMapForgeRoomModuleEditState>& InState)
{
	State = InState;
	SEditorViewport::Construct(SEditorViewport::FArguments());
	RefreshPrefab(/*bForce*/ true);
	FrameModule();
	if (GEditor)
	{
		BlueprintCompiledHandle = GEditor->OnBlueprintCompiled().AddSP(this, &SMapForgeRoomModuleViewport::OnBlueprintCompiled);
	}
}

SMapForgeRoomModuleViewport::~SMapForgeRoomModuleViewport()
{
	if (GEditor)
	{
		GEditor->OnBlueprintCompiled().Remove(BlueprintCompiledHandle);
	}
	if (AActor* Actor = PrefabActor.Get())
	{
		Actor->Destroy();
	}
	if (ViewportClient)
	{
		ViewportClient->Viewport = nullptr;
	}
}

TSharedRef<FEditorViewportClient> SMapForgeRoomModuleViewport::MakeEditorViewportClient()
{
	ViewportClient = MakeShared<FMapForgeRoomModuleViewportClient>(PreviewScene, SharedThis(this), State.ToSharedRef());
	return ViewportClient.ToSharedRef();
}

void SMapForgeRoomModuleViewport::OnBlueprintCompiled()
{
	// The prefab (or a Blueprint it is built from) may have changed.
	RefreshPrefab(/*bForce*/ true);
}

void SMapForgeRoomModuleViewport::RefreshPrefab(bool bForce)
{
	const UMapForgeRoomModule* Module = State ? State->Module.Get() : nullptr;
	UClass* Class = Module ? Module->Prefab.LoadSynchronous() : nullptr;
	if (!bForce && Class == PrefabClass.Get() && (PrefabActor.IsValid() || !Class))
	{
		return;
	}
	if (AActor* Old = PrefabActor.Get())
	{
		Old->Destroy();
	}
	PrefabActor = nullptr;
	PrefabClass = Class;
	if (Class && !Class->HasAnyClassFlags(CLASS_Abstract))
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		PrefabActor = PreviewScene.GetWorld()->SpawnActor<AActor>(Class, FTransform::Identity, Params);
	}
	Redraw();
}

void SMapForgeRoomModuleViewport::FrameModule()
{
	const UMapForgeRoomModule* Module = State ? State->Module.Get() : nullptr;
	if (!ViewportClient || !Module)
	{
		return;
	}
	FBox Box(ForceInit);
	for (const FVector2D& P : Module->Footprint)
	{
		Box += FVector(P.X, P.Y, 0.0);
	}
	if (const AActor* Actor = PrefabActor.Get())
	{
		const FBox ActorBox = Actor->GetComponentsBoundingBox(/*bNonColliding*/ true);
		if (ActorBox.IsValid)
		{
			Box += ActorBox;
		}
	}
	if (!Box.IsValid)
	{
		Box = FBox(FVector(-500.0), FVector(500.0));
	}
	ViewportClient->FocusViewportOnBox(Box.ExpandBy(100.0), /*bInstant*/ true);
}

void SMapForgeRoomModuleViewport::FrameSelection()
{
	if (!ViewportClient || !State || !State->HasValidSelection())
	{
		FrameModule();
		return;
	}
	const FVector2D P = FMapForgeRoomModuleViewportClient::GetItemLocation(*State->Module, State->SelectedKind, State->SelectedIndex);
	ViewportClient->FocusViewportOnBox(FBox(FVector(P.X, P.Y, 0.0) - FVector(400.0), FVector(P.X, P.Y, 0.0) + FVector(400.0)), /*bInstant*/ false);
}

void SMapForgeRoomModuleViewport::OnFocusViewportToSelection()
{
	if (State && State->HasValidSelection())
	{
		FrameSelection();
	}
	else
	{
		FrameModule();
	}
}

void SMapForgeRoomModuleViewport::Redraw()
{
	if (ViewportClient)
	{
		ViewportClient->Invalidate();
	}
}

FText SMapForgeRoomModuleViewport::GetSelectionText() const
{
	const UMapForgeRoomModule* Module = State ? State->Module.Get() : nullptr;
	if (!Module || !State->HasValidSelection())
	{
		return LOCTEXT("Help", "Click a point, socket or marker to select it. Click an edge's midpoint to add a point. W / E: move / rotate. Delete: remove. F: frame.");
	}
	const int32 I = State->SelectedIndex;
	switch (State->SelectedKind)
	{
	case EKind::Point:
	{
		const FVector2D P = Module->Footprint[I];
		return FText::Format(LOCTEXT("PointInfo", "Footprint point {0}   ({1}, {2})"), I, FText::AsNumber(FMath::RoundToInt(P.X)), FText::AsNumber(FMath::RoundToInt(P.Y)));
	}
	case EKind::Socket:
	{
		const FMapForgeRoomSocket& S = Module->Sockets[I];
		return FText::Format(LOCTEXT("SocketInfo", "Socket {0} \"{1}\"   ({2}, {3})   yaw {4}   width {5}   {6}"), I, FText::FromName(S.Name),
			FText::AsNumber(FMath::RoundToInt(S.Location.X)), FText::AsNumber(FMath::RoundToInt(S.Location.Y)), FText::AsNumber(FMath::RoundToInt(S.Yaw)),
			FText::AsNumber(FMath::RoundToInt(S.Width)), FText::FromName(S.SizeTag.GetTagName()));
	}
	case EKind::Marker:
	{
		const FMapForgeRoomMarker& M = Module->Markers[I];
		return FText::Format(LOCTEXT("MarkerInfo", "Marker {0} \"{1}\"   ({2}, {3})   yaw {4}   radius {5}   {6}"), I, FText::FromName(M.Name),
			FText::AsNumber(FMath::RoundToInt(M.Location.X)), FText::AsNumber(FMath::RoundToInt(M.Location.Y)), FText::AsNumber(FMath::RoundToInt(M.Yaw)),
			FText::AsNumber(FMath::RoundToInt(M.Radius)), FText::FromName(M.Tag.GetTagName()));
	}
	default:
		return FText::GetEmpty();
	}
}

void SMapForgeRoomModuleViewport::PopulateViewportOverlays(TSharedRef<SOverlay> Overlay)
{
	SEditorViewport::PopulateViewportOverlays(Overlay);
	Overlay->AddSlot()
	.VAlign(VAlign_Bottom)
	.HAlign(HAlign_Left)
	.Padding(6.f)
	[
		SNew(SBorder)
		.BorderImage(FAppStyle::GetBrush("FloatingBorder"))
		.Padding(6.f)
		[
			SNew(STextBlock).Text(this, &SMapForgeRoomModuleViewport::GetSelectionText)
		]
	];
}

#undef LOCTEXT_NAMESPACE
