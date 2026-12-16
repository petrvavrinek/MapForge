#include "Nodes/MapForgeNode_Bounds.h"

#include "Graph/MapForgeNodeContext.h"
#include "Util/MapForgeNoise.h"

void UMapForgeNode_Bounds::DeclarePins(FMapForgePinDeclarations& Pins) const
{
	Pins.AddOutput(TEXT("Domain"), EMapForgeDataType::Domain);
}

EMapForgeNodeResult UMapForgeNode_Bounds::Execute(FMapForgeNodeContext& Ctx) const
{
	const double Width = SizeX;
	const double Height = SizeY;
	const bool bOrganic = bOrganicEdge;
	const double Inset = EdgeInset;
	const double Amplitude = EdgeNoiseAmplitude;
	const double Frequency = EdgeNoiseFrequency;
	const double Squareness = FMath::Clamp<double>(CornerSquareness, 2.0, 16.0);
	const int32 Segments = FMath::Clamp(BoundarySegments, 16, 1024);

	if (Width < 1000.0 || Height < 1000.0)
	{
		Ctx.Error(FString::Printf(TEXT("Size %.0f x %.0f cm is too small (min 1000 cm)."), Width, Height));
		return EMapForgeNodeResult::Error;
	}

	TSharedRef<FMapForgeDomainData> Domain = MakeShared<FMapForgeDomainData>();
	const FVector2D Half(Width * 0.5, Height * 0.5);
	Domain->Bounds = FBox2D(-Half, Half);

	if (bOrganic)
	{
		// Star-shaped outline: superellipse inset from the bounds, pulled inward by seamless noise sampled on a circle.
		const double A = FMath::Max(Half.X - Inset, Half.X * 0.2);
		const double B = FMath::Max(Half.Y - Inset, Half.Y * 0.2);
		const uint32 NoiseSeed = Ctx.GetRandom().GetUnsignedInt();
		const double MinRadius = FMath::Min(A, B) * 0.25;
		const UE::MapForge::Noise::FFbmSettings Fbm{ 3, 2.0, 0.5, false };

		Domain->Boundary.Reserve(Segments);
		for (int32 I = 0; I < Segments; ++I)
		{
			const double Theta = UE_DOUBLE_TWO_PI * double(I) / double(Segments);
			const double C = FMath::Cos(Theta);
			const double S = FMath::Sin(Theta);
			const double Super = FMath::Pow(FMath::Pow(FMath::Abs(C) / A, Squareness) + FMath::Pow(FMath::Abs(S) / B, Squareness), -1.0 / Squareness);
			const double N = UE::MapForge::Noise::Fbm2D(C * Frequency, S * Frequency, NoiseSeed, Fbm);
			const double Radius = FMath::Max(Super - Amplitude * (0.5 + 0.5 * N), MinRadius);
			Domain->Boundary.Add(FVector2D(C, S) * Radius);
		}
	}

	Ctx.SetOutput(TEXT("Domain"), Domain);
	return EMapForgeNodeResult::Success;
}
