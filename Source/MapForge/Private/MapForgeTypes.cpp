#include "MapForgeTypes.h"

#include "Hash/CityHash.h"

FMapForgeId FMapForgeId::Make(const FGuid& NodeGuid, int32 Index, uint32 Salt)
{
	const uint64 Data[3] = {
		(uint64(NodeGuid.A) << 32) | uint64(NodeGuid.B),
		(uint64(NodeGuid.C) << 32) | uint64(NodeGuid.D),
		(uint64(uint32(Index)) << 32) | uint64(Salt)
	};
	const uint64 Hash = CityHash64(reinterpret_cast<const char*>(Data), sizeof(Data));
	return FMapForgeId(Hash != 0 ? Hash : 1);
}

int32 UE::MapForge::MakeNodeSeed(int32 InstanceSeed, const FGuid& NodeGuid, int32 Attempt)
{
	const uint64 Data[3] = {
		(uint64(NodeGuid.A) << 32) | uint64(NodeGuid.B),
		(uint64(NodeGuid.C) << 32) | uint64(NodeGuid.D),
		(uint64(uint32(InstanceSeed)) << 32) | uint64(uint32(Attempt))
	};
	const uint64 Hash = CityHash64WithSeed(reinterpret_cast<const char*>(Data), sizeof(Data), 0x4d6170466f726765ull);
	return int32(uint32(Hash ^ (Hash >> 32)));
}
