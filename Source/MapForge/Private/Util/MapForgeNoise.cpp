#include "Util/MapForgeNoise.h"

namespace UE::MapForge::Noise::Private
{
	FORCEINLINE uint32 HashLattice(int32 X, int32 Y, uint32 Seed)
	{
		uint32 H = Seed ^ (uint32(X) * 0x8da6b343u) ^ (uint32(Y) * 0xd8163841u);
		H ^= H >> 15;
		H *= 0x2c1b3c6du;
		H ^= H >> 12;
		H *= 0x297a2d39u;
		H ^= H >> 15;
		return H;
	}

	FORCEINLINE double Grad(uint32 Hash, double DX, double DY)
	{
		// 8 directions, diagonals normalized.
		constexpr double D = 0.70710678118654752;
		switch (Hash & 7u)
		{
		case 0: return DX;
		case 1: return -DX;
		case 2: return DY;
		case 3: return -DY;
		case 4: return (DX + DY) * D;
		case 5: return (-DX + DY) * D;
		case 6: return (DX - DY) * D;
		default: return (-DX - DY) * D;
		}
	}

	FORCEINLINE double Fade(double T)
	{
		return T * T * T * (T * (T * 6.0 - 15.0) + 10.0);
	}
}

double UE::MapForge::Noise::Gradient2D(double X, double Y, uint32 Seed)
{
	using namespace Private;

	const double FX = FMath::FloorToDouble(X);
	const double FY = FMath::FloorToDouble(Y);
	const int32 X0 = int32(FX);
	const int32 Y0 = int32(FY);
	const double DX = X - FX;
	const double DY = Y - FY;

	const double N00 = Grad(HashLattice(X0, Y0, Seed), DX, DY);
	const double N10 = Grad(HashLattice(X0 + 1, Y0, Seed), DX - 1.0, DY);
	const double N01 = Grad(HashLattice(X0, Y0 + 1, Seed), DX, DY - 1.0);
	const double N11 = Grad(HashLattice(X0 + 1, Y0 + 1, Seed), DX - 1.0, DY - 1.0);

	const double U = Fade(DX);
	const double V = Fade(DY);
	// Unit gradients give a range of about +-0.71; scale to about +-1.
	return FMath::Lerp(FMath::Lerp(N00, N10, U), FMath::Lerp(N01, N11, U), V) * 1.41421356;
}

double UE::MapForge::Noise::Fbm2D(double X, double Y, uint32 Seed, const FFbmSettings& Settings)
{
	double Sum = 0.0;
	double Norm = 0.0;
	double Amplitude = 1.0;
	double Frequency = 1.0;
	const int32 Octaves = FMath::Clamp(Settings.Octaves, 1, 16);

	for (int32 Octave = 0; Octave < Octaves; ++Octave)
	{
		const uint32 OctaveSeed = Seed + uint32(Octave) * 0x9e3779b9u;
		double N = Gradient2D(X * Frequency, Y * Frequency, OctaveSeed);
		if (Settings.bRidged)
		{
			N = 1.0 - FMath::Abs(N);
			N = N * N * 2.0 - 1.0;
		}
		Sum += N * Amplitude;
		Norm += Amplitude;
		Amplitude *= Settings.Gain;
		Frequency *= Settings.Lacunarity;
	}
	return Norm > 0.0 ? Sum / Norm : 0.0;
}
