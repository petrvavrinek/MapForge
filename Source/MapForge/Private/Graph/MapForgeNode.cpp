#include "Graph/MapForgeNode.h"

#include "UObject/UnrealType.h"

#define LOCTEXT_NAMESPACE "MapForgeNode"

const FName UMapForgeNode::SubgraphOverridesName(TEXT("VariableOverrides"));

FName FMapForgePortalSlotInfo::GetPortalKey(int32 Index, int32 InCount) const
{
	return bAlwaysNumbered || InCount > 1 ? FName(*FString::Printf(TEXT("%s%d"), *Key.ToString(), Index)) : Key;
}

bool UMapForgeNode::CanBindSetting(FName PropertyName) const
{
	return PropertyName != GET_MEMBER_NAME_CHECKED(UMapForgeNode, NodeGuid) && PropertyName != GET_MEMBER_NAME_CHECKED(UMapForgeNode, NodeName)
		&& PropertyName != GET_MEMBER_NAME_CHECKED(UMapForgeNode, Bindings);
}

void UMapForgeNode::GetAllPins(FMapForgePinDeclarations& Pins) const
{
	DeclarePins(Pins);
	for (const FMapForgeBinding& Binding : Bindings)
	{
		if (Binding.bShowAsPin)
		{
			// The compiler reports settings that no longer exist (type None); the pin stays, so its link is not lost silently.
			Pins.AddValueInput(Binding.Setting, UE::MapForge::GetSettingType(*this, Binding.Setting));
		}
	}
}

const FMapForgeBinding* UMapForgeNode::FindBinding(const FMapForgeSettingPath& Setting) const
{
	return Bindings.FindByPredicate([&Setting](const FMapForgeBinding& B) { return B.Setting == Setting; });
}

void UMapForgeNode::BindToVariable(const FMapForgeSettingPath& Setting, const FGuid& Variable)
{
	Modify();
	Unbind(Setting);
	FMapForgeBinding& Binding = Bindings.AddDefaulted_GetRef();
	Binding.Setting = Setting;
	Binding.Variable = Variable;
}

void UMapForgeNode::ShowAsPin(const FMapForgeSettingPath& Setting)
{
	Modify();
	Unbind(Setting);
	FMapForgeBinding& Binding = Bindings.AddDefaulted_GetRef();
	Binding.Setting = Setting;
	Binding.bShowAsPin = true;
}

bool UMapForgeNode::Unbind(const FMapForgeSettingPath& Setting)
{
	Modify();
	return Bindings.RemoveAll([&Setting](const FMapForgeBinding& B) { return B.Setting == Setting; }) > 0;
}

void UMapForgeNode::FixupElementIds()
{
	for (TFieldIterator<FArrayProperty> It(GetClass()); It; ++It)
	{
		const FStructProperty* Inner = CastField<FStructProperty>(It->Inner);
		const FStructProperty* IdProperty = Inner ? CastField<FStructProperty>(Inner->Struct->FindPropertyByName(UE::MapForge::ElementIdName)) : nullptr;
		if (!IdProperty || IdProperty->Struct != TBaseStructure<FGuid>::Get())
		{
			continue;
		}
		FScriptArrayHelper Helper(*It, It->ContainerPtrToValuePtr<void>(this));
		TSet<FGuid> Used;
		TArray<FGuid*> Missing;
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			FGuid* Id = IdProperty->ContainerPtrToValuePtr<FGuid>(Helper.GetRawPtr(Index));
			bool bDuplicate = false;
			if (Id->IsValid())
			{
				Used.Add(*Id, &bDuplicate);
			}
			if (!Id->IsValid() || bDuplicate)
			{
				Missing.Add(Id);
			}
		}
		// Counted rather than random: graphs built by code get the same ids, and so the same version, every time.
		int32 Number = 0;
		for (FGuid* Id : Missing)
		{
			do
			{
				*Id = FGuid::NewDeterministicGuid(FString::Printf(TEXT("MapForgeElement.%s.%d"), *It->GetName(), Number++));
			}
			while (Used.Contains(*Id));
			Used.Add(*Id);
		}
	}
}

