#include "MapForgeEditorExampleLibrary.h"

#include "Algo/Reverse.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "MapForgeEditorModule.h"
#include "MapForgeGameplayTags.h"
#include "Materials/MaterialInterface.h"
#include "Realization/MapForgeAnchorMarker.h"
#include "Rooms/MapForgeRoomKit.h"

namespace UE::MapForge::EditorExamples
{
	enum class EMat : uint8 { Stone, Wood, Cloth };

	struct FPart
	{
		const TCHAR* Mesh;
		FVector Location;
		FRotator Rotation;
		FVector Scale;
		EMat Material;
	};

	struct FMarker
	{
		FName Name;
		FGameplayTag Tag;
		FVector Location;
		float Yaw;
		float Radius;
	};

	const TCHAR* Cube = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TCHAR* Cylinder = TEXT("/Engine/BasicShapes/Cylinder.Cylinder");
	const TCHAR* Cone = TEXT("/Engine/BasicShapes/Cone.Cone");
	const TCHAR* Sphere = TEXT("/Engine/BasicShapes/Sphere.Sphere");

	/** Parts are centred on the POI (origin = pad centre, Z = 0 on the pad). Engine basic shapes are 1 m, pivot centred. */
	void GetPrefab(EMapForgeExamplePrefab Kind, TArray<FPart>& OutParts, FMarker& OutMarker)
	{
		switch (Kind)
		{
		case EMapForgeExamplePrefab::Camp:
			OutParts.Add({ Cylinder, FVector(0, 0, 10), FRotator::ZeroRotator, FVector(0.9, 0.9, 0.2), EMat::Stone });
			for (const double Yaw : { 0.0, 60.0, 120.0 })
			{
				OutParts.Add({ Cube, FVector(0, 0, 28), FRotator(0, Yaw, 0), FVector(1.4, 0.25, 0.25), EMat::Wood });
			}
			for (const double Angle : { 40.0, 160.0, 280.0 })
			{
				const double A = FMath::DegreesToRadians(Angle);
				OutParts.Add({ Cone, FVector(750 * FMath::Cos(A), 750 * FMath::Sin(A), 140), FRotator(0, Angle, 0), FVector(3.2, 3.2, 2.8), EMat::Cloth });
			}
			OutParts.Add({ Cube, FVector(330, -470, 40), FRotator(0, 10, 0), FVector(0.8), EMat::Wood });
			OutParts.Add({ Cube, FVector(440, -360, 30), FRotator(0, 35, 0), FVector(0.6), EMat::Wood });
			OutParts.Add({ Cube, FVector(260, 260, 20), FRotator(0, 45, 0), FVector(1.6, 0.4, 0.4), EMat::Wood });
			OutMarker = { TEXT("Chest"), MapForgeTags::Anchor_Chest, FVector(420, -480, 0), 45.f, 150.f };
			break;

		case EMapForgeExamplePrefab::Shrine:
			OutParts.Add({ Cylinder, FVector(0, 0, 15), FRotator::ZeroRotator, FVector(6, 6, 0.3), EMat::Stone });
			OutParts.Add({ Cylinder, FVector(0, 0, 42), FRotator::ZeroRotator, FVector(4, 4, 0.25), EMat::Stone });
			OutParts.Add({ Cylinder, FVector(0, 0, 250), FRotator::ZeroRotator, FVector(0.9, 0.9, 4), EMat::Stone });
			OutParts.Add({ Sphere, FVector(0, 0, 510), FRotator::ZeroRotator, FVector(1.3), EMat::Cloth });
			for (const double Angle : { 45.0, 135.0, 225.0, 315.0 })
			{
				const double A = FMath::DegreesToRadians(Angle);
				OutParts.Add({ Cylinder, FVector(240 * FMath::Cos(A), 240 * FMath::Sin(A), 110), FRotator::ZeroRotator, FVector(0.35, 0.35, 1.6), EMat::Stone });
			}
			OutMarker = { TEXT("Shrine"), MapForgeTags::Anchor_Shrine, FVector(0, -380, 0), 90.f, 200.f };
			break;

		case EMapForgeExamplePrefab::Ruins:
			// A broken square of walls (24 m), four pillars (one fallen) and rubble.
			OutParts.Add({ Cube, FVector(-600, 1200, 150), FRotator::ZeroRotator, FVector(12, 0.8, 3), EMat::Stone });
			OutParts.Add({ Cube, FVector(800, 1200, 90), FRotator::ZeroRotator, FVector(6, 0.8, 1.8), EMat::Stone });
			OutParts.Add({ Cube, FVector(-800, -1200, 120), FRotator::ZeroRotator, FVector(8, 0.8, 2.4), EMat::Stone });
			OutParts.Add({ Cube, FVector(600, -1200, 200), FRotator::ZeroRotator, FVector(10, 0.8, 4), EMat::Stone });
			OutParts.Add({ Cube, FVector(1200, 250, 160), FRotator::ZeroRotator, FVector(0.8, 14, 3.2), EMat::Stone });
			OutParts.Add({ Cube, FVector(-1200, -450, 90), FRotator::ZeroRotator, FVector(0.8, 9, 1.8), EMat::Stone });
			OutParts.Add({ Cylinder, FVector(700, 700, 250), FRotator::ZeroRotator, FVector(1, 1, 5), EMat::Stone });
			OutParts.Add({ Cylinder, FVector(-700, 700, 250), FRotator::ZeroRotator, FVector(1, 1, 5), EMat::Stone });
			OutParts.Add({ Cylinder, FVector(700, -700, 120), FRotator::ZeroRotator, FVector(1, 1, 2.4), EMat::Stone });
			OutParts.Add({ Cylinder, FVector(-650, -900, 50), FRotator(0, 30, 90), FVector(1, 1, 4.5), EMat::Stone });
			OutParts.Add({ Cube, FVector(300, -300, 35), FRotator(10, 25, 5), FVector(1.2, 0.9, 0.8), EMat::Stone });
			OutParts.Add({ Cube, FVector(-400, 200, 30), FRotator(0, 60, 12), FVector(0.9), EMat::Stone });
			OutParts.Add({ Cube, FVector(950, -650, 30), FRotator(8, 15, 0), FVector(1.1, 0.7, 0.6), EMat::Stone });
			OutMarker = { TEXT("Guards"), MapForgeTags::Anchor_EnemyCamp, FVector::ZeroVector, 0.f, 900.f };
			break;
		}
	}

