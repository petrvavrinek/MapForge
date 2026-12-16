#include "Variables/MapForgeVariableEditing.h"

#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailGroup.h"
#include "IDetailPropertyRow.h"
#include "IPropertyUtilities.h"
#include "MapForgeMapType.h"
#include "Modules/ModuleManager.h"
#include "Preview/MapForgePreviewActor.h"
#include "PropertyEditorModule.h"
#include "PropertyHandle.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "UObject/UObjectIterator.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "MapForgeVariableEditing"

namespace UE::MapForge::Editor
{
	namespace VariableEditingPrivate
	{
		const FName CategoryKey(TEXT("Category"));
		const FName ToolTipKey(TEXT("ToolTip"));
		const FName ClampMinKey(TEXT("ClampMin"));
		const FName ClampMaxKey(TEXT("ClampMax"));

		/** The property the setting is stored in. Null for variables of a subgraph. */
		const FProperty* FindSettingProperty(const UMapForgeNode& Node, const FMapForgeSettingPath& Path)
		{
			return Path.Property == UMapForgeNode::SubgraphOverridesName ? nullptr : GetSettingValue(Node, Path).Property;
		}

		void CollectTypes(const UStruct* Struct, TArray<FMapForgeValueType>& OutTypes)
		{
			for (TFieldIterator<FProperty> It(Struct); It; ++It)
			{
				if (!It->HasAnyPropertyFlags(CPF_Edit))
				{
					continue;
				}
				const FMapForgeValueType Type = FMapForgeValueType::FromProperty(*It);
				if (Type.Type != EPropertyBagPropertyType::None)
				{
					OutTypes.AddUnique(Type);
					continue;
				}
				const FArrayProperty* Array = CastField<FArrayProperty>(*It);
				if (const FStructProperty* Inner = CastField<FStructProperty>(Array ? Array->Inner : *It); Inner && Inner->Struct != Struct)
				{
					CollectTypes(Inner->Struct, OutTypes);
				}
			}
		}

		/** Links into a pin that is about to go would be left behind as broken links. */
		void RemovePinLinks(UMapForgeGraph& Graph, const UMapForgeNode& Node, const FMapForgeSettingPath& Path)
		{
			const FName Pin = Path.GetPinName();
			auto IsInto = [&](const FMapForgeGraphLink& Link) { return Link.ToNode == Node.GetNodeGuid() && Link.ToPin == Pin; };
			if (Graph.Links.ContainsByPredicate(IsInto))
			{
				Graph.Links.RemoveAll(IsInto);
			}
		}

		void EditBinding(UMapForgeNode& Node, const FMapForgeSettingPath& Path, const FText& Description, TFunctionRef<void()> Edit)
		{
			if (UMapForgeGraph* Graph = Node.GetTypedOuter<UMapForgeGraph>())
			{
				EditGraph(*Graph, Description, [&]
				{
					Graph->Modify();
					Node.Modify();
					RemovePinLinks(*Graph, Node, Path);
					Edit();
				});
			}
		}

		TSharedRef<SWidget> MakeBindingMenu(TWeakObjectPtr<UMapForgeNode> WeakNode, FMapForgeSettingPath Path)
		{
			FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
			UMapForgeNode* Node = WeakNode.Get();
			const UMapForgeGraph* Graph = Node ? Node->GetTypedOuter<UMapForgeGraph>() : nullptr;
			if (!Graph)
			{
				return Menu.MakeWidget();
			}
			const FMapForgeValueType Type = GetSettingType(*Node, Path);
			const FMapForgeBinding* Binding = Node->FindBinding(Path);
			const bool bIsPin = Binding && Binding->bShowAsPin;
			const FGuid Bound = Binding && !bIsPin ? Binding->Variable : FGuid();

			Menu.BeginSection(TEXT("Variables"), FText::Format(LOCTEXT("BindSection", "Bind to a Variable ({0})"), FText::FromString(Type.ToString())));
			int32 NumCompatible = 0;
			for (const FPropertyBagPropertyDesc& Variable : Graph->GetVariables())
			{
				const FMapForgeValueType VariableType = FMapForgeValueType::FromVariable(Variable);
				if (!Type.CanAssignFrom(VariableType))
				{
					continue;
				}
				++NumCompatible;
				const FGuid Id = Variable.ID;
				Menu.AddMenuEntry(FText::Format(LOCTEXT("VariableEntry", "{0}    {1}"), FText::FromName(Variable.Name), FText::FromString(Graph->GetVariableDefault(Id).ToString())),
					FText::FromString(Graph->GetVariableMetaData(Id, ToolTipKey)), FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([WeakNode, Path, Id]
					{
						if (UMapForgeNode* Target = WeakNode.Get())
						{
							BindSetting(*Target, Path, Id);
						}
					}), FCanExecuteAction(), FIsActionChecked::CreateLambda([Id, Bound] { return Id == Bound; })), NAME_None, EUserInterfaceActionType::RadioButton);
			}
			if (NumCompatible == 0)
			{
				Menu.AddWidget(SNew(STextBlock).Text(LOCTEXT("NoCompatible", "No variable of this type yet.")).ColorAndOpacity(FSlateColor::UseSubduedForeground())
					.Margin(FMargin(8.f, 2.f)), FText::GetEmpty(), /*bNoIndent*/ true);
			}
			Menu.EndSection();

