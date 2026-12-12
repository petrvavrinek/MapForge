#include "Graph/MapForgeNode.h"

#define LOCTEXT_NAMESPACE "MapForgeNode"

FName FMapForgePortalSlotInfo::GetPortalKey(int32 Index, int32 InCount) const
{
	return bAlwaysNumbered || InCount > 1 ? FName(*FString::Printf(TEXT("%s%d"), *Key.ToString(), Index)) : Key;
}

int32 FMapForgePortalSlotInfo::ResolveCount(TConstArrayView<FMapForgeParameter> Parameters) const
{
	int32 Result = Count;
	if (!CountParameter.IsNone())
	{
		for (const FMapForgeParameter& P : Parameters)
		{
			if (P.Name == CountParameter && P.Value >= 0.0)
			{
				Result = FMath::RoundToInt32(P.Value);
			}
		}
	}
	return FMath::Max(Result, 0);
}

FName UMapForgeNode::FindParameterBinding(FName PropertyName) const
{
	for (const FMapForgeParameterBinding& Binding : ParameterBindings)
	{
		if (Binding.PropertyName == PropertyName && !Binding.ParameterName.IsNone())
		{
			return Binding.ParameterName;
		}
	}
	return NAME_None;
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