	UMaterialInterface* Pick(const FMapForgeExamplePrefabMaterials& Materials, EMat Material)
	{
		switch (Material)
		{
		case EMat::Wood: return Materials.Wood;
		case EMat::Cloth: return Materials.Cloth;
		default: return Materials.Stone;
		}
	}

	void ConfigureMarker(UMapForgeAnchorMarker& Marker, const FMarker& Spec)
	{
		Marker.Tag = Spec.Tag;
		Marker.Radius = Spec.Radius;
		Marker.MarkerName = Spec.Name;
	}

	const FName ExampleActorTag(TEXT("MapForgeExample"));

	/** Removes every component the Blueprint adds. False if some could not be removed. */
	bool ClearComponents(UBlueprint& Blueprint)
	{
		USimpleConstructionScript* SCS = Blueprint.SimpleConstructionScript.Get();
		Blueprint.Modify();
		SCS->Modify();
		// Children before parents: a removed root's children would stay in AllNodes, unreachable but still compiled in.
		const TArray<USCS_Node*> OldNodes = SCS->GetAllNodes();
		for (int32 I = OldNodes.Num() - 1; I >= 0; --I)
		{
			SCS->RemoveNode(OldNodes[I], /*bValidateSceneRootNodes*/ false);
		}
		// Nodes orphaned that way by an earlier build: make them roots so they can be removed.
		for (USCS_Node* Orphan : TArray<USCS_Node*>(SCS->GetAllNodes()))
		{
			SCS->AddNode(Orphan);
			SCS->RemoveNode(Orphan, /*bValidateSceneRootNodes*/ false);
		}
		if (!SCS->GetAllNodes().IsEmpty())
		{
			UE_LOG(LogMapForgeEditor, Error, TEXT("MapForge examples: could not clear the components of %s."), *Blueprint.GetName());
			return false;
		}
		return true;
	}

