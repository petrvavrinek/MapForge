#include "Rooms/MapForgeRoomKit.h"

#include "GameFramework/Actor.h"
#include "MapForgeGameplayTags.h"
#include "Util/MapForgeGeometry.h"

#if WITH_EDITOR
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Misc/DataValidation.h"
#include "Realization/MapForgeAnchorMarker.h"
#endif

#define LOCTEXT_NAMESPACE "MapForgeRoomKit"

namespace UE::MapForge::Private
{
	/** Proper crossing of two segments (shared end points and touching do not count). */
	bool SegmentsCross(const FVector2D& A, const FVector2D& B, const FVector2D& C, const FVector2D& D)
	{
		auto Orient = [](const FVector2D& P, const FVector2D& Q, const FVector2D& R) { return FVector2D::CrossProduct(Q - P, R - P); };
		const double O1 = Orient(A, B, C);
		const double O2 = Orient(A, B, D);
		const double O3 = Orient(C, D, A);
		const double O4 = Orient(C, D, B);
		constexpr double Eps = 1e-6;
		return ((O1 > Eps && O2 < -Eps) || (O1 < -Eps && O2 > Eps)) && ((O3 > Eps && O4 < -Eps) || (O3 < -Eps && O4 > Eps));
	}

	FText ModuleName(const UMapForgeRoomModule& Module)
	{
		return FText::FromString(Module.GetName());
	}
}

void UMapForgeRoomModule::ValidateModule(TArray<FText>& OutErrors, TArray<FText>& OutWarnings) const
{
	TArray<FMapForgeRoomIssue> Issues;
	CollectIssues(Issues);
	for (FMapForgeRoomIssue& Issue : Issues)
	{
		(Issue.bError ? OutErrors : OutWarnings).Add(MoveTemp(Issue.Text));
	}
}

bool UMapForgeRoomModule::FindNearestEdge(const FVector2D& Point, int32& OutEdge, double& OutAlpha, double& OutDistance) const
{
	using namespace UE::MapForge;
	const int32 N = Footprint.Num();
	OutEdge = INDEX_NONE;
	OutAlpha = 0.0;
	OutDistance = UE_BIG_NUMBER;
	if (N < 2)
	{
		return false;
	}
	for (int32 I = 0; I < N; ++I)
	{
		double T = 0.0;
		const double D = FMath::Sqrt(Geometry::DistanceToSegmentSquared(Point, Footprint[I], Footprint[(I + 1) % N], &T));
		if (D < OutDistance)
		{
			OutDistance = D;
			OutEdge = I;
			OutAlpha = T;
		}
	}
	return true;
}

FVector2D UMapForgeRoomModule::GetEdgeOutwardNormal(int32 Edge) const
{
	using namespace UE::MapForge;
	const int32 N = Footprint.Num();
	if (N < 2 || !Footprint.IsValidIndex(Edge))
	{
		return FVector2D(1.0, 0.0);
	}
	const FVector2D Along = (Footprint[(Edge + 1) % N] - Footprint[Edge]).GetSafeNormal();
	const bool bCCW = Geometry::SignedArea(Footprint) > 0.0;
	return bCCW ? FVector2D(Along.Y, -Along.X) : FVector2D(-Along.Y, Along.X);
}

