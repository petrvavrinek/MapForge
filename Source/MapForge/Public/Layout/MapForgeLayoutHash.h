#pragma once

#include "CoreMinimal.h"

struct FMapLayout;

namespace UE::MapForge
{
	/**
	 * 64-bit hash over a canonical serialization of the layout: elements sorted by id, masks by name, all coordinates and heights quantized to 1 cm.
	 * Header.LayoutHash itself is not hashed.
	 */
	MAPFORGE_API uint64 ComputeLayoutHash(const FMapLayout& Layout);

	MAPFORGE_API FString LayoutHashToString(uint64 Hash);
}
