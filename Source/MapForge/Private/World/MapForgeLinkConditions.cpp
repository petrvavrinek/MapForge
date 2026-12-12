#include "World/MapForgeLinkConditions.h"

#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameplayTagAssetInterface.h"
#include "MapForgeSubsystem.h"

bool FMapForgeCondition_InstanceFlag::IsMet(const FMapForgeConditionContext& Context) const
{
	const FName Node = WorldNode.IsNone() ? Context.FromNode : WorldNode;
	return Context.Subsystem && Context.Subsystem->HasFlag(Node, Flag);
}

FString FMapForgeCondition_InstanceFlag::Describe() const
{
	return Description.IsEmpty() ? FString::Printf(TEXT("Requires %s"), *Flag.ToString()) : Description;
}

namespace UE::MapForge::ConditionPrivate
{
	bool PawnHasTag(const APlayerController* PC, const FGameplayTag& Tag)
	{
		const IGameplayTagAssetInterface* Tags = PC ? Cast<IGameplayTagAssetInterface>(PC->GetPawn()) : nullptr;
		return Tags && Tags->HasMatchingGameplayTag(Tag);
	}
}

bool FMapForgeCondition_HasTag::IsMet(const FMapForgeConditionContext& Context) const
{
	using namespace UE::MapForge::ConditionPrivate;
	if (!Context.Instigator)
	{
		return true; // Display state: a per-player check cannot lock the portal for everyone.
	}
	if (PawnHasTag(Context.Instigator, Tag))
	{
		return true;
	}
	if (bAnyPartyMember)
	{
		for (const APlayerController* PC : Context.Players)
		{
			if (PawnHasTag(PC, Tag))
			{
				return true;
			}
		}
	}
	return false;
}

FString FMapForgeCondition_HasTag::Describe() const
{
	return Description.IsEmpty() ? FString::Printf(TEXT("Requires %s"), *Tag.ToString()) : Description;
}