void UMapForgeRoomModule::CollectIssues(TArray<FMapForgeRoomIssue>& OutIssues) const
{
	using namespace UE::MapForge;
	using namespace UE::MapForge::Private;
	using ESubject = FMapForgeRoomIssue::ESubject;
	const FText Name = ModuleName(*this);
	auto Add = [&OutIssues](bool bError, ESubject Subject, int32 Index, FText Text)
	{
		FMapForgeRoomIssue& Issue = OutIssues.AddDefaulted_GetRef();
		Issue.bError = bError;
		Issue.Subject = Subject;
		Issue.Index = Index;
		Issue.Text = MoveTemp(Text);
	};

	if (!Tags.HasTag(MapForgeTags::Room) && !Tags.IsEmpty())
	{
		Add(false, ESubject::Module, INDEX_NONE, FText::Format(LOCTEXT("NoRoomTag", "{0}: none of its tags is a MapForge.Room tag, so Room Grammar roles never pick it."), Name));
	}
	if (Tags.IsEmpty())
	{
		Add(true, ESubject::Module, INDEX_NONE, FText::Format(LOCTEXT("NoTags", "{0}: has no tags (MapForge.Room.Chamber, Corridor, Entry...)."), Name));
	}

	const int32 N = Footprint.Num();
	if (N < 3 || FMath::Abs(Geometry::SignedArea(Footprint)) < 1.0)
	{
		Add(true, ESubject::Footprint, INDEX_NONE, FText::Format(LOCTEXT("BadFootprint", "{0}: the footprint needs at least 3 points and an area."), Name));
		return;
	}
	for (int32 I = 0; I < N; ++I)
	{
		if (FVector2D::Distance(Footprint[I], Footprint[(I + 1) % N]) < 1.0)
		{
			Add(true, ESubject::Footprint, I, FText::Format(LOCTEXT("DuplicatePoint", "{0}: footprint points {1} and {2} coincide."), Name, I, (I + 1) % N));
		}
		for (int32 J = I + 2; J < N; ++J)
		{
			if (I == 0 && J == N - 1)
			{
				continue; // Adjacent through the closing edge.
			}
			if (SegmentsCross(Footprint[I], Footprint[(I + 1) % N], Footprint[J], Footprint[(J + 1) % N]))
			{
				Add(true, ESubject::Footprint, I, FText::Format(LOCTEXT("SelfIntersecting", "{0}: footprint edges {1} and {2} cross (the polygon must be simple)."), Name, I, J));
			}
		}
	}
	if (WallThickness * 2.f >= FMath::Min(Geometry::PolygonBounds(Footprint).GetSize().X, Geometry::PolygonBounds(Footprint).GetSize().Y))
	{
		Add(true, ESubject::Module, INDEX_NONE, FText::Format(LOCTEXT("ThickWalls", "{0}: the walls are thicker than half the footprint."), Name));
	}

	if (Sockets.IsEmpty())
	{
		Add(false, ESubject::Module, INDEX_NONE, FText::Format(LOCTEXT("NoSockets", "{0}: has no door sockets, so it can only be the lone room of a dungeon."), Name));
	}
	for (int32 S = 0; S < Sockets.Num(); ++S)
	{
		const FMapForgeRoomSocket& Socket = Sockets[S];
		const FText SocketName = FText::FromString(Socket.Name.IsNone() ? FString::Printf(TEXT("#%d"), S) : Socket.Name.ToString());
		if (!Socket.SizeTag.IsValid())
		{
			Add(true, ESubject::Socket, S, FText::Format(LOCTEXT("NoSizeTag", "{0}: socket {1} has no size tag (MapForge.Socket.*)."), Name, SocketName));
		}
		for (int32 T = 0; T < S; ++T)
		{
			if (!Socket.Name.IsNone() && Sockets[T].Name == Socket.Name)
			{
				Add(false, ESubject::Socket, S, FText::Format(LOCTEXT("DuplicateSocketName", "{0}: two sockets are named {1}."), Name, SocketName));
			}
			if (FVector2D::Distance(Sockets[T].Location, Socket.Location) < 1.0)
			{
				Add(true, ESubject::Socket, S, FText::Format(LOCTEXT("SameSocketPlace", "{0}: sockets {1} and #{2} are at the same place."), Name, SocketName, T));
			}
		}

		// The nearest footprint edge must hold the socket: on it, facing out, and wide enough for the doorway.
		int32 Edge = INDEX_NONE;
		double EdgeDistance = UE_BIG_NUMBER;
		double EdgeT = 0.0;
		FindNearestEdge(Socket.Location, Edge, EdgeT, EdgeDistance);
		if (EdgeDistance > SocketEdgeTolerance)
		{
			Add(true, ESubject::Socket, S, FText::Format(LOCTEXT("SocketOffEdge", "{0}: socket {1} is {2} cm from the footprint edge (it must lie on an edge)."),
				Name, SocketName, FText::AsNumber(FMath::RoundToInt(EdgeDistance))));
			continue;
		}
		const FVector2D Outward = GetEdgeOutwardNormal(Edge);
		const double Angle = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector2D::DotProduct(Outward, Socket.GetDirection()), -1.0, 1.0)));
		if (Angle > SocketAngleTolerance)
		{
			Add(true, ESubject::Socket, S, FText::Format(LOCTEXT("SocketFacing", "{0}: socket {1} faces {2} degrees away from its edge's outward normal (Yaw should be {3})."),
				Name, SocketName, FText::AsNumber(FMath::RoundToInt(Angle)), FText::AsNumber(FMath::RoundToInt(FMath::RadiansToDegrees(FMath::Atan2(Outward.Y, Outward.X))))));
		}
		const double Length = FVector2D::Distance(Footprint[Edge], Footprint[(Edge + 1) % N]);
		const double FromEnds = FMath::Min(EdgeT, 1.0 - EdgeT) * Length;
		if (FromEnds + SocketEdgeTolerance < Socket.Width * 0.5)
		{
			Add(true, ESubject::Socket, S, FText::Format(LOCTEXT("SocketTooWide", "{0}: socket {1} ({2} cm wide) does not fit on its footprint edge."),
				Name, SocketName, FText::AsNumber(FMath::RoundToInt(Socket.Width))));
		}
	}

	for (int32 M = 0; M < Markers.Num(); ++M)
	{
		const FMapForgeRoomMarker& Marker = Markers[M];
		const FText MarkerName = FText::FromString(Marker.Name.IsNone() ? FString::Printf(TEXT("#%d"), M) : Marker.Name.ToString());
		if (!Marker.Tag.IsValid())
		{
			Add(true, ESubject::Marker, M, FText::Format(LOCTEXT("MarkerNoTag", "{0}: marker {1} has no tag."), Name, MarkerName));
		}
		if (!Geometry::IsPointInPolygon(Footprint, Marker.Location))
		{
			Add(false, ESubject::Marker, M, FText::Format(LOCTEXT("MarkerOutside", "{0}: marker {1} lies outside the footprint."), Name, MarkerName));
		}
	}
	if (Prefab.IsNull())
	{
		Add(false, ESubject::Module, INDEX_NONE, FText::Format(LOCTEXT("NoPrefab", "{0}: has no prefab, so placed copies are invisible (unless the theme provides one)."), Name));
	}
}

