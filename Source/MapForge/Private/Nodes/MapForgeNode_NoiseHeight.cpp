#include "Nodes/MapForgeNode_NoiseHeight.h"

#include "Async/ParallelFor.h"
#include "Graph/MapForgeNodeContext.h"
#include "Util/MapForgeNoise.h"

void UMapForgeNode_NoiseHeight::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddInput(TEXT("Domain"), EMapForgeDataType::Domain);
	Pins.AddOutput(TEXT("HeightField"), EMapForgeDataType::HeightField);
}

EMapForgeNodeResult UMapForgeNode_NoiseHeight::Execute(FMapForgeNodeContext& Ctx) const
{
	using namespace UE::MapForge;

	const TSharedPtr<const FMapForgeDomainData> Domain = Ctx.GetInput<FMapForgeDomainData>(TEXT("Domain"));
	if (!Domain || !Domain->Bounds.bIsValid)
	{
		Ctx.Error(TEXT("Missing or empty Domain."));
		return EMapForgeNodeResult::Error;
	}

	const double Cell = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, CellSize), CellSize), 25.0);
	const double Chunk = FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, ChunkSize), ChunkSize), 500.0);
	const double Base = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, BaseHeight), BaseHeight);
	const double Amp = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Amplitude), Amplitude);
	const double Frequency = 1.0 / FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Wavelength), Wavelength), 100.0);
	const double Warp = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, WarpStrength), WarpStrength);
	const double WarpFrequency = 1.0 / FMath::Max<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, WarpWavelength), WarpWavelength), 100.0);

	Noise::FFbmSettings Fbm;
	Fbm.Octaves = FMath::Clamp(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Octaves), Octaves), 1, 12);
	Fbm.Lacunarity = FMath::Clamp<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Lacunarity), Lacunarity), 1.1, 4.0);
	Fbm.Gain = FMath::Clamp<double>(Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, Gain), Gain), 0.0, 1.0);
	Fbm.bRidged = Ctx.Resolve(GET_MEMBER_NAME_CHECKED(ThisClass, bRidged), bRidged);
	const Noise::FFbmSettings WarpFbm{ 3, 2.0, 0.5, false };

	const FVector2D Size = Domain->Bounds.GetSize();
	const int32 NumX = FMath::FloorToInt32(Size.X / Cell) + 1;
	const int32 NumY = FMath::FloorToInt32(Size.Y / Cell) + 1;
	if (int64(NumX) * int64(NumY) > 16ll * 1024 * 1024)
	{
		Ctx.Error(FString::Printf(TEXT("Grid %d x %d is too large; increase CellSize."), NumX, NumY));
		return EMapForgeNodeResult::Error;
	}

	FRandomStream& Random = Ctx.GetRandom();
	const uint32 HeightSeed = Random.GetUnsignedInt();
	const uint32 WarpSeedX = Random.GetUnsignedInt();
	const uint32 WarpSeedY = Random.GetUnsignedInt();

	TSharedRef<FMapForgeHeightFieldData> Out = MakeShared<FMapForgeHeightFieldData>();
	FMapHeightField& HF = Out->HeightField;
	HF.Init(Domain->Bounds.Min, NumX, NumY, float(Cell), FMath::Max(1, FMath::RoundToInt32(Chunk / Cell)));

	// Chunks are independent; every vertex is a pure function of its position, so the split cannot change results.
	ParallelFor(HF.Chunks.Num(), [&](int32 ChunkIndex)
	{
		if (Ctx.IsCancelled())
		{
			return;
		}

		const int32 CX = ChunkIndex % HF.NumChunksX;
		const int32 CY = ChunkIndex / HF.NumChunksX;
		const int32 Width = HF.GetChunkWidth(CX);
		const int32 Height = HF.GetChunkHeight(CY);
		TArray<float>& Heights = HF.Chunks[ChunkIndex].Heights;

		for (int32 LY = 0; LY < Height; ++LY)
		{
			for (int32 LX = 0; LX < Width; ++LX)
			{
				FVector2D P = HF.GetVertexPosition(CX * HF.ChunkCells + LX, CY * HF.ChunkCells + LY);
				if (Warp > 0.0)
				{
					const double WX = Noise::Fbm2D(P.X * WarpFrequency, P.Y * WarpFrequency, WarpSeedX, WarpFbm);
					const double WY = Noise::Fbm2D(P.X * WarpFrequency, P.Y * WarpFrequency, WarpSeedY, WarpFbm);
					P += FVector2D(WX, WY) * Warp;
				}
				const double N = Noise::Fbm2D(P.X * Frequency, P.Y * Frequency, HeightSeed, Fbm);
				Heights[LY * Width + LX] = float(Base + Amp * N);
			}
		}
	});

	if (Ctx.IsCancelled())
	{
		return EMapForgeNodeResult::Error;
	}

	Ctx.SetOutput(TEXT("HeightField"), Out);
	return EMapForgeNodeResult::Success;
}
