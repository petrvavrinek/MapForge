#pragma once

#include "CoreMinimal.h"

/** Seeded, deterministic 2D gradient noise. Pure functions, safe on any thread. */
namespace UE::MapForge::Noise
{
	/** Gradient (Perlin-style) noise, roughly in [-1, 1]. */
	MAPFORGE_API double Gradient2D(double X, double Y, uint32 Seed);

	struct FFbmSettings
	{
		int32 Octaves = 5;
		double Lacunarity = 2.0;
		double Gain = 0.5;
		/** Ridged multifractal style octaves (sharp crests). */
		bool bRidged = false;
	};

	/** Fractal sum of Gradient2D, normalized to roughly [-1, 1]. */
	MAPFORGE_API double Fbm2D(double X, double Y, uint32 Seed, const FFbmSettings& Settings);
}
