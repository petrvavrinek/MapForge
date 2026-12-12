#include "Anchors/MapForgeAnchorHandler.h"

#include "GameplayTagsManager.h"

UObject* UMapForgeAnchorHandlerSet::FindHandler(const FGameplayTag& Tag) const
{
	UObject* Best = nullptr;
	int32 BestDepth = -1;
	for (const FMapForgeAnchorHandlerEntry& Entry : Handlers)
	{
		if (!Entry.Handler || !Entry.Tag.IsValid() || !Tag.MatchesTag(Entry.Tag))
		{
			continue;
		}
		const int32 Depth = UGameplayTagsManager::Get().GetNumberOfTagNodes(Entry.Tag);
		if (Depth > BestDepth)
		{
			Best = Entry.Handler;
			BestDepth = Depth;
		}
	}
	return Best;
}