int32 UMapForgeNode::RemoveStaleBindings()
{
	auto IsStale = [this](const FMapForgeBinding& B) { return UE::MapForge::GetSettingType(*this, B.Setting).Type == EPropertyBagPropertyType::None; };
	if (!Bindings.ContainsByPredicate(IsStale))
	{
		return 0;
	}
	Modify();
	return Bindings.RemoveAll(IsStale);
}

void UMapForgeNode::PostInitProperties()
{
	Super::PostInitProperties();

	if (!HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject | RF_NeedLoad) && !NodeGuid.IsValid())
	{
		NodeGuid = FGuid::NewGuid();
	}
}

#if WITH_EDITOR
void UMapForgeNode::PostEditImport()
{
	Super::PostEditImport();

	// Pasted nodes are new nodes.
	RegenerateGuid();
}

FText UMapForgeNode::GetNodeDisplayName() const
{
	return GetClass()->GetDisplayNameText();
}

FText UMapForgeNode::GetNodeCategory() const
{
	const FString& Category = GetClass()->GetMetaData(TEXT("MapForgeCategory"));
	return Category.IsEmpty() ? LOCTEXT("MiscCategory", "Misc") : FText::FromString(Category);
}

FText UMapForgeNode::GetNodeTooltip() const
{
	return GetClass()->GetToolTipText();
}

FLinearColor UMapForgeNode::GetNodeColor() const
{
	const FString& ColorMeta = GetClass()->GetMetaData(TEXT("MapForgeColor"));
	FLinearColor Color;
	if (!ColorMeta.IsEmpty() && Color.InitFromString(ColorMeta))
	{
		return Color;
	}

	// One colour per node catalogue section.
	const FString Category = GetNodeCategory().ToString();
	if (Category == TEXT("Domain & Sampling")) { return FLinearColor(0.12f, 0.38f, 0.62f); }
	if (Category == TEXT("Regions")) { return FLinearColor(0.20f, 0.52f, 0.28f); }
	if (Category == TEXT("Topology & POIs")) { return FLinearColor(0.62f, 0.38f, 0.10f); }
	if (Category == TEXT("Paths")) { return FLinearColor(0.70f, 0.48f, 0.12f); }
	if (Category == TEXT("Height")) { return FLinearColor(0.42f, 0.30f, 0.20f); }
	if (Category == TEXT("Masks")) { return FLinearColor(0.38f, 0.22f, 0.55f); }
	if (Category == TEXT("Anchors")) { return FLinearColor(0.62f, 0.16f, 0.16f); }
	if (Category == TEXT("Validation")) { return FLinearColor(0.70f, 0.12f, 0.36f); }
	if (Category == TEXT("Output")) { return FLinearColor(0.10f, 0.10f, 0.10f); }
	if (Category == TEXT("Values")) { return FLinearColor(0.10f, 0.32f, 0.12f); }
	if (Category == TEXT("Subgraph")) { return FLinearColor(0.15f, 0.45f, 0.48f); }
	return FLinearColor(0.25f, 0.25f, 0.25f);
}

bool UMapForgeNode::IsPaletteClass(const UClass* NodeClass)
{
	return NodeClass
		&& NodeClass->IsChildOf(UMapForgeNode::StaticClass())
		&& !NodeClass->HasAnyClassFlags(CLASS_Abstract | CLASS_Hidden | CLASS_HideDropDown | CLASS_Deprecated | CLASS_NewerVersionExists)
		&& !NodeClass->GetName().StartsWith(TEXT("SKEL_"))
		&& !NodeClass->GetName().StartsWith(TEXT("REINST_"));
}
#endif

FString UMapForgeNode::GetNodeTitle() const
{
#if WITH_EDITOR
	const FString ClassTitle = GetNodeDisplayName().ToString();
#else
	const FString ClassTitle = GetClass()->GetName();
#endif
	return NodeName.IsNone() ? ClassTitle : FString::Printf(TEXT("%s (%s)"), *NodeName.ToString(), *ClassTitle);
}

#undef LOCTEXT_NAMESPACE
