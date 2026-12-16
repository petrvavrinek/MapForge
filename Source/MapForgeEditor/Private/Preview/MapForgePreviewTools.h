#pragma once

#include "CoreMinimal.h"

class UMapForgeMapType;

/**
 * Level-editor helpers for AMapForgePreviewActor:
 * - clicking an overlay element in a level viewport selects the preview and shows the element's id, tags, area level and producing node
 *   (AMapForgePreviewActor::SelectedElement);
 * - "Play This Seed" starts PIE in the current level with only that preview generating.
 */
namespace UE::MapForge::Editor::PreviewTools
{
	void Register();
	void Unregister();

	/**
	 * Starts Play In Editor with this Map Type and seed in an empty temporary level, in its own window: no level or asset is edited.
	 * Uses the open level's game mode, so the same character plays.
	 */
	void PlayMapType(const UMapForgeMapType& MapType, int32 Seed);
}