	/** Static scene root of a rebuilt example Blueprint. */
	USCS_Node* AddStaticRoot(USimpleConstructionScript& SCS)
	{
		USCS_Node* Root = SCS.CreateNode(USceneComponent::StaticClass(), TEXT("Root"));
		CastChecked<USceneComponent>(Root->ComponentTemplate)->SetMobility(EComponentMobility::Static);
		SCS.AddNode(Root);
		return Root;
	}

	/** Static cube part: Box is the part's extent in cm (min, max), local to the actor. */
	bool AddBox(USimpleConstructionScript& SCS, USCS_Node& Root, const FString& Name, const FBox& Box, double Yaw, UMaterialInterface* Material, bool bCollision = true)
	{
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Cube);
		USCS_Node* Node = SCS.CreateNode(UStaticMeshComponent::StaticClass(), *Name);
		UStaticMeshComponent* Template = CastChecked<UStaticMeshComponent>(Node->ComponentTemplate);
		Template->SetMobility(EComponentMobility::Static);
		Template->SetStaticMesh(Mesh);
		// The engine cube is 100 cm, centred on its pivot.
		const FVector Centre = FRotator(0.0, Yaw, 0.0).RotateVector(Box.GetCenter());
		Template->SetRelativeTransform(FTransform(FRotator(0.0, Yaw, 0.0), Centre, Box.GetSize() / 100.0));
		if (Material)
		{
			Template->SetMaterial(0, Material);
		}
		if (!bCollision)
		{
			Template->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		Root.AddChildNode(Node);
		return Mesh != nullptr;
	}
}

bool UMapForgeEditorExampleLibrary::BuildExamplePrefabBlueprint(UBlueprint* Blueprint, EMapForgeExamplePrefab Kind, const FMapForgeExamplePrefabMaterials& Materials)
{
	using namespace UE::MapForge::EditorExamples;

	USimpleConstructionScript* SCS = Blueprint ? Blueprint->SimpleConstructionScript.Get() : nullptr;
	if (!SCS)
	{
		return false;
	}
	if (!ClearComponents(*Blueprint))
	{
		return false;
	}

	TArray<FPart> Parts;
	FMarker Marker;
	GetPrefab(Kind, Parts, Marker);

	// Static root: prefabs are static scenery placed once per realization.
	USCS_Node* Root = AddStaticRoot(*SCS);

	bool bOk = true;
	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		const FPart& Part = Parts[I];
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Part.Mesh);
		bOk &= Mesh != nullptr;
		USCS_Node* Node = SCS->CreateNode(UStaticMeshComponent::StaticClass(), *FString::Printf(TEXT("Part%02d"), I));
		UStaticMeshComponent* Template = CastChecked<UStaticMeshComponent>(Node->ComponentTemplate);
		Template->SetMobility(EComponentMobility::Static);
		Template->SetStaticMesh(Mesh);
		Template->SetRelativeTransform(FTransform(Part.Rotation, Part.Location, Part.Scale));
		if (UMaterialInterface* Material = Pick(Materials, Part.Material))
		{
			Template->SetMaterial(0, Material);
		}
		Root->AddChildNode(Node);
	}

	USCS_Node* MarkerNode = SCS->CreateNode(UMapForgeAnchorMarker::StaticClass(), Marker.Name);
	UMapForgeAnchorMarker* MarkerTemplate = CastChecked<UMapForgeAnchorMarker>(MarkerNode->ComponentTemplate);
	MarkerTemplate->SetMobility(EComponentMobility::Static);
	MarkerTemplate->SetRelativeTransform(FTransform(FRotator(0.0, Marker.Yaw, 0.0), Marker.Location));
	ConfigureMarker(*MarkerTemplate, Marker);
	Root->AddChildNode(MarkerNode);

	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	Blueprint->MarkPackageDirty();
	return bOk;
}

