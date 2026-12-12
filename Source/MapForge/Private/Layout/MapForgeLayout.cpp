#include "Layout/MapForgeLayout.h"

void FMapHeightField::Init(const FVector2D& InOrigin, int32 InNumVertsX, int32 InNumVertsY, float InCellSize, int32 InChunkCells)
{
	Origin = InOrigin;
	CellSize = FMath::Max(InCellSize, 1.f);
	NumVertsX = FMath::Max(InNumVertsX, 2);
	NumVertsY = FMath::Max(InNumVertsY, 2);
	ChunkCells = FMath::Max(InChunkCells, 1);
	NumChunksX = FMath::DivideAndRoundUp(NumVertsX, ChunkCells);
	NumChunksY = FMath::DivideAndRoundUp(NumVertsY, ChunkCells);

	Chunks.Reset();
	Chunks.SetNum(NumChunksX * NumChunksY);
	for (int32 CY = 0; CY < NumChunksY; ++CY)
	{
		for (int32 CX = 0; CX < NumChunksX; ++CX)
		{
			Chunks[CY * NumChunksX + CX].Heights.SetNumZeroed(GetChunkWidth(CX) * GetChunkHeight(CY));
		}
	}
}

float FMapHeightField::SampleHeight(const FVector2D& LocalPosition) const
{
	if (!IsValid())
	{
		return 0.f;
	}

	const double FX = FMath::Clamp((LocalPosition.X - Origin.X) / CellSize, 0.0, double(NumVertsX - 1));
	const double FY = FMath::Clamp((LocalPosition.Y - Origin.Y) / CellSize, 0.0, double(NumVertsY - 1));
	const int32 X0 = FMath::Min(FMath::FloorToInt32(FX), NumVertsX - 2);
	const int32 Y0 = FMath::Min(FMath::FloorToInt32(FY), NumVertsY - 2);
	const float TX = float(FX - X0);
	const float TY = float(FY - Y0);

	const float H00 = GetHeight(X0, Y0);
	const float H10 = GetHeight(X0 + 1, Y0);
	const float H01 = GetHeight(X0, Y0 + 1);
	const float H11 = GetHeight(X0 + 1, Y0 + 1);
	return FMath::Lerp(FMath::Lerp(H00, H10, TX), FMath::Lerp(H01, H11, TX), TY);
}

FVector2f FMapHeightField::GetHeightRange() const
{
	FVector2f Range(TNumericLimits<float>::Max(), TNumericLimits<float>::Lowest());
	for (const FMapHeightFieldChunk& Chunk : Chunks)
	{
		for (const float H : Chunk.Heights)
		{
			Range.X = FMath::Min(Range.X, H);
			Range.Y = FMath::Max(Range.Y, H);
		}
	}
	return Range.X <= Range.Y ? Range : FVector2f::ZeroVector;
}

void FMapHeightField::CopyToArray(TArray<float>& OutHeights) const
{
	OutHeights.SetNumUninitialized(NumVertsX * NumVertsY);
	for (int32 CY = 0; CY < NumChunksY; ++CY)
	{
		for (int32 CX = 0; CX < NumChunksX; ++CX)
		{
			const FMapHeightFieldChunk& Chunk = Chunks[CY * NumChunksX + CX];
			const int32 Width = GetChunkWidth(CX);
			const int32 Height = GetChunkHeight(CY);
			for (int32 LY = 0; LY < Height; ++LY)
			{
				FMemory::Memcpy(&OutHeights[(CY * ChunkCells + LY) * NumVertsX + CX * ChunkCells], &Chunk.Heights[LY * Width], Width * sizeof(float));
			}
		}
	}
}

void FMapHeightField::SetFromArray(TConstArrayView<float> Heights)
{
	check(Heights.Num() == NumVertsX * NumVertsY);
	for (int32 CY = 0; CY < NumChunksY; ++CY)
	{
		for (int32 CX = 0; CX < NumChunksX; ++CX)
		{
			FMapHeightFieldChunk& Chunk = Chunks[CY * NumChunksX + CX];
			const int32 Width = GetChunkWidth(CX);
			const int32 Height = GetChunkHeight(CY);
			for (int32 LY = 0; LY < Height; ++LY)
			{
				FMemory::Memcpy(&Chunk.Heights[LY * Width], &Heights[(CY * ChunkCells + LY) * NumVertsX + CX * ChunkCells], Width * sizeof(float));
			}
		}
	}
}

float FMapMask::Sample(const FVector2D& LocalPosition) const
{
	if (SizeX <= 0 || SizeY <= 0 || Values.Num() != SizeX * SizeY)
	{
		return 0.f;
	}

	const double FX = FMath::Clamp((LocalPosition.X - Origin.X) / CellSize, 0.0, double(SizeX - 1));
	const double FY = FMath::Clamp((LocalPosition.Y - Origin.Y) / CellSize, 0.0, double(SizeY - 1));
	const int32 X0 = FMath::FloorToInt32(FX);
	const int32 Y0 = FMath::FloorToInt32(FY);
	const int32 X1 = FMath::Min(X0 + 1, SizeX - 1);
	const int32 Y1 = FMath::Min(Y0 + 1, SizeY - 1);
	const float TX = float(FX - X0);
	const float TY = float(FY - Y0);

	const float V00 = Values[Y0 * SizeX + X0];
	const float V10 = Values[Y0 * SizeX + X1];
	const float V01 = Values[Y1 * SizeX + X0];
	const float V11 = Values[Y1 * SizeX + X1];
	return FMath::Lerp(FMath::Lerp(V00, V10, TX), FMath::Lerp(V01, V11, TX), TY);
}

const FMapMask* FMapLayout::FindMask(FName Name) const
{
	return Masks.FindByPredicate([Name](const FMapMask& Mask) { return Mask.Name == Name; });
}

void UE::MapForge::QuantizeLayout(FMapLayout& Layout)
{
	for (FMapHeightFieldChunk& Chunk : Layout.HeightField.Chunks)
	{
		for (float& Height : Chunk.Heights)
		{
			Height = QuantizeValue(Height, HeightQuantizationScale);
		}
	}
	for (FMapMask& Mask : Layout.Masks)
	{
		for (float& Value : Mask.Values)
		{
			Value = QuantizeValue(Value, MaskQuantizationScale);
		}
	}
}
