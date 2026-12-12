#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"

#include "MapForgeLinkConditions.generated.h"

class APlayerController;
class UMapForgeSubsystem;

/** What a portal link condition is evaluated against (server / standalone). */
struct FMapForgeConditionContext
{
	const UMapForgeSubsystem* Subsystem = nullptr;

	/** World node the portal is in. */
	FName FromNode;

	/** The player using the portal; null when the portal's locked state is refreshed for display. */
	const APlayerController* Instigator = nullptr;

	/** Every player of the session (for party-wide checks). */
	TArray<const APlayerController*> Players;
};

/**
 * Base of the conditions on a world link.
 * A link whose conditions are not all met is locked.
 * Subclass in any module (USTRUCT deriving from this one) to add game-specific checks.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeLinkCondition
{
	GENERATED_BODY()

	virtual ~FMapForgeLinkCondition() = default;

	/** Server only. With no Instigator, answer for the portal's display state (party-independent checks only). */
	virtual bool IsMet(const FMapForgeConditionContext& Context) const { return true; }

	/** Short text for the locked portal's prompt, e.g. "Requires: Shrine visited". */
	virtual FString Describe() const { return FString(); }
};

/** Met when a flag is set in the session state of a world node (e.g. "BossCleared" written by a handler). */
USTRUCT(BlueprintType, meta = (DisplayName = "Instance Flag"))
struct MAPFORGE_API FMapForgeCondition_InstanceFlag : public FMapForgeLinkCondition
{
	GENERATED_BODY()

	/** World node whose state is checked. None = the node the portal is in. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Condition")
	FName WorldNode;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Condition")
	FName Flag;

	/** Shown on the locked portal. Empty = "Requires <Flag>". */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Condition")
	FString Description;

	virtual bool IsMet(const FMapForgeConditionContext& Context) const override;
	virtual FString Describe() const override;
};

/**
 * Met when the instigator's pawn (or any party member's, with bAnyPartyMember) has a gameplay tag, through IGameplayTagAssetInterface.
 * Without an instigator (display) the portal counts as open.
 */
USTRUCT(BlueprintType, meta = (DisplayName = "Has Gameplay Tag"))
struct MAPFORGE_API FMapForgeCondition_HasTag : public FMapForgeLinkCondition
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Condition")
	FGameplayTag Tag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Condition")
	bool bAnyPartyMember = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "MapForge|Condition")
	FString Description;

	virtual bool IsMet(const FMapForgeConditionContext& Context) const override;
	virtual FString Describe() const override;
};
