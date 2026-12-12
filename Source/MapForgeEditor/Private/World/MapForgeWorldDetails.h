#pragma once

#include "CoreMinimal.h"
#include "IDetailCustomization.h"
#include "IPropertyTypeCustomization.h"

class UMapForgeWorldAsset;

/**
 * Details customizations of the map network editor (instanced on its details views only).
 * Name fields that must match something elsewhere (node ids, portal keys, portal slots, graph parameters) keep their text box and get a dropdown of the values
 * that exist, with a warning icon when the typed value matches none of them.
 */
namespace UE::MapForge::Editor
{
	/** Selection panel: hides the node's editor position, link ends pick node ids and their portal keys. */
	class FWorldSelectionDetails : public IDetailCustomization
	{
	public:
		explicit FWorldSelectionDetails(TWeakObjectPtr<UMapForgeWorldAsset> InAsset) : Asset(InAsset) {}
		virtual void CustomizeDetails(IDetailLayoutBuilder& Builder) override;

	private:
		TWeakObjectPtr<UMapForgeWorldAsset> Asset;
	};

	/** Side-area rule: a summary header; portal slot, count parameter and arrival portal from dropdowns. */
	class FSideAreaRuleCustomization : public IPropertyTypeCustomization
	{
	public:
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> Handle, FDetailWidgetRow& Row, IPropertyTypeCustomizationUtils& Utils) override;
		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> Handle, IDetailChildrenBuilder& Children, IPropertyTypeCustomizationUtils& Utils) override;
	};

	/** Parameter override: one row, name (dropdown of the owner's Map Type parameters) and value. */
	class FParameterOverrideCustomization : public IPropertyTypeCustomization
	{
	public:
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> Handle, FDetailWidgetRow& Row, IPropertyTypeCustomizationUtils& Utils) override;
		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> Handle, IDetailChildrenBuilder& Children, IPropertyTypeCustomizationUtils& Utils) override {}
	};
}
