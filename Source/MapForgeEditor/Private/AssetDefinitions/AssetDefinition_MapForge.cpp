#include "AssetDefinitions/AssetDefinition_MapForge.h"

#include "Editor/MapForgeGraphEditor.h"
#include "Graph/MapForgeGraph.h"
#include "MapForgeMapType.h"
#include "MapType/MapForgeMapTypeEditor.h"
#include "Realization/MapForgeTheme.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Rooms/MapForgeRoomKitEditor.h"
#include "Rooms/MapForgeRoomModuleEditor.h"
#include "Anchors/MapForgeAnchorHandler.h"
#include "World/MapForgeWorldAsset.h"
#include "World/MapForgeWorldEditor.h"

#define LOCTEXT_NAMESPACE "AssetDefinition_MapForge"

namespace UE::MapForge::Editor
{
	const FAssetCategoryPath& MapForgeCategory()
	{
		static const FAssetCategoryPath Category(LOCTEXT("MapForgeCategory", "MapForge"));
		return Category;
	}
}

FText UAssetDefinition_MapForgeGraph::GetAssetDisplayName() const
{
	return LOCTEXT("GraphDisplayName", "Generation Graph");
}

FLinearColor UAssetDefinition_MapForgeGraph::GetAssetColor() const
{
	return FLinearColor(0.15f, 0.65f, 0.35f);
}

TSoftClassPtr<UObject> UAssetDefinition_MapForgeGraph::GetAssetClass() const
{
	return UMapForgeGraph::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MapForgeGraph::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { UE::MapForge::Editor::MapForgeCategory() };
	return Categories;
}

EAssetCommandResult UAssetDefinition_MapForgeGraph::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	for (UMapForgeGraph* Graph : OpenArgs.LoadObjects<UMapForgeGraph>())
	{
		FMapForgeGraphEditor::OpenEditor(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, Graph);
	}
	return EAssetCommandResult::Handled;
}

FText UAssetDefinition_MapForgeMapType::GetAssetDisplayName() const
{
	return LOCTEXT("MapTypeDisplayName", "Map Type");
}

FLinearColor UAssetDefinition_MapForgeMapType::GetAssetColor() const
{
	return FLinearColor(0.1f, 0.45f, 0.75f);
}

TSoftClassPtr<UObject> UAssetDefinition_MapForgeMapType::GetAssetClass() const
{
	return UMapForgeMapType::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MapForgeMapType::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { UE::MapForge::Editor::MapForgeCategory() };
	return Categories;
}

EAssetCommandResult UAssetDefinition_MapForgeMapType::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	for (UMapForgeMapType* MapType : OpenArgs.LoadObjects<UMapForgeMapType>())
	{
		FMapForgeMapTypeEditor::OpenEditor(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, MapType);
	}
	return EAssetCommandResult::Handled;
}

FText UAssetDefinition_MapForgeTheme::GetAssetDisplayName() const
{
	return LOCTEXT("ThemeDisplayName", "Theme");
}

FLinearColor UAssetDefinition_MapForgeTheme::GetAssetColor() const
{
	return FLinearColor(0.75f, 0.45f, 0.1f);
}

TSoftClassPtr<UObject> UAssetDefinition_MapForgeTheme::GetAssetClass() const
{
	return UMapForgeTheme::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MapForgeTheme::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { UE::MapForge::Editor::MapForgeCategory() };
	return Categories;
}

FText UAssetDefinition_MapForgeWorld::GetAssetDisplayName() const
{
	return LOCTEXT("WorldDisplayName", "World (Map Network)");
}

FLinearColor UAssetDefinition_MapForgeWorld::GetAssetColor() const
{
	return FLinearColor(0.25f, 0.5f, 0.9f);
}

TSoftClassPtr<UObject> UAssetDefinition_MapForgeWorld::GetAssetClass() const
{
	return UMapForgeWorldAsset::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MapForgeWorld::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { UE::MapForge::Editor::MapForgeCategory() };
	return Categories;
}

EAssetCommandResult UAssetDefinition_MapForgeWorld::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	for (UMapForgeWorldAsset* World : OpenArgs.LoadObjects<UMapForgeWorldAsset>())
	{
		FMapForgeWorldEditor::OpenEditor(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, World);
	}
	return EAssetCommandResult::Handled;
}

FText UAssetDefinition_MapForgeAnchorHandlerSet::GetAssetDisplayName() const
{
	return LOCTEXT("HandlerSetDisplayName", "Anchor Handler Set");
}

FLinearColor UAssetDefinition_MapForgeAnchorHandlerSet::GetAssetColor() const
{
	return FLinearColor(0.8f, 0.3f, 0.3f);
}

TSoftClassPtr<UObject> UAssetDefinition_MapForgeAnchorHandlerSet::GetAssetClass() const
{
	return UMapForgeAnchorHandlerSet::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MapForgeAnchorHandlerSet::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { UE::MapForge::Editor::MapForgeCategory() };
	return Categories;
}

FText UAssetDefinition_MapForgeRoomModule::GetAssetDisplayName() const
{
	return LOCTEXT("RoomModuleDisplayName", "Room Module");
}

FLinearColor UAssetDefinition_MapForgeRoomModule::GetAssetColor() const
{
	return FLinearColor(0.55f, 0.45f, 0.3f);
}

TSoftClassPtr<UObject> UAssetDefinition_MapForgeRoomModule::GetAssetClass() const
{
	return UMapForgeRoomModule::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MapForgeRoomModule::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { UE::MapForge::Editor::MapForgeCategory() };
	return Categories;
}

FText UAssetDefinition_MapForgeRoomKit::GetAssetDisplayName() const
{
	return LOCTEXT("RoomKitDisplayName", "Room Kit");
}

FLinearColor UAssetDefinition_MapForgeRoomKit::GetAssetColor() const
{
	return FLinearColor(0.45f, 0.35f, 0.2f);
}

TSoftClassPtr<UObject> UAssetDefinition_MapForgeRoomKit::GetAssetClass() const
{
	return UMapForgeRoomKit::StaticClass();
}

TConstArrayView<FAssetCategoryPath> UAssetDefinition_MapForgeRoomKit::GetAssetCategories() const
{
	static const FAssetCategoryPath Categories[] = { UE::MapForge::Editor::MapForgeCategory() };
	return Categories;
}

EAssetCommandResult UAssetDefinition_MapForgeRoomModule::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	for (UMapForgeRoomModule* Module : OpenArgs.LoadObjects<UMapForgeRoomModule>())
	{
		FMapForgeRoomModuleEditor::OpenEditor(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, Module);
	}
	return EAssetCommandResult::Handled;
}

EAssetCommandResult UAssetDefinition_MapForgeRoomKit::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	for (UMapForgeRoomKit* Kit : OpenArgs.LoadObjects<UMapForgeRoomKit>())
	{
		FMapForgeRoomKitEditor::OpenEditor(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, Kit);
	}
	return EAssetCommandResult::Handled;
}

#undef LOCTEXT_NAMESPACE
