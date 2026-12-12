#include "World/MapForgeWorldDetails.h"

#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Graph/MapForgeNode.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "MapForgeMapType.h"
#include "PropertyHandle.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "World/MapForgeWorldAsset.h"
#include "World/MapForgeWorldSelection.h"

#define LOCTEXT_NAMESPACE "MapForgeWorldDetails"

namespace UE::MapForge::Editor
{
	namespace WorldDetailsPrivate
	{
		struct FNameOption
		{
			FName Name;
			/** Shown after the name in the dropdown. */
			FString Note;
		};
		using FGetNameOptions = TFunction<void(TArray<FNameOption>&)>;
		using FOnNamePicked = TFunction<void(FName)>;

		FName GetName(const TSharedPtr<IPropertyHandle>& Handle)
		{
			FName Value;
			return Handle && Handle->GetValue(Value) == FPropertyAccess::Success ? Value : FName();
		}

		/**
		 * The property's text box plus a dropdown of Options.
		 * A warning icon shows when the value is set but is none of the options (and there are options to compare with).
		 */
		TSharedRef<SWidget> MakeNameField(const TSharedRef<IPropertyHandle>& Handle, FGetNameOptions GetOptions, const FText& EmptyText,
			const FText& MismatchText, FOnNamePicked OnPicked = nullptr)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					Handle->CreatePropertyValueWidget(/*bDisplayDefaultPropertyButtons*/ false)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.f, 0.f, 0.f, 0.f)
				[
					SNew(SImage)
					.Image(FAppStyle::GetBrush("Icons.Warning"))
					.ColorAndOpacity(FStyleColors::Warning)
					.ToolTipText(MismatchText)
					.Visibility_Lambda([Handle, GetOptions]
					{
						const FName Value = GetName(Handle);
						if (Value.IsNone())
						{
							return EVisibility::Collapsed;
						}
						TArray<FNameOption> Options;
						GetOptions(Options);
						const bool bKnown = Options.IsEmpty() || Options.ContainsByPredicate([Value](const FNameOption& O) { return O.Name == Value; });
						return bKnown ? EVisibility::Collapsed : EVisibility::Visible;
					})
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.f, 0.f, 0.f, 0.f)
				[
					SNew(SComboButton)
					.HasDownArrow(true)
					.ContentPadding(FMargin(2.f, 0.f))
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("PickTip", "Pick one of the values that exist."))
					.OnGetMenuContent_Lambda([Handle, GetOptions, EmptyText, OnPicked]
					{
						FMenuBuilder Menu(/*bShouldCloseWindowAfterMenuSelection*/ true, nullptr);
						TArray<FNameOption> Options;
						GetOptions(Options);
						if (Options.IsEmpty())
						{
							Menu.AddWidget(SNew(STextBlock).Text(EmptyText).ColorAndOpacity(FSlateColor::UseSubduedForeground()).Margin(FMargin(8.f, 2.f)),
								FText::GetEmpty(), /*bNoIndent*/ true);
						}
						for (const FNameOption& Option : Options)
						{
							const FName Name = Option.Name;
							const FText Label = Option.Note.IsEmpty() ? FText::FromName(Name)
								: FText::Format(LOCTEXT("OptionWithNote", "{0}    {1}"), FText::FromName(Name), FText::FromString(Option.Note));
							Menu.AddMenuEntry(Label, FText::GetEmpty(), FSlateIcon(), FUIAction(
								FExecuteAction::CreateLambda([Handle, Name, OnPicked]
								{
									Handle->SetValue(Name);
									if (OnPicked)
									{
										OnPicked(Name);
									}
								}),
								FCanExecuteAction(),
								FIsActionChecked::CreateLambda([Handle, Name] { return GetName(Handle) == Name; })),
								NAME_None, EUserInterfaceActionType::RadioButton);
						}
						return Menu.MakeWidget();
					})
				];
		}

		UMapForgeWorldSelection* GetSelection(const TSharedRef<IPropertyHandle>& Handle)
		{
			TArray<UObject*> Outers;
			Handle->GetOuterObjects(Outers);
			return Outers.Num() == 1 ? Cast<UMapForgeWorldSelection>(Outers[0]) : nullptr;
		}

		/** Map Type of the struct holding the array this element is in (a world node or a side-area choice). */
		UMapForgeMapType* GetOwnerMapType(const TSharedRef<IPropertyHandle>& Element)
		{
			TSharedPtr<IPropertyHandle> Owner = Element->GetParentHandle();
			Owner = Owner ? Owner->GetParentHandle() : nullptr;
			const TSharedPtr<IPropertyHandle> MapTypeHandle = Owner ? Owner->GetChildHandle(TEXT("MapType")) : nullptr;
			UObject* Object = nullptr;
			return MapTypeHandle && MapTypeHandle->GetValue(Object) == FPropertyAccess::Success ? Cast<UMapForgeMapType>(Object) : nullptr;
		}

		void AddParameterOptions(const UMapForgeMapType* MapType, TArray<FNameOption>& Out)
		{
			if (!MapType)
			{
				return;
			}
			for (const FMapForgeParameter& P : MapType->GetEffectiveParameters())
			{
				Out.Add({ P.Name, FString::Printf(TEXT("default %g"), P.Value) });
			}
		}

		FString DescribeSlot(const FMapForgePortalSlotInfo& Slot)
		{
			FString Note = Slot.Placement;
			if (!Slot.CountParameter.IsNone())
			{
				Note += FString::Printf(TEXT("%scount from %s"), Note.IsEmpty() ? TEXT("") : TEXT(", "), *Slot.CountParameter.ToString());
			}
			return Note;
		}
	}

	// -----------------------------------------------------------------------------------------------------------------

	void FWorldSelectionDetails::CustomizeDetails(IDetailLayoutBuilder& Builder)
	{
		using namespace WorldDetailsPrivate;

		// Position is set by dragging in the network view.
		Builder.HideProperty(Builder.GetProperty(TEXT("Node.EditorPosition")));

		const TSharedRef<IPropertyHandle> LinkHandle = Builder.GetProperty(GET_MEMBER_NAME_CHECKED(UMapForgeWorldSelection, Link));
		Builder.HideProperty(LinkHandle);

		TArray<TWeakObjectPtr<UObject>> Objects;
		Builder.GetObjectsBeingCustomized(Objects);
		const TWeakObjectPtr<UMapForgeWorldSelection> Selection = Objects.Num() == 1 ? Cast<UMapForgeWorldSelection>(Objects[0].Get()) : nullptr;
		if (!Selection.IsValid() || Selection->Kind != EMapForgeWorldSelectionKind::Link)
		{
			return;
		}

		IDetailCategoryBuilder& Category = Builder.EditCategory(TEXT("Link"));
		const TWeakObjectPtr<UMapForgeWorldAsset> WeakAsset = Asset;
		const FGetNameOptions NodeOptions = [WeakAsset](TArray<FNameOption>& Out)
		{
			if (const UMapForgeWorldAsset* World = WeakAsset.Get())
			{
				for (const FMapForgeWorldNode& Node : World->Nodes)
				{
					Out.Add({ Node.Id, GetNameSafe(Node.MapType) });
				}
			}
		};
		// Portal keys of the node the matching end names, except side-area slots (rolled, not linkable by hand).
		auto PortalOptions = [WeakAsset, Selection](TSharedPtr<IPropertyHandle> NodeHandle)
		{
			return FGetNameOptions([WeakAsset, Selection, NodeHandle](TArray<FNameOption>& Out)
			{
				const UMapForgeWorldAsset* World = WeakAsset.Get();
				const FName NodeId = GetName(NodeHandle);
				if (!World || NodeId.IsNone())
				{
					return;
				}
				TArray<FName> Keys;
				World->GetNodePortalKeys(NodeId, Keys);
				const FMapForgeSideAreaRules* Rules = World->FindSideAreaRules(NodeId);
				const int32 Self = Selection.IsValid() ? Selection->LinkIndex : INDEX_NONE;
				for (const FName Key : Keys)
				{
					if (Rules && Rules->Rules.ContainsByPredicate([Key](const FMapForgeSideAreaRule& R) { return R.PortalSlot == Key; }))
					{
						continue;
					}
					FString Note;
					for (int32 I = 0; I < World->Links.Num(); ++I)
					{
						const FMapForgeWorldLink& L = World->Links[I];
						if (I == Self)
						{
							continue;
						}
						if (L.FromNode == NodeId && L.FromPortal == Key) { Note = FString::Printf(TEXT("linked to %s.%s"), *L.ToNode.ToString(), *L.ToPortal.ToString()); }
						else if (L.ToNode == NodeId && L.ToPortal == Key) { Note = FString::Printf(TEXT("linked to %s.%s"), *L.FromNode.ToString(), *L.FromPortal.ToString()); }
					}
					Out.Add({ Key, Note });
				}
			});
		};

		const TSharedPtr<IPropertyHandle> FromNode = LinkHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMapForgeWorldLink, FromNode));
		const TSharedPtr<IPropertyHandle> ToNode = LinkHandle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMapForgeWorldLink, ToNode));
		uint32 NumChildren = 0;
		LinkHandle->GetNumChildren(NumChildren);
		for (uint32 I = 0; I < NumChildren; ++I)
		{
			const TSharedRef<IPropertyHandle> Child = LinkHandle->GetChildHandle(I).ToSharedRef();
			const FName Name = Child->GetProperty() ? Child->GetProperty()->GetFName() : NAME_None;
			IDetailPropertyRow& Row = Category.AddProperty(Child);
			TSharedPtr<SWidget> Field;
			if (Name == GET_MEMBER_NAME_CHECKED(FMapForgeWorldLink, FromNode) || Name == GET_MEMBER_NAME_CHECKED(FMapForgeWorldLink, ToNode))
			{
				Field = MakeNameField(Child, NodeOptions, LOCTEXT("NoMaps", "The network has no maps."),
					LOCTEXT("UnknownMap", "No map of the network has this id."));
			}
			else if (Name == GET_MEMBER_NAME_CHECKED(FMapForgeWorldLink, FromPortal) || Name == GET_MEMBER_NAME_CHECKED(FMapForgeWorldLink, ToPortal))
			{
				const bool bFrom = Name == GET_MEMBER_NAME_CHECKED(FMapForgeWorldLink, FromPortal);
				Field = MakeNameField(Child, PortalOptions(bFrom ? FromNode : ToNode), LOCTEXT("NoPortals", "That map's Map Type places no portals."),
					LOCTEXT("UnknownPortal", "That map's Map Type does not place a portal with this key."));
			}
			if (Field)
			{
				Row.CustomWidget()
					.NameContent()[Child->CreatePropertyNameWidget()]
					.ValueContent().MinDesiredWidth(220.f)[Field.ToSharedRef()];
			}
		}
	}

	// -----------------------------------------------------------------------------------------------------------------

	void FSideAreaRuleCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> Handle, FDetailWidgetRow& Row, IPropertyTypeCustomizationUtils& Utils)
	{
		Row.NameContent()
		[
			SNew(STextBlock)
			.Font(IDetailLayoutBuilder::GetDetailFont())
			.Text_Lambda([Handle]
			{
				void* Data = nullptr;
				if (Handle->GetValueData(Data) != FPropertyAccess::Success || !Data)
				{
					return LOCTEXT("MultipleRules", "Side-area rule");
				}
				const FMapForgeSideAreaRule& Rule = *static_cast<const FMapForgeSideAreaRule*>(Data);
				TArray<FString> Names;
				for (const FMapForgeSideAreaChoice& Choice : Rule.Pool)
				{
					Names.Add(Choice.Name.IsNone() ? GetNameSafe(Choice.MapType) : Choice.Name.ToString());
				}
				return FText::FromString(FString::Printf(TEXT("%s:  %d-%d of %s"), *Rule.PortalSlot.ToString(), Rule.MinCount, Rule.MaxCount,
					Names.IsEmpty() ? TEXT("(empty pool)") : *FString::Join(Names, TEXT(", "))));
			})
		]
		.ValueContent()
		[
			SNullWidget::NullWidget
		];
	}

	void FSideAreaRuleCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> Handle, IDetailChildrenBuilder& Children, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace WorldDetailsPrivate;
		const TWeakObjectPtr<UMapForgeWorldSelection> Selection = GetSelection(Handle);
		auto GetSlots = [Selection](TArray<FMapForgePortalSlotInfo>& Out)
		{
			if (Selection.IsValid() && Selection->Node.MapType)
			{
				Selection->Node.MapType->GetPortalSlots(Out);
			}
		};
		const TSharedPtr<IPropertyHandle> CountHandle = Handle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMapForgeSideAreaRule, CountParameter));

		uint32 NumChildren = 0;
		Handle->GetNumChildren(NumChildren);
		for (uint32 I = 0; I < NumChildren; ++I)
		{
			const TSharedRef<IPropertyHandle> Child = Handle->GetChildHandle(I).ToSharedRef();
			const FName Name = Child->GetProperty() ? Child->GetProperty()->GetFName() : NAME_None;
			IDetailPropertyRow& Row = Children.AddProperty(Child);
			TSharedPtr<SWidget> Field;
			if (Name == GET_MEMBER_NAME_CHECKED(FMapForgeSideAreaRule, PortalSlot))
			{
				Field = MakeNameField(Child,
					[GetSlots](TArray<FNameOption>& Out)
					{
						TArray<FMapForgePortalSlotInfo> Slots;
						GetSlots(Slots);
						for (const FMapForgePortalSlotInfo& Slot : Slots)
						{
							Out.Add({ Slot.Key, DescribeSlot(Slot) });
						}
					},
					LOCTEXT("NoSlots", "This map's Map Type declares no portal slots."),
					LOCTEXT("UnknownSlot", "This map's Map Type has no portal slot with this key."),
					// Picking a slot also picks the parameter that sets its count.
					[GetSlots, CountHandle](FName Key)
					{
						TArray<FMapForgePortalSlotInfo> Slots;
						GetSlots(Slots);
						const FMapForgePortalSlotInfo* Slot = Slots.FindByPredicate([Key](const FMapForgePortalSlotInfo& S) { return S.Key == Key; });
						if (Slot && !Slot->CountParameter.IsNone() && CountHandle)
						{
							CountHandle->SetValue(Slot->CountParameter);
						}
					});
			}
			else if (Name == GET_MEMBER_NAME_CHECKED(FMapForgeSideAreaRule, CountParameter))
			{
				Field = MakeNameField(Child,
					[Selection](TArray<FNameOption>& Out) { AddParameterOptions(Selection.IsValid() ? Selection->Node.MapType.Get() : nullptr, Out); },
					LOCTEXT("NoParameters", "This map's Map Type has no graph parameters."),
					LOCTEXT("UnknownParameter", "This map's Map Type has no graph parameter with this name."));
			}
			else if (Name == GET_MEMBER_NAME_CHECKED(FMapForgeSideAreaRule, ArrivalPortal))
			{
				Field = MakeNameField(Child,
					[Handle](TArray<FNameOption>& Out)
					{
						void* Data = nullptr;
						if (Handle->GetValueData(Data) != FPropertyAccess::Success || !Data)
						{
							return;
						}
						// Every portal key a pool choice's layout has, noting which choices have it.
						TMap<FName, TArray<FString>> Keys;
						for (const FMapForgeSideAreaChoice& Choice : static_cast<const FMapForgeSideAreaRule*>(Data)->Pool)
						{
							if (!Choice.MapType)
							{
								continue;
							}
							TArray<FName> ChoiceKeys;
							Choice.MapType->GetPortalKeys(Choice.ParameterOverrides, ChoiceKeys);
							for (const FName Key : ChoiceKeys)
							{
								Keys.FindOrAdd(Key).Add(Choice.Name.IsNone() ? GetNameSafe(Choice.MapType) : Choice.Name.ToString());
							}
						}
						Keys.KeySort(FNameLexicalLess());
						for (const TPair<FName, TArray<FString>>& Pair : Keys)
						{
							Out.Add({ Pair.Key, FString::Printf(TEXT("in %s"), *FString::Join(Pair.Value, TEXT(", "))) });
						}
					},
					LOCTEXT("NoArrival", "No pool choice has a Map Type that places portals."),
					LOCTEXT("UnknownArrival", "No pool choice's Map Type places a portal with this key."));
			}
			if (Field)
			{
				Row.CustomWidget()
					.NameContent()[Child->CreatePropertyNameWidget()]
					.ValueContent().MinDesiredWidth(220.f)[Field.ToSharedRef()];
			}
		}
	}

	// -----------------------------------------------------------------------------------------------------------------

	void FParameterOverrideCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> Handle, FDetailWidgetRow& Row, IPropertyTypeCustomizationUtils& Utils)
	{
		using namespace WorldDetailsPrivate;
		const TSharedPtr<IPropertyHandle> NameHandle = Handle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMapForgeParameter, Name));
		const TSharedPtr<IPropertyHandle> ValueHandle = Handle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FMapForgeParameter, Value));
		if (!NameHandle || !ValueHandle)
		{
			return;
		}
		auto GetOptions = [Handle](TArray<FNameOption>& Out) { AddParameterOptions(GetOwnerMapType(Handle), Out); };
		Row.NameContent().MinDesiredWidth(200.f)
		[
			MakeNameField(NameHandle.ToSharedRef(), GetOptions,
				LOCTEXT("NoOwnerParameters", "Set a Map Type first: its graph parameters are listed here."),
				LOCTEXT("UnknownOwnerParameter", "The Map Type has no graph parameter with this name."),
				// A new override starts from the current value instead of 0.
				[Handle, ValueHandle](FName Picked)
				{
					double Value = 0.0;
					if (ValueHandle->GetValue(Value) != FPropertyAccess::Success || Value != 0.0)
					{
						return;
					}
					if (const UMapForgeMapType* MapType = GetOwnerMapType(Handle))
					{
						for (const FMapForgeParameter& P : MapType->GetEffectiveParameters())
						{
							if (P.Name == Picked)
							{
								ValueHandle->SetValue(P.Value);
							}
						}
					}
				})
		]
		.ValueContent().MinDesiredWidth(100.f)
		[
			ValueHandle->CreatePropertyValueWidget()
		];
	}
}

#undef LOCTEXT_NAMESPACE
