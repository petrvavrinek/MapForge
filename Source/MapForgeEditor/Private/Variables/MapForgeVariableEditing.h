#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "Graph/MapForgeVariables.h"
#include "IDetailPropertyExtensionHandler.h"
#include "IPropertyTypeCustomization.h"
#include "IStructureDataProvider.h"
#include "UObject/GCObject.h"

class FMenuBuilder;
class UMapForgeGraph;
class UMapForgeMapType;
class UMapForgeNode;

/** Shared pieces of everything that edits graph variables: the Variables panel, node bindings and variable overrides. */
namespace UE::MapForge::Editor
{
	/** Pin, icon and label colour of a variable type. */
	FLinearColor GetValueTypeColor(const FMapForgeValueType& Type);

	/** Runs Edit as one undo step, then tells open editors that the graph changed. */
	void EditGraph(UMapForgeGraph& Graph, const FText& Description, TFunctionRef<void()> Edit);

	/** Adds one entry per variable type: the plain types, then the enums and assets the settings of MapForge nodes use. */
	void BuildVariableTypeMenu(FMenuBuilder& Menu, TFunction<void(const FMapForgeValueType&)> OnPicked);

	/** A copy of some variables that the details panel edits in place of the real ones. */
	class FVariableBag : public IStructureDataProvider, public FGCObject
	{
	public:
		FInstancedPropertyBag Values;

		//~ IStructureDataProvider
		virtual bool IsValid() const override { return Values.IsValid(); }
		virtual const UStruct* GetBaseStructure() const override { return Values.GetPropertyBagStruct(); }
		virtual void GetInstances(TArray<TSharedPtr<FStructOnScope>>& OutInstances, const UStruct* ExpectedBaseStructure) const override;

		//~ FGCObject
		virtual void AddReferencedObjects(FReferenceCollector& Collector) override { Values.AddStructReferencedObjects(Collector); }
		virtual FString GetReferencerName() const override { return TEXT("MapForgeVariableBag"); }
	};

	/**
	 * FMapForgeVariableOverrides: one row per exposed variable of the graph the owner runs, grouped by the variables' categories.
	 * A ticked checkbox means the value is overridden; the others show the value they inherit.
	 */
	class FVariableOverridesCustomization : public IPropertyTypeCustomization, public FSelfRegisteringEditorUndoClient
	{
	public:
		static void Register();
		static void Unregister();

		virtual ~FVariableOverridesCustomization() override;

		//~ IPropertyTypeCustomization
		virtual void CustomizeHeader(TSharedRef<IPropertyHandle> InHandle, FDetailWidgetRow& Row, IPropertyTypeCustomizationUtils& Utils) override;
		virtual void CustomizeChildren(TSharedRef<IPropertyHandle> InHandle, IDetailChildrenBuilder& Children, IPropertyTypeCustomizationUtils& Utils) override;

		//~ FEditorUndoClient
		virtual void PostUndo(bool bSuccess) override { Update(); }
		virtual void PostRedo(bool bSuccess) override { Update(); }

	private:
		struct FSource
		{
			const UMapForgeGraph* Graph = nullptr;
			/** Set if a Map Type's values apply before these. */
			const UMapForgeMapType* MapType = nullptr;
		};

		FSource FindSource() const;
		/** Null when several objects are edited at once. */
		FMapForgeVariableOverrides* GetOverrides() const;
		/** The value the variable has without its override. */
		static FMapForgeValueRef GetInheritedValue(const FSource& Source, const FGuid& Id);
		/** Everything that decides which rows there are. */
		FString MakeLayoutKey() const;
		void EditOverrides(const FText& Description, TFunctionRef<void(FMapForgeVariableOverrides&)> Edit);
		void SetOverridden(bool bOverridden, FGuid Id);
		void OnValueChanged(const FPropertyChangedEvent& Event, FGuid Id);
		/** Copies the current values into the rows, or rebuilds the rows if the variables changed. */
		void Update();
		void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event);
		FText GetSummary() const;

		TSharedPtr<IPropertyHandle> Handle;
		TWeakPtr<IPropertyUtilities> Utilities;
		TSharedPtr<FVariableBag> Display;
		FString LayoutKey;
		FDelegateHandle PropertyChangedHandle;
	};

	/**
	 * Adds a binding menu to every bindable setting in the node details of the graph editor: pick a variable, promote to a variable, show as a pin, unbind.
	 * The value of a bound setting is greyed out.
	 */
	class FSettingBindingExtension : public IDetailPropertyExtensionHandler
	{
	public:
		/** GetNode returns the only selected node, or null. */
		explicit FSettingBindingExtension(TFunction<UMapForgeNode*()> InGetNode) : GetNode(MoveTemp(InGetNode)) {}

		virtual bool IsPropertyExtendable(const UClass* ObjectClass, const IPropertyHandle& PropertyHandle) const override;
		virtual void ExtendWidgetRow(FDetailWidgetRow& Row, const IDetailLayoutBuilder& Builder, const UClass* ObjectClass, TSharedPtr<IPropertyHandle> PropertyHandle) override;

	private:
		/** Invalid if the row is not a setting that can be bound. */
		FMapForgeSettingPath FindPath(const UMapForgeNode& Node, const IPropertyHandle& PropertyHandle) const;

		TFunction<UMapForgeNode*()> GetNode;
	};

	/** The actions of the binding menu. Each is one undo step. */
	void BindSetting(UMapForgeNode& Node, const FMapForgeSettingPath& Path, const FGuid& Variable);
	void ShowSettingAsPin(UMapForgeNode& Node, const FMapForgeSettingPath& Path);
	void UnbindSetting(UMapForgeNode& Node, const FMapForgeSettingPath& Path);
	/** Adds a variable with the setting's type, value, limits and tooltip, and binds the setting to it. Returns its id. */
	FGuid PromoteToVariable(UMapForgeNode& Node, const FMapForgeSettingPath& Path);
}
