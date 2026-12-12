#pragma once

#include "CoreMinimal.h"
#include "Factories/Factory.h"

#include "MapForgeAssetFactories.generated.h"

/** Creates UMapForgeGraph assets (Content Browser and editor scripting). */
UCLASS()
class MAPFORGEEDITOR_API UMapForgeGraphFactory : public UFactory
{
	GENERATED_BODY()

public:
	UMapForgeGraphFactory();

	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
};

/** Creates UMapForgeMapType assets. */
UCLASS()
class MAPFORGEEDITOR_API UMapForgeMapTypeFactory : public UFactory
{
	GENERATED_BODY()

public:
	UMapForgeMapTypeFactory();

	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
};

/** Creates UMapForgeTheme assets. */
UCLASS()
class MAPFORGEEDITOR_API UMapForgeThemeFactory : public UFactory
{
	GENERATED_BODY()

public:
	UMapForgeThemeFactory();

	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
};

/** Creates UMapForgeWorldAsset assets (the map network). */
UCLASS()
class MAPFORGEEDITOR_API UMapForgeWorldAssetFactory : public UFactory
{
	GENERATED_BODY()

public:
	UMapForgeWorldAssetFactory();

	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
};

/** Creates UMapForgeAnchorHandlerSet assets. */
UCLASS()
class MAPFORGEEDITOR_API UMapForgeAnchorHandlerSetFactory : public UFactory
{
	GENERATED_BODY()

public:
	UMapForgeAnchorHandlerSetFactory();

	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
};

/** Creates UMapForgeRoomModule assets. */
UCLASS()
class MAPFORGEEDITOR_API UMapForgeRoomModuleFactory : public UFactory
{
	GENERATED_BODY()

public:
	UMapForgeRoomModuleFactory();

	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
};

/** Creates UMapForgeRoomKit assets. */
UCLASS()
class MAPFORGEEDITOR_API UMapForgeRoomKitFactory : public UFactory
{
	GENERATED_BODY()

public:
	UMapForgeRoomKitFactory();

	virtual UObject* FactoryCreateNew(UClass* InClass, UObject* InParent, FName InName, EObjectFlags Flags, UObject* Context, FFeedbackContext* Warn) override;
	virtual FText GetDisplayName() const override;
};
