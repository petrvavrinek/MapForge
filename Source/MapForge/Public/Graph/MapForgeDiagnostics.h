#pragma once

#include "CoreMinimal.h"

#include "MapForgeDiagnostics.generated.h"

UENUM()
enum class EMapForgeSeverity : uint8
{
	Info,
	Warning,
	Error
};

/** A message from the compiler or from a node during execution. */
struct MAPFORGE_API FMapForgeDiagnostic
{
	EMapForgeSeverity Severity = EMapForgeSeverity::Info;
	FString Message;
	/** Node the message is about. Invalid for graph-level messages. */
	FGuid NodeGuid;
	FString NodeTitle;
	/** Attempt during which it was raised, INDEX_NONE for compile messages. */
	int32 Attempt = INDEX_NONE;

	FString ToString() const;
};

enum class EMapForgeDebugShapeType : uint8
{
	Points,
	/** Open line strip. */
	Polyline,
	/** Closed line loop. */
	Polygon
};

/** Debug geometry emitted by a node, drawn by the preview. Local 2D coordinates; the preview projects them on the heightfield. */
struct FMapForgeDebugShape
{
	EMapForgeDebugShapeType Type = EMapForgeDebugShapeType::Points;
	/** Overlay group, e.g. "Points". The preview toggles overlays per category. */
	FName Category;
	TArray<FVector2D> Points;
	FLinearColor Color = FLinearColor::White;
	/** Point size in pixels, or line thickness. */
	float Size = 0.f;
	FGuid SourceNode;
};

struct FMapForgeNodeTiming
{
	FGuid NodeGuid;
	FString NodeTitle;
	double Milliseconds = 0.0;
	/** Size of the node's outputs, e.g. "312 points, 1 mask 129x129". Empty if the node did not succeed. */
	FString ResultSummary;
};

/** Named numeric graph parameter (exposed by a graph, overridden by Map Types and the preview). Ints and bools are stored as numbers. */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeParameter
{
	GENERATED_BODY()

	FMapForgeParameter() = default;
	FMapForgeParameter(FName InName, double InValue) : Name(InName), Value(InValue) {}

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Parameter")
	FName Name;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Parameter")
	double Value = 0.0;
};

namespace UE::MapForge
{
	MAPFORGE_API bool HasErrors(TConstArrayView<FMapForgeDiagnostic> Diagnostics);

	/** Writes diagnostics to LogMapForge with matching verbosity. */
	MAPFORGE_API void LogDiagnostics(TConstArrayView<FMapForgeDiagnostic> Diagnostics, const FString& Prefix);
}
