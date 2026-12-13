#pragma once

#include "CoreMinimal.h"

#include "MapForgeTypes.generated.h"

/** Stable 64-bit identifier for layout elements (regions, POIs, portals, anchors...). 0 = invalid. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeId
{
	GENERATED_BODY()

	FMapForgeId() = default;
	explicit FMapForgeId(uint64 InValue) : Value(InValue) {}

	/**
	 * Derives an id from the creating node's GUID and the element's index in that node's sorted output.
	 * Salt separates element kinds when one node emits several (e.g. POIs and their anchors).
	 * Never returns 0.
	 */
	static FMapForgeId Make(const FGuid& NodeGuid, int32 Index, uint32 Salt = 0);

	bool IsValid() const { return Value != 0; }

	FString ToString() const { return FString::Printf(TEXT("0x%016llx"), Value); }

	bool operator==(const FMapForgeId& Other) const { return Value == Other.Value; }
	bool operator!=(const FMapForgeId& Other) const { return Value != Other.Value; }
	bool operator<(const FMapForgeId& Other) const { return Value < Other.Value; }

	friend uint32 GetTypeHash(const FMapForgeId& Id) { return ::GetTypeHash(Id.Value); }

	UPROPERTY(SaveGame, EditAnywhere, Category = "MapForge|Id")
	uint64 Value = 0;
};

namespace UE::MapForge
{
	/** Seed for a node's FRandomStream: Hash(InstanceSeed, NodeGuid, Attempt). */
	MAPFORGE_API int32 MakeNodeSeed(int32 InstanceSeed, const FGuid& NodeGuid, int32 Attempt);
}