const FMapForgeRoomCap* UMapForgeRoomKit::FindCap(const FGameplayTag& SizeTag) const
{
	return Caps.FindByPredicate([&SizeTag](const FMapForgeRoomCap& Cap) { return Cap.SizeTag == SizeTag; });
}

void UMapForgeRoomKit::ValidateKit(TArray<FText>& OutErrors, TArray<FText>& OutWarnings) const
{
	TArray<FMapForgeRoomIssue> Issues;
	CollectIssues(Issues);
	for (FMapForgeRoomIssue& Issue : Issues)
	{
		(Issue.bError ? OutErrors : OutWarnings).Add(MoveTemp(Issue.Text));
	}
}

void UMapForgeRoomKit::CollectIssues(TArray<FMapForgeRoomIssue>& OutIssues) const
{
	using ESubject = FMapForgeRoomIssue::ESubject;
	auto Add = [&OutIssues](bool bError, ESubject Subject, int32 Module, int32 Index, FText Text)
	{
		FMapForgeRoomIssue& Issue = OutIssues.AddDefaulted_GetRef();
		Issue.bError = bError;
		Issue.Subject = Subject;
		Issue.Module = Module;
		Issue.Index = Index;
		Issue.Text = MoveTemp(Text);
	};

	if (Modules.IsEmpty())
	{
		Add(true, ESubject::Kit, INDEX_NONE, INDEX_NONE, FText::Format(LOCTEXT("EmptyKit", "{0}: the kit has no modules."), FText::FromString(GetName())));
	}
	TArray<FGameplayTag> Sizes;
	for (int32 I = 0; I < Modules.Num(); ++I)
	{
		const UMapForgeRoomModule* Module = Modules[I];
		if (!Module)
		{
			Add(true, ESubject::Kit, I, INDEX_NONE, FText::Format(LOCTEXT("NullModule", "{0}: module entry {1} is empty."), FText::FromString(GetName()), I));
			continue;
		}
		const int32 First = OutIssues.Num();
		Module->CollectIssues(OutIssues);
		for (int32 J = First; J < OutIssues.Num(); ++J)
		{
			OutIssues[J].Module = I;
		}
		for (const FMapForgeRoomSocket& Socket : Module->Sockets)
		{
			if (Socket.SizeTag.IsValid())
			{
				Sizes.AddUnique(Socket.SizeTag);
			}
		}
	}
	for (const FGameplayTag& Size : Sizes)
	{
		const int32 CapIndex = Caps.IndexOfByPredicate([&Size](const FMapForgeRoomCap& Cap) { return Cap.SizeTag == Size; });
		if (CapIndex == INDEX_NONE || Caps[CapIndex].WallCap.IsNull())
		{
			Add(false, ESubject::Cap, INDEX_NONE, CapIndex, FText::Format(LOCTEXT("NoCap", "{0}: no wall cap for socket size {1}; unused sockets of that size stay open."),
				FText::FromString(GetName()), FText::FromName(Size.GetTagName())));
		}
	}
}

