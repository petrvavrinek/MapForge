#pragma once

#include "CoreMinimal.h"
#include "Realization/MapForgeRealizer.h"

#include "MapForgeRealizer_RoomKit.generated.h"

class UMapForgeCutawayComponent;
class UMapForgeRoomKit;
class UMaterialInstanceDynamic;
class UMaterialInterface;
struct FStreamableHandle;

/**
 * Room Kit: assembles a room-kit dungeon (FMapLayout::Rooms, from Place Room Modules).
 *
 * Spawns each room's module prefab at its placement (the theme's prefab set for the module's ThemeKey replaces the module's own prefab), a wall cap in every
 * socket no connection or nothing else uses (the kit's cap for the socket's size), and the kit's optional door frame once per connection.
 * Pieces are keyed by the heightfield chunk their position falls into and spawned chunk by chunk.
 * The kit is read on the game thread at the start of Apply; the prefab classes then load asynchronously (Apply returns Continue until they are in).
 *
 * Cut-away (as the Cave Walls realizer's): on machines with a local player, module materials that have the CutawayRadius parameter (M_MapForge_CaveWall and its
 * instances) are swapped for per-instance dynamic instances that a UMapForgeCutawayComponent drives, and the module primitives with collision are its
 * occluders.
 */
UCLASS(meta = (DisplayName = "Room Kit"))
class MAPFORGE_API UMapForgeRealizer_RoomKit : public UMapForgeRealizer
{
	GENERATED_BODY()

public:
	/** Raises every piece, cm. */
	UPROPERTY(EditAnywhere, Category = "MapForge|RoomKit")
	float HeightOffset = 0.f;

	/** Spawn the kit's door frames at connections. */
	UPROPERTY(EditAnywhere, Category = "MapForge|RoomKit")
	bool bSpawnDoors = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|RoomKit|Cutaway")
	bool bCutaway = true;

	UPROPERTY(EditAnywhere, Category = "MapForge|RoomKit|Cutaway", meta = (ClampMin = "0"))
	float CutawayRadius = 350.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|RoomKit|Cutaway", meta = (ClampMin = "0"))
	float CutawayHeight = 150.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|RoomKit|Cutaway", meta = (ClampMin = "0"))
	float CutawaySoftness = 120.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|RoomKit|Cutaway", meta = (ClampMin = "0"))
	float CutawayCameraOffset = 120.f;

	UPROPERTY(EditAnywhere, Category = "MapForge|RoomKit|Cutaway", meta = (ClampMin = "0"))
	float CutawayFadeTime = 0.2f;

	/** Rooms build the walls and floor the terrain would. */
	virtual EMapForgeRealizerStage GetStage() const override { return EMapForgeRealizerStage::Terrain; }
	virtual void Prepare(FMapForgePrepareContext& Ctx) override;
	virtual EMapForgeApplyResult Apply(FMapForgeApplyContext& Ctx) override;
	virtual void Teardown() override;

	enum class EPieceKind : uint8
	{
		Room,
		Cap,
		Door
	};

	/** Rooms, caps and doors resolved at the start of Apply (pieces without a class are counted but not spawned). */
	int32 GetPieceCount(EPieceKind Kind) const;
	/** Spawned actors of one kind. */
	int32 GetSpawnedCount(EPieceKind Kind) const;
	/** Chunks that hold at least one piece, sorted. */
	TArray<FIntPoint> GetChunkKeys() const;
	/** Actors spawned in one chunk. */
	TArray<AActor*> GetChunkActors(const FIntPoint& Chunk) const;
	UMapForgeCutawayComponent* GetCutaway() const { return Cutaway; }

protected:
	virtual void ResetPreparedData() override;

private:
	struct FPiece
	{
		EPieceKind Kind = EPieceKind::Room;
		/** Room index (Room, Cap) or connection index (Door). */
		int32 Owner = INDEX_NONE;
		int32 Socket = INDEX_NONE;
		FIntPoint Chunk = FIntPoint::ZeroValue;
		/** Instance-local. */
		FTransform Transform;
		FSoftObjectPath Class;
		FString Label;
		TWeakObjectPtr<AActor> Actor;
	};

	bool ResolvePieces(FMapForgeApplyContext& Ctx);
	void SetUpCutaway(FMapForgeApplyContext& Ctx);
	void AddToCutaway(AActor& Actor);
	FIntPoint ChunkOf(const FVector2D& Position) const;

	/** Copied from the layout in Prepare. */
	FMapRoomGraph Rooms;
	FVector2D ChunkOrigin = FVector2D::ZeroVector;
	double ChunkSize = 6400.0;
	FBox2D CutawayBounds = FBox2D(ForceInit);

	bool bResolved = false;
	/** Sorted by chunk, then kind, then owner, then socket. */
	TArray<FPiece> Pieces;
	int32 NextPiece = 0;
	TSharedPtr<FStreamableHandle> LoadHandle;

	UPROPERTY(Transient)
	TObjectPtr<UMapForgeRoomKit> Kit;

	UPROPERTY(Transient)
	TObjectPtr<UMapForgeCutawayComponent> Cutaway;

	/** Source material -> its dynamic instance driven by the cut-away. */
	UPROPERTY(Transient)
	TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInstanceDynamic>> CutawayMaterials;
};
