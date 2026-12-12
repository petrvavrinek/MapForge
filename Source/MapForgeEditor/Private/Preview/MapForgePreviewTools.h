#pragma once

#include "CoreMinimal.h"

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
}