#if WITH_EDITOR
EDataValidationResult UMapForgeRoomModule::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	TArray<FText> Errors;
	TArray<FText> Warnings;
	ValidateModule(Errors, Warnings);
	for (const FText& E : Errors) { Context.AddError(E); }
	for (const FText& W : Warnings) { Context.AddWarning(W); }
	return Errors.IsEmpty() ? CombineDataValidationResults(Result, EDataValidationResult::Valid) : EDataValidationResult::Invalid;
}

EDataValidationResult UMapForgeRoomKit::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);
	TArray<FText> Errors;
	TArray<FText> Warnings;
	ValidateKit(Errors, Warnings);
	for (const FText& E : Errors) { Context.AddError(E); }
	for (const FText& W : Warnings) { Context.AddWarning(W); }
	return Errors.IsEmpty() ? CombineDataValidationResults(Result, EDataValidationResult::Valid) : EDataValidationResult::Invalid;
}

void UMapForgeRoomModule::RefreshMarkersFromPrefab()
{
	UClass* Class = Prefab.LoadSynchronous();
	if (!Class)
	{
		return;
	}
	struct FFound
	{
		FString Name;
		const UMapForgeAnchorMarker* Marker;
		FTransform Relative;
	};
	TArray<FFound> Found;

	// Native components of the class default object.
	if (const AActor* CDO = Class->GetDefaultObject<AActor>())
	{
		TInlineComponentArray<UMapForgeAnchorMarker*> Components(CDO);
		for (const UMapForgeAnchorMarker* Marker : Components)
		{
			FTransform T = Marker->GetRelativeTransform();
			for (const USceneComponent* Parent = Marker->GetAttachParent(); Parent && Parent != CDO->GetRootComponent(); Parent = Parent->GetAttachParent())
			{
				T = T * Parent->GetRelativeTransform();
			}
			Found.Add({ Marker->MarkerName.IsNone() ? Marker->GetName() : Marker->MarkerName.ToString(), Marker, T });
		}
	}
	// Components added in Blueprints (this class and its Blueprint parents).
	for (UClass* It = Class; It; It = It->GetSuperClass())
	{
		const UBlueprintGeneratedClass* BPClass = Cast<UBlueprintGeneratedClass>(It);
		const USimpleConstructionScript* SCS = BPClass ? BPClass->SimpleConstructionScript.Get() : nullptr;
		if (!SCS)
		{
			continue;
		}
		for (USCS_Node* Node : SCS->GetAllNodes())
		{
			const UMapForgeAnchorMarker* Marker = Node ? Cast<UMapForgeAnchorMarker>(Node->ComponentTemplate) : nullptr;
			if (!Marker)
			{
				continue;
			}
			FTransform T = Marker->GetRelativeTransform();
			// Up to (not including) the root node: the root sits at the actor transform.
			for (const USCS_Node* Parent = SCS->FindParentNode(Node); Parent && SCS->FindParentNode(const_cast<USCS_Node*>(Parent)); Parent = SCS->FindParentNode(const_cast<USCS_Node*>(Parent)))
			{
				if (const USceneComponent* ParentTemplate = Cast<USceneComponent>(Parent->ComponentTemplate))
				{
					T = T * ParentTemplate->GetRelativeTransform();
				}
			}
			Found.Add({ Marker->MarkerName.IsNone() ? Node->GetVariableName().ToString() : Marker->MarkerName.ToString(), Marker, T });
		}
	}
	Found.Sort([](const FFound& A, const FFound& B) { return A.Name < B.Name; });

	Modify();
	TArray<FMapForgeRoomMarker> Old = MoveTemp(Markers);
	Markers.Reset();
	for (const FFound& F : Found)
	{
		FMapForgeRoomMarker& Marker = Markers.AddDefaulted_GetRef();
		Marker.Name = FName(*F.Name);
		Marker.Tag = F.Marker->Tag;
		Marker.Location = FVector2D(F.Relative.GetLocation().X, F.Relative.GetLocation().Y);
		Marker.Yaw = float(F.Relative.Rotator().Yaw);
		Marker.Radius = F.Marker->Radius;
		Marker.Params = F.Marker->Params;
		if (const FMapForgeRoomMarker* Previous = Old.FindByPredicate([&Marker](const FMapForgeRoomMarker& M) { return M.Name == Marker.Name; }))
		{
			Marker.Chance = Previous->Chance;
		}
	}
}
#endif

#undef LOCTEXT_NAMESPACE