bool UMapForgeEditorExampleLibrary::BuildExamplePrefabLevel(UWorld* World, EMapForgeExamplePrefab Kind, const FMapForgeExamplePrefabMaterials& Materials)
{
	using namespace UE::MapForge::EditorExamples;

	if (!World || !World->PersistentLevel)
	{
		return false;
	}
	// Rerunnable: remove the previous example actors only.
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->ActorHasTag(ExampleActorTag))
		{
			World->EditorDestroyActor(*It, /*bShouldModifyLevel*/ true);
		}
	}

	TArray<FPart> Parts;
	FMarker Marker;
	GetPrefab(Kind, Parts, Marker);

	FActorSpawnParameters Params;
	Params.OverrideLevel = World->PersistentLevel;
	bool bOk = true;
	for (int32 I = 0; I < Parts.Num(); ++I)
	{
		const FPart& Part = Parts[I];
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Part.Mesh);
		bOk &= Mesh != nullptr;
		Params.Name = MakeUniqueObjectName(World->PersistentLevel, AStaticMeshActor::StaticClass(), *FString::Printf(TEXT("Part%02d"), I));
		AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), FTransform(Part.Rotation, Part.Location, Part.Scale), Params);
		if (!Actor)
		{
			bOk = false;
			continue;
		}
		Actor->Tags.Add(ExampleActorTag);
		Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
		if (UMaterialInterface* Material = Pick(Materials, Part.Material))
		{
			Actor->GetStaticMeshComponent()->SetMaterial(0, Material);
		}
		Actor->SetActorLabel(FString::Printf(TEXT("Part%02d"), I));
	}

	// Stable actor name: anchor ids from markers in levels use it when MarkerName is empty.
	Params.Name = MakeUniqueObjectName(World->PersistentLevel, AMapForgeAnchorMarkerActor::StaticClass(), *(Marker.Name.ToString() + TEXT("Marker")));
	AMapForgeAnchorMarkerActor* MarkerActor = World->SpawnActor<AMapForgeAnchorMarkerActor>(AMapForgeAnchorMarkerActor::StaticClass(),
		FTransform(FRotator(0.0, Marker.Yaw, 0.0), Marker.Location), Params);
	if (!MarkerActor || !MarkerActor->GetMarker())
	{
		return false;
	}
	MarkerActor->Tags.Add(ExampleActorTag);
	ConfigureMarker(*MarkerActor->GetMarker(), Marker);
	MarkerActor->SetActorLabel(Marker.Name.ToString());
	World->PersistentLevel->MarkPackageDirty();
	return bOk;
}

