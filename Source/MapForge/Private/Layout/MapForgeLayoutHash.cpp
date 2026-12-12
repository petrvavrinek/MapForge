#include "Layout/MapForgeLayoutHash.h"

#include "Hash/CityHash.h"
#include "Layout/MapForgeLayout.h"

namespace UE::MapForge::Private
{
	/** Append-only canonical byte stream. Everything is written little-endian with fixed widths. */
	class FCanonicalWriter
	{
	public:
		void U64(uint64 V) { Bytes.Append(reinterpret_cast<const uint8*>(&V), sizeof(V)); }
		void I64(int64 V) { U64(uint64(V)); }
		void I32(int32 V) { Bytes.Append(reinterpret_cast<const uint8*>(&V), sizeof(V)); }
		void Bool(bool V) { Bytes.Add(V ? 1 : 0); }

		/** Length (cm) quantized to 1 cm. */
		void Cm(double V) { I64(FMath::RoundToInt64(V)); }
		/** Unitless value quantized to 1e-4. */
		void Unit(double V) { I64(FMath::RoundToInt64(V * 10000.0)); }

		void Str(const FString& S)
		{
			const FString Lower = S.ToLower();
			const FTCHARToUTF8 Utf8(*Lower);
			I32(Utf8.Length());
			Bytes.Append(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
		}
		void Name(FName N) { Str(N.ToString()); }
		void Tag(const FGameplayTag& T) { Name(T.GetTagName()); }

		void Tags(const FGameplayTagContainer& C)
		{
			TArray<FString> Names;
			for (const FGameplayTag& T : C)
			{
				Names.Add(T.GetTagName().ToString().ToLower());
			}
			Names.Sort();
			I32(Names.Num());
			for (const FString& N : Names)
			{
				Str(N);
			}
		}

		void Vec2(const FVector2D& V) { Cm(V.X); Cm(V.Y); }
		void Id(const FMapForgeId& InId) { U64(InId.Value); }

		void Transform(const FTransform& T)
		{
			Cm(T.GetLocation().X); Cm(T.GetLocation().Y); Cm(T.GetLocation().Z);
			// Canonical quaternion sign: W >= 0.
			FQuat Q = T.GetRotation().GetNormalized();
			if (Q.W < 0.0) { Q = -Q; }
			Unit(Q.X); Unit(Q.Y); Unit(Q.Z); Unit(Q.W);
			Unit(T.GetScale3D().X); Unit(T.GetScale3D().Y); Unit(T.GetScale3D().Z);
		}

		void Instanced(const FInstancedStruct& S)
		{
			const UScriptStruct* Struct = S.GetScriptStruct();
			Str(Struct ? Struct->GetPathName() : FString());
			if (Struct && S.GetMemory())
			{
				FString Text;
				Struct->ExportText(Text, S.GetMemory(), nullptr, nullptr, PPF_None, nullptr);
				Str(Text);
			}
		}

		uint64 Finish() const { return CityHash64(reinterpret_cast<const char*>(Bytes.GetData()), uint32(Bytes.Num())); }

	private:
		TArray<uint8> Bytes;
	};

