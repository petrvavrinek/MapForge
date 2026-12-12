#include "MapForgeAssetFactories.h"

#include "Graph/MapForgeGraph.h"
#include "MapForgeMapType.h"
#include "Realization/MapForgeTheme.h"
#include "Rooms/MapForgeRoomKit.h"
#include "Anchors/MapForgeAnchorHandler.h"
#include "World/MapForgeWorldAsset.h"

#define LOCTEXT_NAMESPACE "MapForgeAssetFactories"

UMapForgeGraphFactory::UMapForgeGraphFactory()
{
	SupportedClass = UMapForgeGraph::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UMapForgeGraphFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UMapForgeGraph>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UMapForgeGraphFactory::GetDisplayName() const
{
	return LOCTEXT("GraphDisplayName", "Generation Graph");
}

UMapForgeMapTypeFactory::UMapForgeMapTypeFactory()
{
	SupportedClass = UMapForgeMapType::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UMapForgeMapTypeFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	UMapForgeMapType* MapType = NewObject<UMapForgeMapType>(InParent, InClass, InName, Flags | RF_Transactional);
	// New Map Types start with the default outdoor realizer stack.
	MapType->ResetToDefaultRealizers();
	return MapType;
}

FText UMapForgeMapTypeFactory::GetDisplayName() const
{
	return LOCTEXT("MapTypeDisplayName", "Map Type");
}

UMapForgeThemeFactory::UMapForgeThemeFactory()
{
	SupportedClass = UMapForgeTheme::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UMapForgeThemeFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UMapForgeTheme>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UMapForgeThemeFactory::GetDisplayName() const
{
	return LOCTEXT("ThemeDisplayName", "Theme");
}

UMapForgeWorldAssetFactory::UMapForgeWorldAssetFactory()
{
	SupportedClass = UMapForgeWorldAsset::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UMapForgeWorldAssetFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UMapForgeWorldAsset>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UMapForgeWorldAssetFactory::GetDisplayName() const
{
	return LOCTEXT("WorldDisplayName", "World (Map Network)");
}

UMapForgeAnchorHandlerSetFactory::UMapForgeAnchorHandlerSetFactory()
{
	SupportedClass = UMapForgeAnchorHandlerSet::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UMapForgeAnchorHandlerSetFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UMapForgeAnchorHandlerSet>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UMapForgeAnchorHandlerSetFactory::GetDisplayName() const
{
	return LOCTEXT("HandlerSetDisplayName", "Anchor Handler Set");
}

UMapForgeRoomModuleFactory::UMapForgeRoomModuleFactory()
{
	SupportedClass = UMapForgeRoomModule::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UMapForgeRoomModuleFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UMapForgeRoomModule>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UMapForgeRoomModuleFactory::GetDisplayName() const
{
	return LOCTEXT("RoomModuleDisplayName", "Room Module");
}

UMapForgeRoomKitFactory::UMapForgeRoomKitFactory()
{
	SupportedClass = UMapForgeRoomKit::StaticClass();
	bCreateNew = true;
	bEditAfterNew = true;
}

UObject* UMapForgeRoomKitFactory::FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn)
{
	return NewObject<UMapForgeRoomKit>(InParent, InClass, InName, Flags | RF_Transactional);
}

FText UMapForgeRoomKitFactory::GetDisplayName() const
{
	return LOCTEXT("RoomKitDisplayName", "Room Kit");
}

#undef LOCTEXT_NAMESPACE