bool UMapForgeEditorExampleLibrary::BuildExampleRoomPrefab(UBlueprint* Blueprint, const UMapForgeRoomModule* Module, UMaterialInterface* FloorMaterial,
	UMaterialInterface* WallMaterial, float WallHeight)
{
	using namespace UE::MapForge::EditorExamples;

	USimpleConstructionScript* SCS = Blueprint ? Blueprint->SimpleConstructionScript.Get() : nullptr;
	if (!SCS || !Module || Module->Footprint.Num() < 3 || !ClearComponents(*Blueprint))
	{
		return false;
	}
	USCS_Node* Root = AddStaticRoot(*SCS);

	// Counter-clockwise outline: the inside is on the left of every edge.
	TArray<FVector2D> Outline = Module->Footprint;
	double Area = 0.0;
	for (int32 I = 0; I < Outline.Num(); ++I)
	{
		Area += FVector2D::CrossProduct(Outline[I], Outline[(I + 1) % Outline.Num()]);
	}
	if (Area < 0.0)
	{
		Algo::Reverse(Outline);
	}
	const double Thickness = FMath::Max<double>(Module->WallThickness, 10.0);
	bool bOk = true;

	// Floor: the footprint's bounding box, top at Z = 0 (the example modules are rectangles).
	FBox2D Bounds(Outline);
	bOk &= AddBox(*SCS, *Root, TEXT("Floor"), FBox(FVector(Bounds.Min.X, Bounds.Min.Y, -20.0), FVector(Bounds.Max.X, Bounds.Max.Y, 0.0)), 0.0, FloorMaterial);

	// Walls along every edge, inside the footprint, with gaps at the sockets.
	int32 Piece = 0;
	for (int32 I = 0; I < Outline.Num(); ++I)
	{
		const FVector2D A = Outline[I];
		const FVector2D B = Outline[(I + 1) % Outline.Num()];
		const double Length = FVector2D::Distance(A, B);
		if (Length < 1.0)
		{
			continue;
		}
		const FVector2D Along = (B - A) / Length;
		// Gaps [from, to] along the edge.
		TArray<TPair<double, double>> Gaps;
		for (const FMapForgeRoomSocket& Socket : Module->Sockets)
		{
			const double T = FVector2D::DotProduct(Socket.Location - A, Along);
			const double Off = FMath::Abs(FVector2D::CrossProduct(Along, Socket.Location - A));
			if (Off < UMapForgeRoomModule::SocketEdgeTolerance && T > -1.0 && T < Length + 1.0)
			{
				Gaps.Add({ T - Socket.Width * 0.5, T + Socket.Width * 0.5 });
			}
		}
		Gaps.Sort([](const TPair<double, double>& X, const TPair<double, double>& Y) { return X.Key < Y.Key; });
		// Local frame of the edge: X along it from A, Y into the room.
		const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(Along.Y, Along.X));
		const FVector Origin(A.X, A.Y, 0.0);
		double Cursor = 0.0;
		auto AddWall = [&](double From, double To)
		{
			if (To - From > 1.0)
			{
				const FBox Local(FVector(From, 0.0, 0.0), FVector(To, Thickness, WallHeight));
				const FVector Centre = Origin + FRotator(0.0, Yaw, 0.0).RotateVector(Local.GetCenter());
				// AddBox rotates the box centre by Yaw: hand it the unrotated centre.
				const FVector Unrotated = FRotator(0.0, -Yaw, 0.0).RotateVector(Centre);
				bOk &= AddBox(*SCS, *Root, FString::Printf(TEXT("Wall%02d"), Piece++), FBox(Unrotated - Local.GetExtent(), Unrotated + Local.GetExtent()), Yaw, WallMaterial);
			}
		};
		for (const TPair<double, double>& Gap : Gaps)
		{
			AddWall(Cursor, Gap.Key);
			Cursor = FMath::Max(Cursor, Gap.Value);
		}
		AddWall(Cursor, Length);
	}

	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	Blueprint->MarkPackageDirty();
	return bOk;
}

bool UMapForgeEditorExampleLibrary::BuildExampleRoomCap(UBlueprint* Blueprint, bool bDoorFrame, float Width, float WallThickness, UMaterialInterface* Material, float WallHeight)
{
	using namespace UE::MapForge::EditorExamples;

	USimpleConstructionScript* SCS = Blueprint ? Blueprint->SimpleConstructionScript.Get() : nullptr;
	if (!SCS || !ClearComponents(*Blueprint))
	{
		return false;
	}
	USCS_Node* Root = AddStaticRoot(*SCS);
	const double HalfWidth = Width * 0.5;
	bool bOk = true;
	if (!bDoorFrame)
	{
		// Fills the doorway inside the room's wall (on -X of the socket, which faces out of the room).
		bOk &= AddBox(*SCS, *Root, TEXT("Cap"), FBox(FVector(-WallThickness, -HalfWidth, 0.0), FVector(0.0, HalfWidth, WallHeight)), 0.0, Material);
	}
	else
	{
		// Posts on the wall ends of both rooms and a lintel over the passage; the opening stays Width wide.
		const double Depth = WallThickness * 2.0 + 20.0;
		bOk &= AddBox(*SCS, *Root, TEXT("PostL"), FBox(FVector(-Depth * 0.5, -HalfWidth - 40.0, 0.0), FVector(Depth * 0.5, -HalfWidth, WallHeight)), 0.0, Material);
		bOk &= AddBox(*SCS, *Root, TEXT("PostR"), FBox(FVector(-Depth * 0.5, HalfWidth, 0.0), FVector(Depth * 0.5, HalfWidth + 40.0, WallHeight)), 0.0, Material);
		bOk &= AddBox(*SCS, *Root, TEXT("Lintel"), FBox(FVector(-Depth * 0.5, -HalfWidth, WallHeight - 80.0), FVector(Depth * 0.5, HalfWidth, WallHeight)), 0.0, Material, /*bCollision*/ false);
	}
	FKismetEditorUtilities::CompileBlueprint(Blueprint);
	Blueprint->MarkPackageDirty();
	return bOk;
}