			Menu.BeginSection(TEXT("Actions"));
			Menu.AddMenuEntry(LOCTEXT("Promote", "Promote to Variable"),
				LOCTEXT("PromoteTip", "Adds an exposed variable with this setting's type and value, and binds the setting to it."), FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([WeakNode, Path]
				{
					if (UMapForgeNode* Target = WeakNode.Get())
					{
						PromoteToVariable(*Target, Path);
					}
				})));
			Menu.AddMenuEntry(LOCTEXT("ShowAsPin", "Show as Pin"),
				LOCTEXT("ShowAsPinTip", "Adds a value pin to the node. Link a variable or math node to it. While it is not linked, the setting keeps its own value."), FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([WeakNode, Path, bIsPin]
				{
					if (UMapForgeNode* Target = WeakNode.Get())
					{
						bIsPin ? UnbindSetting(*Target, Path) : ShowSettingAsPin(*Target, Path);
					}
				}), FCanExecuteAction(), FIsActionChecked::CreateLambda([bIsPin] { return bIsPin; })), NAME_None, EUserInterfaceActionType::ToggleButton);
			if (Binding && !bIsPin)
			{
				Menu.AddMenuEntry(LOCTEXT("Unbind", "Unbind"), LOCTEXT("UnbindTip", "The setting uses its own value again."), FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([WeakNode, Path]
					{
						if (UMapForgeNode* Target = WeakNode.Get())
						{
							UnbindSetting(*Target, Path);
						}
					})));
			}
			Menu.EndSection();
			return Menu.MakeWidget();
		}

		/** The variable a setting is bound to. Null if it is not bound, or bound to a variable that is gone. */
		const FPropertyBagPropertyDesc* FindBoundVariable(const UMapForgeNode* Node, const FMapForgeSettingPath& Path)
		{
			const FMapForgeBinding* Binding = Node ? Node->FindBinding(Path) : nullptr;
			const UMapForgeGraph* Graph = Node ? Node->GetTypedOuter<UMapForgeGraph>() : nullptr;
			return Binding && !Binding->bShowAsPin && Graph ? Graph->FindVariable(Binding->Variable) : nullptr;
		}

		bool IsBoundToVariable(const UMapForgeNode* Node, const FMapForgeSettingPath& Path)
		{
			const FMapForgeBinding* Binding = Node ? Node->FindBinding(Path) : nullptr;
			return Binding && !Binding->bShowAsPin;
		}

		TSharedRef<SWidget> MakeBindingWidget(TWeakObjectPtr<UMapForgeNode> Node, const FMapForgeSettingPath& Path)
		{
			return SNew(SComboButton)
				.HasDownArrow(false)
				.ContentPadding(FMargin(2.f, 0.f))
				.ButtonStyle(FAppStyle::Get(), "SimpleButton")
				.ToolTipText(LOCTEXT("BindTip", "Bind this setting to a graph variable, or show it as a pin."))
				.OnGetMenuContent_Lambda([Node, Path] { return MakeBindingMenu(Node, Path); })
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SImage)
						.DesiredSizeOverride(FVector2D(14.0, 14.0))
						.Image(FAppStyle::GetBrush("Icons.Link"))
						.ColorAndOpacity_Lambda([Node, Path]() -> FSlateColor
						{
							if (const FPropertyBagPropertyDesc* Variable = FindBoundVariable(Node.Get(), Path))
							{
								return GetValueTypeColor(FMapForgeValueType::FromVariable(*Variable));
							}
							return Node.IsValid() && Node->FindBinding(Path) ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground();
						})
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(3.f, 0.f, 0.f, 0.f)
					[
						SNew(STextBlock)
						.Font(IDetailLayoutBuilder::GetDetailFont())
						.Visibility_Lambda([Node, Path] { return Node.IsValid() && Node->FindBinding(Path) ? EVisibility::Visible : EVisibility::Collapsed; })
						.Text_Lambda([Node, Path]
						{
							if (!IsBoundToVariable(Node.Get(), Path))
							{
								return LOCTEXT("PinLabel", "Pin");
							}
							const FPropertyBagPropertyDesc* Variable = FindBoundVariable(Node.Get(), Path);
							return Variable ? FText::FromName(Variable->Name) : LOCTEXT("MissingVariable", "(removed variable)");
						})
					]
				];
		}
	}

	// Shared

	FLinearColor GetValueTypeColor(const FMapForgeValueType& Type)
	{
		// The colours Blueprints use for the same types.
		switch (Type.Type)
		{
		case EPropertyBagPropertyType::Bool: return FLinearColor(0.30f, 0.0f, 0.0f);
		case EPropertyBagPropertyType::Int32: return FLinearColor(0.013575f, 0.770000f, 0.429609f);
		case EPropertyBagPropertyType::Double: return FLinearColor(0.357667f, 1.0f, 0.060000f);
		case EPropertyBagPropertyType::Name: return FLinearColor(0.607717f, 0.224984f, 1.0f);
		case EPropertyBagPropertyType::Enum: return FLinearColor(0.0f, 0.160000f, 0.131270f);
		case EPropertyBagPropertyType::Struct: return FLinearColor(0.0f, 0.100000f, 0.600000f);
		case EPropertyBagPropertyType::Object: return FLinearColor(0.0f, 0.4f, 0.910000f);
		case EPropertyBagPropertyType::SoftObject: return FLinearColor(0.3f, 1.0f, 1.0f);
		default: return FLinearColor(0.3f, 0.3f, 0.3f);
		}
	}

	void EditGraph(UMapForgeGraph& Graph, const FText& Description, TFunctionRef<void()> Edit)
	{
		const FScopedTransaction Transaction(Description);
		Edit();
		Graph.PostEditChange();
		Graph.MarkPackageDirty();
	}

	void BuildVariableTypeMenu(FMenuBuilder& Menu, TFunction<void(const FMapForgeValueType&)> OnPicked)
	{
		using namespace VariableEditingPrivate;
		auto AddEntry = [OnPicked](FMenuBuilder& Target, const FMapForgeValueType& Type)
		{
			Target.AddMenuEntry(FUIAction(FExecuteAction::CreateLambda([OnPicked, Type] { OnPicked(Type); })),
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 6.f, 0.f)
				[
					SNew(SImage).Image(FAppStyle::GetBrush("Kismet.AllClasses.VariableIcon")).ColorAndOpacity(GetValueTypeColor(Type))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(FText::FromString(Type.ToString()))
				]);
		};

		for (const FMapForgeValueType& Type : { FMapForgeValueType(EPropertyBagPropertyType::Bool), FMapForgeValueType(EPropertyBagPropertyType::Int32),
			FMapForgeValueType(EPropertyBagPropertyType::Double), FMapForgeValueType(EPropertyBagPropertyType::Name),
			FMapForgeValueType(EPropertyBagPropertyType::Struct, TBaseStructure<FVector2D>::Get()),
			FMapForgeValueType(EPropertyBagPropertyType::Struct, FGameplayTag::StaticStruct()),
			FMapForgeValueType(EPropertyBagPropertyType::Struct, FGameplayTagContainer::StaticStruct()) })
		{
			AddEntry(Menu, Type);
		}

		// Enums and assets: only those some node setting could be bound to.
		TArray<FMapForgeValueType> Types;
		for (TObjectIterator<UClass> It; It; ++It)
		{
			if (UMapForgeNode::IsPaletteClass(*It))
			{
				CollectTypes(*It, Types);
			}
		}
		Types.Sort([](const FMapForgeValueType& A, const FMapForgeValueType& B) { return A.ToString() < B.ToString(); });
		auto AddSubMenu = [&](const FText& Label, TFunctionRef<bool(const FMapForgeValueType&)> Filter)
		{
			const TArray<FMapForgeValueType> Entries = Types.FilterByPredicate(Filter);
			if (!Entries.IsEmpty())
			{
				Menu.AddSubMenu(Label, FText::GetEmpty(), FNewMenuDelegate::CreateLambda([Entries, AddEntry](FMenuBuilder& SubMenu)
				{
					for (const FMapForgeValueType& Type : Entries)
					{
						AddEntry(SubMenu, Type);
					}
				}));
			}
		};
		AddSubMenu(LOCTEXT("Enums", "Enum"), [](const FMapForgeValueType& T) { return T.Type == EPropertyBagPropertyType::Enum; });
		AddSubMenu(LOCTEXT("Assets", "Asset"), [](const FMapForgeValueType& T) { return T.Type == EPropertyBagPropertyType::Object || T.Type == EPropertyBagPropertyType::SoftObject; });
	}

	void FVariableBag::GetInstances(TArray<TSharedPtr<FStructOnScope>>& OutInstances, const UStruct* ExpectedBaseStructure) const
	{
		const UPropertyBag* Struct = Values.GetPropertyBagStruct();
		if (Struct && (!ExpectedBaseStructure || ExpectedBaseStructure == Struct))
		{
			OutInstances.Add(MakeShared<FStructOnScope>(Struct, const_cast<uint8*>(Values.GetValue().GetMemory())));
		}
	}

	// Bindings

	void BindSetting(UMapForgeNode& Node, const FMapForgeSettingPath& Path, const FGuid& Variable)
	{
		VariableEditingPrivate::EditBinding(Node, Path, LOCTEXT("BindTransaction", "Bind Setting to Variable"), [&] { Node.BindToVariable(Path, Variable); });
	}

	void ShowSettingAsPin(UMapForgeNode& Node, const FMapForgeSettingPath& Path)
	{
		VariableEditingPrivate::EditBinding(Node, Path, LOCTEXT("ShowPinTransaction", "Show Setting as Pin"), [&] { Node.ShowAsPin(Path); });
	}

	void UnbindSetting(UMapForgeNode& Node, const FMapForgeSettingPath& Path)
	{
		VariableEditingPrivate::EditBinding(Node, Path, LOCTEXT("UnbindTransaction", "Unbind Setting"), [&] { Node.Unbind(Path); });
	}

	FGuid PromoteToVariable(UMapForgeNode& Node, const FMapForgeSettingPath& Path)
	{
		using namespace VariableEditingPrivate;
		FGuid Id;
		UMapForgeGraph* Graph = Node.GetTypedOuter<UMapForgeGraph>();
		const FMapForgeValueType Type = GetSettingType(Node, Path);
		if (!Graph || !Type.IsSupported())
		{
			return Id;
		}

		// "Slots (Side) Count" becomes SlotsSideCount.
		FString Name;
		for (const TCHAR C : DescribeSetting(Node, Path))
		{
			if (FChar::IsAlnum(C) || C == TEXT('_'))
			{
				Name.AppendChar(C);
			}
		}
		EditBinding(Node, Path, LOCTEXT("PromoteTransaction", "Promote Setting to Variable"), [&]
		{
			Id = Graph->AddVariable(FName(*Name), Type);
			FMapForgeValueRef Value = GetSettingValue(Node, Path);
			const UMapForgeGraph* Inner = Node.GetSubgraph();
			if (!Value.Property && Inner)
			{
				Value = Inner->GetVariableDefault(Path.Element);
			}
			Graph->SetVariableDefault(Id, Value);
			if (const FProperty* Property = FindSettingProperty(Node, Path))
			{
				Graph->SetVariableMetaData(Id, ToolTipKey, Property->GetToolTipText().ToString());
				for (const FName Key : { ClampMinKey, ClampMaxKey })
				{
					Graph->SetVariableMetaData(Id, Key, Property->GetMetaData(Key));
				}
			}
			Node.BindToVariable(Path, Id);
		});
		return Id;
	}

	FMapForgeSettingPath FSettingBindingExtension::FindPath(const UMapForgeNode& Node, const IPropertyHandle& PropertyHandle) const
	{
		const FProperty* Property = PropertyHandle.GetProperty();
		if (!Property || !Node.GetTypedOuter<UMapForgeGraph>())
		{
			return FMapForgeSettingPath();
		}

		FMapForgeSettingPath Path;
		if (const UPropertyBag* Bag = Cast<UPropertyBag>(Property->GetOwnerStruct()))
		{
			// A row of the Subgraph node's variable overrides.
			const FPropertyBagPropertyDesc* Variable = Bag->FindPropertyDescByProperty(Property);
			if (!Variable || !Node.GetSubgraph())
			{
				return FMapForgeSettingPath();
			}
			Path = FMapForgeSettingPath(UMapForgeNode::SubgraphOverridesName, Variable->ID);
		}
		else if (Property->GetOwnerClass())
		{
			Path = FMapForgeSettingPath(Property->GetFName());
		}
		else
		{
			const TSharedPtr<IPropertyHandle> Parent = PropertyHandle.GetParentHandle();
			const FStructProperty* ParentProperty = Parent ? CastField<FStructProperty>(Parent->GetProperty()) : nullptr;
			if (!ParentProperty)
			{
				return FMapForgeSettingPath(); // An element of a plain array.
			}
			// The array first: GetOwnerClass also finds the class around an array's inner property.
			if (const FArrayProperty* Array = ParentProperty->GetOwner<FArrayProperty>())
			{
				FGuid Element;
				void* Data = nullptr;
				const FStructProperty* IdProperty = CastField<FStructProperty>(ParentProperty->Struct->FindPropertyByName(ElementIdName));
				if (IdProperty && Parent->GetValueData(Data) == FPropertyAccess::Success && Data)
				{
					Element = *IdProperty->ContainerPtrToValuePtr<FGuid>(Data);
				}
				if (!Element.IsValid())
				{
					return FMapForgeSettingPath();
				}
				Path = FMapForgeSettingPath(Array->GetFName(), Element, Property->GetFName());
			}
			else if (ParentProperty->GetOwnerClass())
			{
				Path = FMapForgeSettingPath(ParentProperty->GetFName(), FGuid(), Property->GetFName());
			}
		}
		return GetSettingType(Node, Path).Type != EPropertyBagPropertyType::None ? Path : FMapForgeSettingPath();
	}

	bool FSettingBindingExtension::IsPropertyExtendable(const UClass* ObjectClass, const IPropertyHandle& PropertyHandle) const
	{
		const UMapForgeNode* Node = GetNode();
		return Node && FindPath(*Node, PropertyHandle).IsValid();
	}

	void FSettingBindingExtension::ExtendWidgetRow(FDetailWidgetRow& Row, const IDetailLayoutBuilder& Builder, const UClass* ObjectClass, TSharedPtr<IPropertyHandle> PropertyHandle)
	{
		using namespace VariableEditingPrivate;
		UMapForgeNode* Node = GetNode();
		if (!Node || !PropertyHandle)
		{
			return;
		}
		const FMapForgeSettingPath Path = FindPath(*Node, *PropertyHandle);
		const TWeakObjectPtr<UMapForgeNode> WeakNode = Node;
		Row.IsValueEnabled(TAttribute<bool>::CreateLambda([WeakNode, Path] { return !IsBoundToVariable(WeakNode.Get(), Path); }));
		Row.ExtensionContent()[MakeBindingWidget(WeakNode, Path)];
	}

	// Overrides

	void FVariableOverridesCustomization::Register()
	{
		FPropertyEditorModule& PropertyEditor = FModuleManager::LoadModuleChecked<FPropertyEditorModule>("PropertyEditor");
		PropertyEditor.RegisterCustomPropertyTypeLayout(FMapForgeVariableOverrides::StaticStruct()->GetFName(),
			FOnGetPropertyTypeCustomizationInstance::CreateLambda([] { return MakeShared<FVariableOverridesCustomization>(); }));
	}

	void FVariableOverridesCustomization::Unregister()
	{
		if (FPropertyEditorModule* PropertyEditor = FModuleManager::GetModulePtr<FPropertyEditorModule>("PropertyEditor"); PropertyEditor && UObjectInitialized())
		{
			PropertyEditor->UnregisterCustomPropertyTypeLayout(FMapForgeVariableOverrides::StaticStruct()->GetFName());
		}
	}

	FVariableOverridesCustomization::~FVariableOverridesCustomization()
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PropertyChangedHandle);
	}

	FVariableOverridesCustomization::FSource FVariableOverridesCustomization::FindSource() const
	{
		FSource Source;
		if (!Handle || !Handle->IsValidHandle())
		{
			return Source;
		}
		// A world node or side-area choice: the struct that also holds the Map Type.
		const TSharedPtr<IPropertyHandle> Parent = Handle->GetParentHandle();
		if (Parent && CastField<FStructProperty>(Parent->GetProperty()))
		{
			const TSharedPtr<IPropertyHandle> MapTypeHandle = Parent->GetChildHandle(TEXT("MapType"));
			UObject* MapType = nullptr;
			if (MapTypeHandle && MapTypeHandle->GetValue(MapType) == FPropertyAccess::Success)
			{
				Source.MapType = Cast<UMapForgeMapType>(MapType);
				Source.Graph = Source.MapType ? Source.MapType->Graph.Get() : nullptr;
			}
			return Source;
		}

		TArray<UObject*> Objects;
		Handle->GetOuterObjects(Objects);
		if (Objects.Num() != 1)
		{
			return Source;
		}
		if (const UMapForgeMapType* MapType = Cast<UMapForgeMapType>(Objects[0]))
		{
			Source.Graph = MapType->Graph;
		}
		else if (const UMapForgeNode* Node = Cast<UMapForgeNode>(Objects[0]))
		{
			Source.Graph = Node->GetSubgraph();
		}
		else if (const AMapForgePreviewActor* Preview = Cast<AMapForgePreviewActor>(Objects[0]))
		{
			Source.Graph = Preview->GetPreviewGraph();
			Source.MapType = Preview->MapType && Preview->MapType->Graph == Source.Graph ? Preview->MapType.Get() : nullptr;
		}
		return Source;
	}

	FMapForgeVariableOverrides* FVariableOverridesCustomization::GetOverrides() const
	{
		void* Data = nullptr;
		return Handle && Handle->IsValidHandle() && Handle->GetNumPerObjectValues() == 1 && Handle->GetValueData(Data) == FPropertyAccess::Success
			? static_cast<FMapForgeVariableOverrides*>(Data) : nullptr;
	}

	FMapForgeValueRef FVariableOverridesCustomization::GetInheritedValue(const FSource& Source, const FGuid& Id)
	{
		const FMapForgeValueRef FromMapType = Source.MapType ? Source.MapType->VariableOverrides.Find(Id) : FMapForgeValueRef();
		return FromMapType.Property ? FromMapType : Source.Graph->GetVariableDefault(Id);
	}

	FString FVariableOverridesCustomization::MakeLayoutKey() const
	{
		const FSource Source = FindSource();
		const FMapForgeVariableOverrides* Overrides = GetOverrides();
		FString Key = FString::Printf(TEXT("%s %d"), *GetPathNameSafe(Source.Graph), Overrides != nullptr);
		if (Source.Graph)
		{
			for (const FPropertyBagPropertyDesc& Variable : Source.Graph->GetVariables())
			{
				if (Source.Graph->IsVariableExposed(Variable.ID))
				{
					Key += FString::Printf(TEXT("\n%s %s %s"), *Variable.ID.ToString(), *Variable.Name.ToString(), *FMapForgeValueType::FromVariable(Variable).ToString());
					for (const FPropertyBagPropertyDescMetaData& Entry : Variable.MetaData)
					{
						Key += TEXT(" ") + Entry.Key.ToString() + TEXT("=") + Entry.Value;
					}
				}
			}
		}
		if (Overrides)
		{
			for (const FPropertyBagPropertyDesc& Entry : Overrides->GetEntries())
			{
				if (!Source.Graph || !Source.Graph->FindVariable(Entry.ID) || !Source.Graph->IsVariableExposed(Entry.ID))
				{
					Key += TEXT("\nunused ") + Entry.ID.ToString();
				}
			}
		}
		return Key;
	}

	void FVariableOverridesCustomization::EditOverrides(const FText& Description, TFunctionRef<void(FMapForgeVariableOverrides&)> Edit)
	{
		if (!GetOverrides())
		{
			return;
		}
		const FScopedTransaction Transaction(Description);
		Handle->NotifyPreChange();
		if (FMapForgeVariableOverrides* Overrides = GetOverrides())
		{
			Edit(*Overrides);
		}
		Handle->NotifyPostChange(EPropertyChangeType::ValueSet);
		Handle->NotifyFinishedChangingProperties();
	}

	void FVariableOverridesCustomization::SetOverridden(bool bOverridden, FGuid Id)
	{
		const FSource Source = FindSource();
		const FPropertyBagPropertyDesc* Variable = Source.Graph ? Source.Graph->FindVariable(Id) : nullptr;
		EditOverrides(bOverridden ? LOCTEXT("AddOverride", "Override Variable") : LOCTEXT("RemoveOverride", "Remove Variable Override"),
			[&](FMapForgeVariableOverrides& Overrides)
			{
				if (!bOverridden || !Variable)
				{
					Overrides.Remove(Id);
				}
				else if (!Overrides.Contains(Id))
				{
					// A new override starts from the value it replaces.
					Overrides.Set(*Variable, GetInheritedValue(Source, Id));
				}
			});
		Update();
	}

	void FVariableOverridesCustomization::OnValueChanged(const FPropertyChangedEvent& Event, FGuid Id)
	{
		// Slider drags send interactive changes: write once the value is committed.
		if (Event.ChangeType == EPropertyChangeType::Interactive || !Display)
		{
			return;
		}
		const FSource Source = FindSource();
		const FPropertyBagPropertyDesc* Variable = Source.Graph ? Source.Graph->FindVariable(Id) : nullptr;
		const FMapForgeVariableOverrides* Overrides = GetOverrides();
		const FMapForgeValueRef Value = GetBagValue(Display->Values, Id);
		const FMapForgeValueRef Old = Overrides ? Overrides->Find(Id) : FMapForgeValueRef();
		if (!Variable || !Value.Property || (Old.Property && !Value.DiffersFrom(Old.Property, Old.Memory)))
		{
			return;
		}
		// Keeps the rows' memory alive if writing the override rebuilds them.
		const TSharedPtr<FVariableBag> KeepAlive = Display;
		const TSharedRef<IPropertyTypeCustomization> KeepThis = AsShared();
		EditOverrides(LOCTEXT("SetOverride", "Set Variable Override"), [&](FMapForgeVariableOverrides& Target) { Target.Set(*Variable, Value); });
	}

	void FVariableOverridesCustomization::Update()
	{
		if (!Display || !Handle || !Handle->IsValidHandle())
		{
			return;
		}
		if (MakeLayoutKey() != LayoutKey)
		{
			if (const TSharedPtr<IPropertyUtilities> Pinned = Utilities.Pin())
			{
				Pinned->RequestForceRefresh();
			}
			return;
		}
		const FSource Source = FindSource();
		const FMapForgeVariableOverrides* Overrides = GetOverrides();
		if (!Source.Graph || !Overrides)
		{
			return;
		}
		for (const FPropertyBagPropertyDesc& Variable : Source.Graph->GetVariables())
		{
			const FMapForgeValueRef Own = Overrides->Find(Variable.ID);
			SetBagValue(Display->Values, Variable.ID, Own.Property ? Own : GetInheritedValue(Source, Variable.ID));
		}
	}

	void FVariableOverridesCustomization::OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& Event)
	{
		if (Event.ChangeType == EPropertyChangeType::Interactive || !Object || !Handle || !Handle->IsValidHandle())
		{
			return;
		}
		const FSource Source = FindSource();
		TArray<UObject*> Owners;
		Handle->GetOuterObjects(Owners);
		if (Object == Source.Graph || Object == Source.MapType || Owners.Contains(Object))
		{
			Update();
		}
	}

	FText FVariableOverridesCustomization::GetSummary() const
	{
		const FMapForgeVariableOverrides* Overrides = GetOverrides();
		const FSource Source = FindSource();
		if (!Overrides)
		{
			return LOCTEXT("MultipleOwners", "Select one object to edit its variables");
		}
		if (!Source.Graph)
		{
			return LOCTEXT("NoGraph", "No generation graph set");
		}
		int32 NumExposed = 0;
		int32 NumOverridden = 0;
		for (const FPropertyBagPropertyDesc& Variable : Source.Graph->GetVariables())
		{
			if (Source.Graph->IsVariableExposed(Variable.ID))
			{
				++NumExposed;
				NumOverridden += Overrides->Contains(Variable.ID);
			}
		}
		return NumExposed == 0 ? LOCTEXT("NoExposed", "The graph exposes no variables")
			: FText::Format(LOCTEXT("Summary", "{0} of {1} overridden"), NumOverridden, NumExposed);
	}

	void FVariableOverridesCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InHandle, FDetailWidgetRow& Row, IPropertyTypeCustomizationUtils& Utils)
	{
		Handle = InHandle;
		Utilities = Utils.GetPropertyUtilities();
		Row.NameContent()[InHandle->CreatePropertyNameWidget()]
			.ValueContent().MinDesiredWidth(200.f)
			[
				SNew(STextBlock)
				.Font(IDetailLayoutBuilder::GetDetailFont())
				.ColorAndOpacity(FSlateColor::UseSubduedForeground())
				.Text(this, &FVariableOverridesCustomization::GetSummary)
			];
		Row.ShouldAutoExpand(true);
		PropertyChangedHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &FVariableOverridesCustomization::OnObjectPropertyChanged);
	}

	void FVariableOverridesCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InHandle, IDetailChildrenBuilder& Children, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace VariableEditingPrivate;
		Display = MakeShared<FVariableBag>();
		LayoutKey = MakeLayoutKey();
		const FSource Source = FindSource();
		const FMapForgeVariableOverrides* Overrides = GetOverrides();
		if (!Overrides)
		{
			return;
		}

		if (Source.Graph)
		{
			Display->Values = Source.Graph->GetVariableBag();
			Update();
			TMap<FString, IDetailGroup*> Groups;
			for (const FPropertyBagPropertyDesc& Variable : Source.Graph->GetVariables())
			{
				const FGuid Id = Variable.ID;
				if (!Source.Graph->IsVariableExposed(Id) || !Variable.CachedProperty)
				{
					continue;
				}
				const FName PropertyName = Variable.CachedProperty->GetFName();
				const FString Category = Source.Graph->GetVariableMetaData(Id, CategoryKey);
				const FAddPropertyParams Params = FAddPropertyParams().UniqueId(FName(*Id.ToString())).ForceShowProperty();
				IDetailPropertyRow* Row = nullptr;
				if (Category.IsEmpty())
				{
					Row = Children.AddExternalStructureProperty(StaticCastSharedPtr<IStructureDataProvider>(Display), PropertyName, Params);
				}
				else
				{
					IDetailGroup*& Group = Groups.FindOrAdd(Category);
					if (!Group)
					{
						Group = &Children.AddGroup(FName(*Category), FText::FromString(Category), /*bStartExpanded*/ true);
					}
					Row = &Group->AddExternalStructureProperty(StaticCastSharedPtr<IStructureDataProvider>(Display), PropertyName, EPropertyLocation::Default, Params);
				}
				if (!Row)
				{
					continue;
				}

				const TWeakPtr<FVariableOverridesCustomization> WeakThis = StaticCastSharedRef<FVariableOverridesCustomization>(AsShared());
				auto IsOverridden = [WeakThis, Id]
				{
					const TSharedPtr<FVariableOverridesCustomization> This = WeakThis.Pin();
					const FMapForgeVariableOverrides* Current = This ? This->GetOverrides() : nullptr;
					return Current && Current->Contains(Id);
				};
				Row->DisplayName(FText::FromString(FName::NameToDisplayString(Variable.Name.ToString(), Variable.ValueType == EPropertyBagPropertyType::Bool)));
				Row->EditCondition(TAttribute<bool>::CreateLambda(IsOverridden), FOnBooleanValueChanged::CreateSP(this, &FVariableOverridesCustomization::SetOverridden, Id));
				Row->OverrideResetToDefault(FResetToDefaultOverride::Create(TAttribute<bool>::CreateLambda(IsOverridden),
					FSimpleDelegate::CreateSP(this, &FVariableOverridesCustomization::SetOverridden, false, Id)));
				if (const TSharedPtr<IPropertyHandle> ValueHandle = Row->GetPropertyHandle())
				{
					const auto OnChanged = TDelegate<void(const FPropertyChangedEvent&)>::CreateSP(this, &FVariableOverridesCustomization::OnValueChanged, Id);
					ValueHandle->SetOnPropertyValueChangedWithData(OnChanged);
					ValueHandle->SetOnChildPropertyValueChangedWithData(OnChanged);
				}
			}
		}

		// Values of variables that were removed or made private since. They do nothing.
		for (const FPropertyBagPropertyDesc& Entry : Overrides->GetEntries())
		{
			const bool bExists = Source.Graph && Source.Graph->FindVariable(Entry.ID);
			if (bExists && Source.Graph->IsVariableExposed(Entry.ID))
			{
				continue;
			}
			const FText Name = FText::FromString(FMapForgeVariableOverrides::GetEntryName(Entry));
			Children.AddCustomRow(Name)
				.NameContent()
				[
					SNew(STextBlock).Text(Name).Font(IDetailLayoutBuilder::GetDetailFont()).ColorAndOpacity(FSlateColor::UseSubduedForeground())
				]
				.ValueContent().MinDesiredWidth(200.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Font(IDetailLayoutBuilder::GetDetailFont()).ColorAndOpacity(FSlateColor::UseSubduedForeground())
						.Text(bExists ? LOCTEXT("NotExposedOverride", "Unused: no longer exposed") : LOCTEXT("MissingOverride", "Unused: the graph has no such variable"))
					]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
					[
						SNew(SButton).Text(LOCTEXT("RemoveUnused", "Remove")).OnClicked_Lambda([this, Id = Entry.ID]
						{
							SetOverridden(false, Id);
							return FReply::Handled();
						})
					]
				];
		}
	}
}

#undef LOCTEXT_NAMESPACE