	template <typename T>
	TArray<const T*> SortedById(const TArray<T>& Items)
	{
		TArray<const T*> Out;
		Out.Reserve(Items.Num());
		for (const T& Item : Items)
		{
			Out.Add(&Item);
		}
		Out.StableSort([](const T& A, const T& B) { return A.Id < B.Id; });
		return Out;
	}
}

uint64 UE::MapForge::ComputeLayoutHash(const FMapLayout& Layout)
{
	using namespace UE::MapForge::Private;
	FCanonicalWriter W;

	// Header (LayoutHash excluded).
	const FMapLayoutHeader& H = Layout.Header;
	W.I32(H.Seed);
	W.Name(H.MapTypeId);
	W.U64(H.GraphVersion);
	W.Bool(H.Bounds.bIsValid);
	W.Vec2(H.Bounds.Min);
	W.Vec2(H.Bounds.Max);
	W.I32(H.Boundary.Num());
	for (const FVector2D& P : H.Boundary) { W.Vec2(P); }
	W.I32(H.Attempt);

	// Heightfield: geometry + heights quantized to 1 cm, in global vertex order (independent of chunking).
	const FMapHeightField& HF = Layout.HeightField;
	W.Vec2(HF.Origin);
	W.Cm(HF.CellSize);
	W.I32(HF.NumVertsX);
	W.I32(HF.NumVertsY);
	if (HF.IsValid())
	{
		for (int32 Y = 0; Y < HF.NumVertsY; ++Y)
		{
			for (int32 X = 0; X < HF.NumVertsX; ++X)
			{
				W.Cm(HF.GetHeight(X, Y));
			}
		}
		bool bHasHoles = false;
		for (const FMapHeightFieldChunk& Chunk : HF.Chunks) { bHasHoles |= Chunk.HoleMask.Num() > 0; }
		W.Bool(bHasHoles);
		if (bHasHoles)
		{
			for (int32 CY = 0; CY < HF.NumChunksY; ++CY)
			{
				for (int32 CX = 0; CX < HF.NumChunksX; ++CX)
				{
					const FMapHeightFieldChunk& Chunk = HF.Chunks[CY * HF.NumChunksX + CX];
					W.I32(Chunk.HoleMask.Num());
					for (const uint8 Hole : Chunk.HoleMask) { W.Bool(Hole != 0); }
				}
			}
		}
	}

	// Masks, sorted by name. Values are unitless.
	TArray<const FMapMask*> Masks;
	for (const FMapMask& M : Layout.Masks) { Masks.Add(&M); }
	Masks.StableSort([](const FMapMask& A, const FMapMask& B) { return A.Name.ToString().ToLower() < B.Name.ToString().ToLower(); });
	W.I32(Masks.Num());
	for (const FMapMask* M : Masks)
	{
		W.Name(M->Name);
		W.Vec2(M->Origin);
		W.Cm(M->CellSize);
		W.I32(M->SizeX);
		W.I32(M->SizeY);
		W.I32(M->Values.Num());
		for (const float V : M->Values) { W.Unit(V); }
	}

	const TArray<const FMapRegion*> Regions = SortedById(Layout.Regions);
	W.I32(Regions.Num());
	for (const FMapRegion* R : Regions)
	{
		W.Id(R->Id);
		W.I32(R->Polygon.Num());
		for (const FVector2D& P : R->Polygon) { W.Vec2(P); }
		W.Tags(R->Tags);
		W.I32(R->AreaLevel);
	}

	const TArray<const FMapPath*> Paths = SortedById(Layout.Paths);
	W.I32(Paths.Num());
	for (const FMapPath* P : Paths)
	{
		W.Id(P->Id);
		W.Tag(P->Type);
		W.I32(P->Points.Num());
		for (const FMapPathPoint& Pt : P->Points) { W.Vec2(Pt.Pos); W.Cm(Pt.Width); }
		W.Id(P->FromNode);
		W.Id(P->ToNode);
		W.Bool(P->bClosed);
	}

	const TArray<const FMapPOI*> POIs = SortedById(Layout.POIs);
	W.I32(POIs.Num());
	for (const FMapPOI* P : POIs)
	{
		W.Id(P->Id);
		W.Tag(P->Type);
		W.Transform(P->Transform);
		W.I32(int32(P->Footprint.Shape));
		W.Cm(P->Footprint.Radius);
		W.I32(P->Footprint.Polygon.Num());
		for (const FVector2D& Pt : P->Footprint.Polygon) { W.Vec2(Pt); }
		W.Str(P->Content.PrefabLevel.ToSoftObjectPath().ToString());
		W.Str(P->Content.PrefabActor.ToSoftObjectPath().ToString());
		W.Str(P->Content.PCGGraph.ToSoftObjectPath().ToString());
		W.Tag(P->Content.ThemeKey);
		TArray<FMapForgeId> Anchors = P->Anchors;
		Anchors.Sort();
		W.I32(Anchors.Num());
		for (const FMapForgeId& A : Anchors) { W.Id(A); }
		W.I32(P->AreaLevel);
	}

	const TArray<const FMapPortal*> Portals = SortedById(Layout.Portals);
	W.I32(Portals.Num());
	for (const FMapPortal* P : Portals)
	{
		W.Id(P->Id);
		W.Name(P->Key);
		W.Transform(P->Transform);
		W.Tag(P->Kind);
		W.Name(P->Link.WorldNodeId);
		W.Name(P->Link.TargetPortalKey);
	}

	const TArray<const FMapAnchor*> Anchors = SortedById(Layout.Anchors);
	W.I32(Anchors.Num());
	for (const FMapAnchor* A : Anchors)
	{
		W.Id(A->Id);
		W.Tag(A->Tag);
		W.Transform(A->Transform);
		W.Cm(A->Radius);
		W.I32(A->AreaLevel);
		W.Instanced(A->Params);
	}

	// Room graph (room-kit dungeons), in its own (tree) order. The placement statistics are not layout content.
	const FMapRoomGraph& Rooms = Layout.Rooms;
	W.Str(Rooms.Kit.ToString());
	W.I32(Rooms.Rooms.Num());
	for (const FMapRoomPlacement& R : Rooms.Rooms)
	{
		W.Id(R.Id);
		W.Tag(R.Role);
		W.I32(R.Parent);
		W.I32(R.MainPathIndex);
		W.Unit(R.Progress);
		W.Name(R.PortalKey);
		W.Str(R.Module.ToString());
		W.Transform(R.Transform);
		W.I32(R.UsedSockets.Num());
		for (const int32 S : R.UsedSockets) { W.I32(S); }
		W.I32(R.PortalSocket);
	}
	W.I32(Rooms.Connections.Num());
	for (const FMapRoomConnection& C : Rooms.Connections)
	{
		W.I32(C.RoomA);
		W.I32(C.SocketA);
		W.I32(C.RoomB);
		W.I32(C.SocketB);
	}

	// Extensions keep their authored order (their producers are deterministic).
	W.I32(Layout.Extensions.Num());
	for (const FInstancedStruct& E : Layout.Extensions) { W.Instanced(E); }

	return W.Finish();
}

FString UE::MapForge::LayoutHashToString(uint64 Hash)
{
	return FString::Printf(TEXT("%016llx"), Hash);
}
