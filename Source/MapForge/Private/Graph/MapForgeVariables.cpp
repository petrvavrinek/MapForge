#include "Graph/MapForgeVariables.h"

#include "GameplayTagContainer.h"
#include "Graph/MapForgeGraph.h"
#include "Graph/MapForgeNode.h"
#include "MapForgeModule.h"
#include "Misc/OutputDeviceNull.h"
#include "UObject/CoreNet.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"

const FName UE::MapForge::ElementIdName(TEXT("ElementId"));

namespace UE::MapForge::VariablesPrivate
{
	bool IsSupportedStruct(const UObject* Struct)
	{
		return Struct == TBaseStructure<FVector2D>::Get() || Struct == FGameplayTag::StaticStruct() || Struct == FGameplayTagContainer::StaticStruct();
	}

	/** Length of the "_" and id digits MakeEntryName appends. */
	constexpr int32 EntrySuffixLength = 9;

	/** Entries need names no other variable uses, even after renames: the variable's name plus the start of its id. */
	FName MakeEntryName(const FPropertyBagPropertyDesc& Variable)
	{
		return FName(*FString::Printf(TEXT("%s_%s"), *Variable.Name.ToString(), *Variable.ID.ToString(EGuidFormats::Digits).Left(EntrySuffixLength - 1)));
	}

	/** Adds an entry for a variable, or replaces it if its type changed since. Keeps the value when the type is the same. */
	void AddEntry(FInstancedPropertyBag& Bag, FName EntryName, const FGuid& Id, const FMapForgeValueType& Type)
	{
		if (const FPropertyBagPropertyDesc* Existing = Bag.FindPropertyDescByID(Id))
		{
			if (FMapForgeValueType::FromVariable(*Existing) == Type)
			{
				return;
			}
			const FName OldName = Existing->Name;
			Bag.RemovePropertyByName(OldName);
		}
		FPropertyBagPropertyDesc Entry(EntryName, Type.Type, Type.TypeObject);
		Entry.ID = Id;
		Bag.AddProperties({ Entry });
	}

	const FNumericProperty* GetEnumStorage(const FProperty* Property)
	{
		const FEnumProperty* Enum = CastField<FEnumProperty>(Property);
		return Enum ? Enum->GetUnderlyingProperty() : CastField<FNumericProperty>(Property);
	}

	/** A struct setting, or the array entry with the path's id. Struct is null if the path leads nowhere. */
	struct FContainer
	{
		const UStruct* Struct = nullptr;
		void* Memory = nullptr;
		FString Label;

		FMapForgeValueRef FindValue(FName Name) const
		{
			const FProperty* Property = Struct ? Struct->FindPropertyByName(Name) : nullptr;
			return Property ? FMapForgeValueRef(Property, Property->ContainerPtrToValuePtr<void>(Memory)) : FMapForgeValueRef();
		}
	};

	const FGuid* FindElementId(const UScriptStruct* Struct, const void* Memory)
	{
		const FStructProperty* Id = CastField<FStructProperty>(Struct->FindPropertyByName(ElementIdName));
		return Id && Id->Struct == TBaseStructure<FGuid>::Get() ? Id->ContainerPtrToValuePtr<FGuid>(Memory) : nullptr;
	}

	/** First name or tag of an array entry, to tell entries apart in messages. */
	FString MakeElementLabel(const UScriptStruct* Struct, const void* Memory, int32 Index)
	{
		for (TFieldIterator<FProperty> It(Struct); It; ++It)
		{
			FString Text;
			if (const FNameProperty* Name = CastField<FNameProperty>(*It))
			{
				Text = Name->GetPropertyValue_InContainer(Memory).ToString();
			}
			else if (const FStructProperty* Inner = CastField<FStructProperty>(*It); Inner && Inner->Struct == FGameplayTag::StaticStruct())
			{
				Text = Inner->ContainerPtrToValuePtr<FGameplayTag>(Memory)->ToString();
			}
			if (!Text.IsEmpty() && Text != TEXT("None"))
			{
				return Text;
			}
		}
		return FString::FromInt(Index);
	}

	FContainer FindContainer(const UMapForgeNode& Node, const FMapForgeSettingPath& Path)
	{
		FContainer Out;
		void* NodeMemory = const_cast<UMapForgeNode*>(&Node);
		if (Path.Member.IsNone())
		{
			Out.Struct = Node.GetClass();
			Out.Memory = NodeMemory;
			return Out;
		}
		const FProperty* Property = Node.GetClass()->FindPropertyByName(Path.Property);
		if (const FStructProperty* Struct = CastField<FStructProperty>(Property); Struct && !Path.Element.IsValid())
		{
			Out.Struct = Struct->Struct;
			Out.Memory = Struct->ContainerPtrToValuePtr<void>(NodeMemory);
			return Out;
		}
		const FArrayProperty* Array = CastField<FArrayProperty>(Property);
		const FStructProperty* Inner = Array ? CastField<FStructProperty>(Array->Inner) : nullptr;
		if (!Inner || !Path.Element.IsValid())
		{
			return Out;
		}
		FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(NodeMemory));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			const FGuid* Id = FindElementId(Inner->Struct, Helper.GetRawPtr(Index));
			if (Id && *Id == Path.Element)
			{
				Out.Struct = Inner->Struct;
				Out.Memory = Helper.GetRawPtr(Index);
				Out.Label = MakeElementLabel(Inner->Struct, Out.Memory, Index);
				break;
			}
		}
		return Out;
	}

	bool IsOverridePath(const FMapForgeSettingPath& Path)
	{
		return Path.Element.IsValid() && Path.Member.IsNone();
	}

	/** The inner graph's variable an override path names. */
	const FPropertyBagPropertyDesc* FindInnerVariable(const UMapForgeNode& Node, const FMapForgeSettingPath& Path)
	{
		const UMapForgeGraph* Inner = Node.GetSubgraph();
		return Inner ? Inner->FindVariable(Path.Element) : nullptr;
	}

	FString PrettyName(const FProperty* Property, FName Name)
	{
		return FName::NameToDisplayString(Property ? Property->GetName() : Name.ToString(), Property && Property->IsA<FBoolProperty>());
	}
}

// Value type

FMapForgeValueType FMapForgeValueType::FromProperty(const FProperty* Property)
{
	FMapForgeValueType Out;
	if (!Property)
	{
		return Out;
	}
	if (Property->IsA<FBoolProperty>())
	{
		Out.Type = EPropertyBagPropertyType::Bool;
	}
	else if (const FEnumProperty* Enum = CastField<FEnumProperty>(Property))
	{
		Out = { EPropertyBagPropertyType::Enum, Enum->GetEnum() };
	}
	else if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
	{
		if (const UEnum* ByteEnum = Numeric->GetIntPropertyEnum())
		{
			Out = { EPropertyBagPropertyType::Enum, ByteEnum };
		}
		else
		{
			Out.Type = Numeric->IsFloatingPoint() ? EPropertyBagPropertyType::Double : EPropertyBagPropertyType::Int32;
		}
	}
	else if (Property->IsA<FNameProperty>())
	{
		Out.Type = EPropertyBagPropertyType::Name;
	}
	else if (const FStructProperty* Struct = CastField<FStructProperty>(Property))
	{
		Out = { EPropertyBagPropertyType::Struct, Struct->Struct };
	}
	else if (const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(Property); Soft && !Property->IsA<FSoftClassProperty>())
	{
		Out = { EPropertyBagPropertyType::SoftObject, Soft->PropertyClass };
	}
	else if (const FObjectProperty* Object = CastField<FObjectProperty>(Property);
		Object && !Property->IsA<FClassProperty>() && !Property->HasAnyPropertyFlags(CPF_InstancedReference))
	{
		Out = { EPropertyBagPropertyType::Object, Object->PropertyClass };
	}
	return Out.IsSupported() ? Out : FMapForgeValueType();
}

bool FMapForgeValueType::IsSupported() const
{
	switch (Type)
	{
	case EPropertyBagPropertyType::Bool:
	case EPropertyBagPropertyType::Int32:
	case EPropertyBagPropertyType::Double:
	case EPropertyBagPropertyType::Name:
		return true;
	case EPropertyBagPropertyType::Enum:
		return Cast<UEnum>(TypeObject) != nullptr;
	case EPropertyBagPropertyType::Struct:
		return UE::MapForge::VariablesPrivate::IsSupportedStruct(TypeObject);
	case EPropertyBagPropertyType::Object:
	case EPropertyBagPropertyType::SoftObject:
		return Cast<UClass>(TypeObject) != nullptr;
	default:
		return false;
	}
}

bool FMapForgeValueType::IsNumeric() const
{
	return Type == EPropertyBagPropertyType::Bool || Type == EPropertyBagPropertyType::Int32 || Type == EPropertyBagPropertyType::Double;
}

bool FMapForgeValueType::CanAssignFrom(const FMapForgeValueType& Source) const
{
	if (!IsSupported() || !Source.IsSupported())
	{
		return false;
	}
	if (IsNumeric())
	{
		return Source.IsNumeric();
	}
	const bool bHard = Type == EPropertyBagPropertyType::Object;
	if (bHard || Type == EPropertyBagPropertyType::SoftObject)
	{
		// A soft reference cannot feed a hard one: it might not be loaded.
		const bool bSourceFits = Source.Type == EPropertyBagPropertyType::Object || (!bHard && Source.Type == EPropertyBagPropertyType::SoftObject);
		return bSourceFits && CastChecked<UClass>(Source.TypeObject)->IsChildOf(CastChecked<UClass>(TypeObject));
	}
	return *this == Source;
}

FString FMapForgeValueType::ToString() const
{
	switch (Type)
	{
	case EPropertyBagPropertyType::None: return TEXT("None");
	case EPropertyBagPropertyType::Bool: return TEXT("Bool");
	case EPropertyBagPropertyType::Int32: return TEXT("Int");
	case EPropertyBagPropertyType::Double: return TEXT("Float");
	case EPropertyBagPropertyType::Name: return TEXT("Name");
	default: break;
	}
	if (TypeObject == TBaseStructure<FVector2D>::Get())
	{
		return TEXT("Vector 2D");
	}
	const FString Name = TypeObject ? FName::NameToDisplayString(TypeObject->GetName(), false) : FString(TEXT("Unknown"));
	return Type == EPropertyBagPropertyType::SoftObject ? Name + TEXT(" (soft)") : Name;
}

// Value

double FMapForgeValueRef::ToNumber() const
{
	if (!Property)
	{
		return Number;
	}
	if (const FBoolProperty* Bool = CastField<FBoolProperty>(Property))
	{
		return Bool->GetPropertyValue(Memory) ? 1.0 : 0.0;
	}
	if (const FNumericProperty* Numeric = CastField<FNumericProperty>(Property))
	{
		return Numeric->IsFloatingPoint() ? Numeric->GetFloatingPointPropertyValue(Memory) : double(Numeric->GetSignedIntPropertyValue(Memory));
	}
	return 0.0;
}

FString FMapForgeValueRef::ToString() const
{
	if (!Property || FMapForgeValueType::FromProperty(Property).IsNumeric())
	{
		return Property && Property->IsA<FBoolProperty>() ? FString(ToNumber() != 0.0 ? TEXT("True") : TEXT("False")) : FString::Printf(TEXT("%g"), ToNumber());
	}
	FString Text;
	Property->ExportTextItem_Direct(Text, Memory, nullptr, nullptr, PPF_None);
	return Text;
}

bool FMapForgeValueRef::WriteTo(const FProperty* DestProperty, void* DestMemory) const
{
	using namespace UE::MapForge::VariablesPrivate;
	const FMapForgeValueType DestType = FMapForgeValueType::FromProperty(DestProperty);
	if (DestType.IsNumeric())
	{
		const double Value = ToNumber();
		if (const FBoolProperty* Bool = CastField<FBoolProperty>(DestProperty))
		{
			const bool bOld = Bool->GetPropertyValue(DestMemory);
			Bool->SetPropertyValue(DestMemory, Value != 0.0);
			return bOld != (Value != 0.0);
		}
		const FNumericProperty* Numeric = CastFieldChecked<FNumericProperty>(DestProperty);
		if (Numeric->IsFloatingPoint())
		{
			const double Old = Numeric->GetFloatingPointPropertyValue(DestMemory);
			Numeric->SetFloatingPointPropertyValue(DestMemory, Value);
			return Old != Numeric->GetFloatingPointPropertyValue(DestMemory);
		}
		const int64 Old = Numeric->GetSignedIntPropertyValue(DestMemory);
		Numeric->SetIntPropertyValue(DestMemory, FMath::RoundToInt64(Value));
		return Old != Numeric->GetSignedIntPropertyValue(DestMemory);
	}

	if (!Property || !DestType.CanAssignFrom(FMapForgeValueType::FromProperty(Property)))
	{
		return false;
	}
	if (DestType.Type == EPropertyBagPropertyType::Enum)
	{
		// Enum class and byte enum properties store the value differently.
		const FNumericProperty* Dest = GetEnumStorage(DestProperty);
		const int64 Value = GetEnumStorage(Property)->GetSignedIntPropertyValue(Memory);
		const int64 Old = Dest->GetSignedIntPropertyValue(DestMemory);
		Dest->SetIntPropertyValue(DestMemory, Value);
		return Old != Value;
	}
	if (const FSoftObjectProperty* SoftDest = CastField<FSoftObjectProperty>(DestProperty))
	{
		const FSoftObjectProperty* SoftSource = CastField<FSoftObjectProperty>(Property);
		const FSoftObjectPtr Value = SoftSource ? SoftSource->GetPropertyValue(Memory) : FSoftObjectPtr(CastFieldChecked<FObjectPropertyBase>(Property)->GetObjectPropertyValue(Memory));
		const bool bChanged = SoftDest->GetPropertyValue(DestMemory).ToSoftObjectPath() != Value.ToSoftObjectPath();
		SoftDest->SetPropertyValue(DestMemory, Value);
		return bChanged;
	}
	if (const FObjectProperty* ObjectDest = CastField<FObjectProperty>(DestProperty))
	{
		UObject* Value = CastFieldChecked<FObjectPropertyBase>(Property)->GetObjectPropertyValue(Memory);
		const bool bChanged = ObjectDest->GetObjectPropertyValue(DestMemory) != Value;
		ObjectDest->SetObjectPropertyValue(DestMemory, Value);
		return bChanged;
	}
	const bool bChanged = !DestProperty->Identical(DestMemory, Memory, PPF_None);
	DestProperty->CopyCompleteValue(DestMemory, Memory);
	return bChanged;
}

bool FMapForgeValueRef::DiffersFrom(const FProperty* DestProperty, const void* DestMemory) const
{
	void* Copy = DestProperty->AllocateAndInitializeValue();
	DestProperty->CopyCompleteValue(Copy, DestMemory);
	const bool bDiffers = WriteTo(DestProperty, Copy);
	DestProperty->DestroyAndFreeValue(Copy);
	return bDiffers;
}

// Bags

FMapForgeValueRef UE::MapForge::GetBagValue(const FInstancedPropertyBag& Bag, const FGuid& VariableId)
{
	const FPropertyBagPropertyDesc* Desc = Bag.FindPropertyDescByID(VariableId);
	const uint8* Memory = Bag.GetValue().GetMemory();
	return Desc && Desc->CachedProperty && Memory ? FMapForgeValueRef(Desc->CachedProperty, Desc->CachedProperty->ContainerPtrToValuePtr<void>(Memory)) : FMapForgeValueRef();
}

bool UE::MapForge::SetBagValue(FInstancedPropertyBag& Bag, const FGuid& VariableId, const FMapForgeValueRef& Value)
{
	const FPropertyBagPropertyDesc* Desc = Bag.FindPropertyDescByID(VariableId);
	uint8* Memory = Bag.GetMutableValue().GetMemory();
	if (!Desc || !Desc->CachedProperty || !Memory)
	{
		return false;
	}
	const FMapForgeValueType Type = FMapForgeValueType::FromVariable(*Desc);
	if (Value.Property ? !Type.CanAssignFrom(FMapForgeValueType::FromProperty(Value.Property)) : !Type.IsNumeric())
	{
		return false;
	}
	Value.WriteTo(Desc->CachedProperty, Desc->CachedProperty->ContainerPtrToValuePtr<void>(Memory));
	return true;
}

FGuid UE::MapForge::MakeVariableId(FName VariableName)
{
	return FGuid::NewDeterministicGuid(TEXT("MapForgeVariable.") + VariableName.ToString().ToLower());
}

// Overrides

TConstArrayView<FPropertyBagPropertyDesc> FMapForgeVariableOverrides::GetEntries() const
{
	const UPropertyBag* Struct = Values.GetPropertyBagStruct();
	return Struct ? Struct->GetPropertyDescs() : TConstArrayView<FPropertyBagPropertyDesc>();
}

FMapForgeValueRef FMapForgeVariableOverrides::Find(const FGuid& VariableId) const
{
	return UE::MapForge::GetBagValue(Values, VariableId);
}

bool FMapForgeVariableOverrides::Set(const FPropertyBagPropertyDesc& Variable, const FMapForgeValueRef& Value)
{
	const FMapForgeValueType Type = FMapForgeValueType::FromVariable(Variable);
	if (!Variable.ID.IsValid() || !Type.IsSupported()
		|| (Value.Property ? !Type.CanAssignFrom(FMapForgeValueType::FromProperty(Value.Property)) : !Type.IsNumeric()))
	{
		return false;
	}
	UE::MapForge::VariablesPrivate::AddEntry(Values, UE::MapForge::VariablesPrivate::MakeEntryName(Variable), Variable.ID, Type);
	return UE::MapForge::SetBagValue(Values, Variable.ID, Value);
}

bool FMapForgeVariableOverrides::Remove(const FGuid& VariableId)
{
	const FPropertyBagPropertyDesc* Entry = Values.FindPropertyDescByID(VariableId);
	if (!Entry)
	{
		return false;
	}
	if (Num() == 1)
	{
		// The same state as never having been overridden.
		Values.Reset();
		return true;
	}
	const FName EntryName = Entry->Name;
	Values.RemovePropertyByName(EntryName);
	return true;
}

void FMapForgeVariableOverrides::Append(const FMapForgeVariableOverrides& Other)
{
	if (IsEmpty())
	{
		*this = Other;
		return;
	}
	for (const FPropertyBagPropertyDesc& Entry : Other.GetEntries())
	{
		UE::MapForge::VariablesPrivate::AddEntry(Values, Entry.Name, Entry.ID, FMapForgeValueType::FromVariable(Entry));
		UE::MapForge::SetBagValue(Values, Entry.ID, Other.Find(Entry.ID));
	}
}

bool FMapForgeVariableOverrides::SetNumber(const UMapForgeGraph* Graph, FName VariableName, double Value)
{
	const FPropertyBagPropertyDesc* Variable = Graph ? Graph->FindVariable(VariableName) : nullptr;
	if (!Variable || !Set(*Variable, FMapForgeValueRef(Value)))
	{
		UE_LOG(LogMapForge, Warning, TEXT("Override %s=%g ignored: graph %s has no numeric variable with this name."), *VariableName.ToString(), Value, *GetNameSafe(Graph));
		return false;
	}
	return true;
}

bool FMapForgeVariableOverrides::SetText(const UMapForgeGraph* Graph, FName VariableName, const FString& Value)
{
	const FPropertyBagPropertyDesc* Variable = Graph ? Graph->FindVariable(VariableName) : nullptr;
	const FProperty* Property = Variable ? Variable->CachedProperty : nullptr;
	if (!Property)
	{
		UE_LOG(LogMapForge, Warning, TEXT("Override %s ignored: graph %s has no variable with this name."), *VariableName.ToString(), *GetNameSafe(Graph));
		return false;
	}
	void* Memory = Property->AllocateAndInitializeValue();
	FOutputDeviceNull Errors;
	const bool bParsed = Property->ImportText_Direct(*Value, Memory, nullptr, PPF_None, &Errors) != nullptr && Set(*Variable, FMapForgeValueRef(Property, Memory));
	Property->DestroyAndFreeValue(Memory);
	if (!bParsed)
	{
		UE_LOG(LogMapForge, Warning, TEXT("Override %s ignored: '%s' is not a %s."), *VariableName.ToString(), *Value, *FMapForgeValueType::FromVariable(*Variable).ToString());
	}
	return bParsed;
}

FMapForgeVariableOverrides FMapForgeVariableOverrides::FromNumbers(const UMapForgeGraph* Graph, const TMap<FName, double>& Numbers)
{
	FMapForgeVariableOverrides Overrides;
	for (const TPair<FName, double>& Number : Numbers)
	{
		Overrides.SetNumber(Graph, Number.Key, Number.Value);
	}
	return Overrides;
}

FString FMapForgeVariableOverrides::GetEntryName(const FPropertyBagPropertyDesc& Entry)
{
	return Entry.Name.ToString().LeftChop(UE::MapForge::VariablesPrivate::EntrySuffixLength);
}

FString FMapForgeVariableOverrides::ToString() const
{
	FString Out;
	for (const FPropertyBagPropertyDesc& Entry : GetEntries())
	{
		Out += FString::Printf(TEXT("%s%s=%s"), Out.IsEmpty() ? TEXT("") : TEXT(", "), *GetEntryName(Entry), *Find(Entry.ID).ToString());
	}
	return Out;
}

bool FMapForgeVariableOverrides::operator==(const FMapForgeVariableOverrides& Other) const
{
	if (Num() != Other.Num())
	{
		return false;
	}
	for (const FPropertyBagPropertyDesc& Entry : GetEntries())
	{
		const FMapForgeValueRef A = Find(Entry.ID);
		const FMapForgeValueRef B = Other.Find(Entry.ID);
		if (!A.Property || !B.Property || !A.Property->SameType(B.Property) || !A.Property->Identical(A.Memory, B.Memory, PPF_None))
		{
			return false;
		}
	}
	return true;
}

bool FMapForgeVariableOverrides::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	constexpr int32 MaxEntries = MAX_uint8;
	bOutSuccess = true;

	const TConstArrayView<FPropertyBagPropertyDesc> Sent = Ar.IsSaving() ? GetEntries() : TConstArrayView<FPropertyBagPropertyDesc>();
	if (Sent.Num() > MaxEntries)
	{
		UE_LOG(LogMapForge, Error, TEXT("Too many variable overrides to replicate (%d, at most %d)."), Sent.Num(), MaxEntries);
		bOutSuccess = false;
	}
	uint8 Count = uint8(FMath::Min(Sent.Num(), MaxEntries));
	Ar << Count;

	FMapForgeVariableOverrides Received;
	for (int32 Index = 0; Index < Count && !Ar.IsError(); ++Index)
	{
		FGuid Id;
		FString Name;
		uint8 TypeValue = 0;
		FString TypePath;
		if (Ar.IsSaving())
		{
			Id = Sent[Index].ID;
			Name = Sent[Index].Name.ToString();
			TypeValue = uint8(Sent[Index].ValueType);
			TypePath = Sent[Index].ValueTypeObject ? Sent[Index].ValueTypeObject->GetPathName() : FString();
		}
		Ar << Id << Name << TypeValue << TypePath;

		FMapForgeValueRef Value;
		if (Ar.IsSaving())
		{
			Value = Find(Id);
		}
		else
		{
			FMapForgeValueType Type(EPropertyBagPropertyType(TypeValue), TypePath.IsEmpty() ? nullptr : FSoftObjectPath(TypePath).TryLoad());
			if (!Id.IsValid() || !Type.IsSupported())
			{
				Ar.SetError();
				break;
			}
			UE::MapForge::VariablesPrivate::AddEntry(Received.Values, FName(*Name), Id, Type);
			Value = Received.Find(Id);
		}
		if (!Value.Property)
		{
			Ar.SetError();
			break;
		}

		// Numbers go exactly; everything else as text, which needs no package map and survives unloaded assets.
		void* Memory = const_cast<void*>(Value.Memory);
		const FMapForgeValueType ValueType = FMapForgeValueType::FromProperty(Value.Property);
		if (ValueType.IsNumeric())
		{
			double Number = Value.ToNumber();
			Ar << Number;
			if (Ar.IsLoading())
			{
				FMapForgeValueRef(Number).WriteTo(Value.Property, Memory);
			}
		}
		else if (ValueType.TypeObject == TBaseStructure<FVector2D>::Get())
		{
			FVector2D& Vector = *static_cast<FVector2D*>(Memory);
			Ar << Vector.X << Vector.Y;
		}
		else
		{
			FString Text;
			if (Ar.IsSaving())
			{
				Value.Property->ExportTextItem_Direct(Text, Memory, nullptr, nullptr, PPF_None);
			}
			Ar << Text;
			if (Ar.IsLoading())
			{
				FOutputDeviceNull Errors;
				Value.Property->ImportText_Direct(*Text, Memory, nullptr, PPF_None, &Errors);
			}
		}
	}

	if (Ar.IsLoading())
	{
		*this = MoveTemp(Received);
	}
	bOutSuccess &= !Ar.IsError();
	return true;
}

bool UMapForgeVariableLibrary::SetNumberOverride(FMapForgeVariableOverrides& Overrides, const UMapForgeGraph* Graph, FName VariableName, double Value)
{
	return Overrides.SetNumber(Graph, VariableName, Value);
}

bool UMapForgeVariableLibrary::SetTextOverride(FMapForgeVariableOverrides& Overrides, const UMapForgeGraph* Graph, FName VariableName, const FString& Value)
{
	return Overrides.SetText(Graph, VariableName, Value);
}

// Settings

FName FMapForgeSettingPath::GetPinName() const
{
	FString Name = TEXT("Value.") + Property.ToString();
	if (Element.IsValid())
	{
		Name += TEXT(".") + Element.ToString(EGuidFormats::Digits);
	}
	if (!Member.IsNone())
	{
		Name += TEXT(".") + Member.ToString();
	}
	return FName(*Name);
}

FMapForgeValueType UE::MapForge::GetSettingType(const UMapForgeNode& Node, const FMapForgeSettingPath& Path)
{
	using namespace VariablesPrivate;
	if (!Path.IsValid() || !Node.CanBindSetting(Path.Property))
	{
		return {};
	}
	if (IsOverridePath(Path))
	{
		const FPropertyBagPropertyDesc* Variable = FindInnerVariable(Node, Path);
		return Variable && Node.GetSubgraph()->IsVariableExposed(Path.Element) ? FMapForgeValueType::FromVariable(*Variable) : FMapForgeValueType();
	}
	const FProperty* Property = FindContainer(Node, Path).FindValue(Path.Member.IsNone() ? Path.Property : Path.Member).Property;
	return Property && Property->HasAnyPropertyFlags(CPF_Edit) && !Property->HasAnyPropertyFlags(CPF_EditConst) ? FMapForgeValueType::FromProperty(Property) : FMapForgeValueType();
}

FMapForgeValueRef UE::MapForge::GetSettingValue(const UMapForgeNode& Node, const FMapForgeSettingPath& Path)
{
	using namespace VariablesPrivate;
	if (IsOverridePath(Path))
	{
		const FMapForgeVariableOverrides* Overrides = Node.GetSubgraphOverrides();
		return Overrides ? Overrides->Find(Path.Element) : FMapForgeValueRef();
	}
	return FindContainer(Node, Path).FindValue(Path.Member.IsNone() ? Path.Property : Path.Member);
}

void UE::MapForge::WriteSetting(UMapForgeNode& Node, const FMapForgeSettingPath& Path, const FMapForgeValueRef& Value)
{
	using namespace VariablesPrivate;
	if (IsOverridePath(Path))
	{
		FMapForgeVariableOverrides* Overrides = const_cast<FMapForgeVariableOverrides*>(Node.GetSubgraphOverrides());
		const FPropertyBagPropertyDesc* Variable = FindInnerVariable(Node, Path);
		if (Overrides && Variable)
		{
			Overrides->Set(*Variable, Value);
		}
		return;
	}
	const FMapForgeValueRef Setting = GetSettingValue(Node, Path);
	if (Setting.Property)
	{
		Value.WriteTo(Setting.Property, const_cast<void*>(Setting.Memory));
	}
}

bool UE::MapForge::SettingDiffers(const UMapForgeNode& Node, const FMapForgeSettingPath& Path, const FMapForgeValueRef& Value)
{
	const FMapForgeValueRef Setting = GetSettingValue(Node, Path);
	// An inner variable that is not overridden yet differs from any value.
	return Setting.Property ? Value.DiffersFrom(Setting.Property, Setting.Memory) : VariablesPrivate::IsOverridePath(Path);
}

FString UE::MapForge::DescribeSetting(const UMapForgeNode& Node, const FMapForgeSettingPath& Path)
{
	using namespace VariablesPrivate;
	if (IsOverridePath(Path))
	{
		const FPropertyBagPropertyDesc* Variable = FindInnerVariable(Node, Path);
		return Variable ? Variable->Name.ToString() : FString(TEXT("(removed variable)"));
	}
	const FString Base = PrettyName(Node.GetClass()->FindPropertyByName(Path.Property), Path.Property);
	if (Path.Member.IsNone())
	{
		return Base;
	}
	const FContainer Container = FindContainer(Node, Path);
	const FProperty* Member = Container.Struct ? Container.Struct->FindPropertyByName(Path.Member) : nullptr;
	const FString Entry = Path.Element.IsValid() ? FString::Printf(TEXT(" (%s)"), Container.Struct ? *Container.Label : TEXT("removed entry")) : FString();
	return FString::Printf(TEXT("%s%s %s"), *Base, *Entry, *PrettyName(Member, Path.Member));
}

FMapForgeSettingPath UE::MapForge::ParseSettingPath(UMapForgeNode& Node, const FString& Text)
{
	using namespace VariablesPrivate;
	FString Property = Text;
	FString Member;
	Text.Split(TEXT("."), &Property, &Member);

	FString Index;
	FString ArrayName;
	if (Property.Split(TEXT("["), &ArrayName, &Index) && Index.RemoveFromEnd(TEXT("]")))
	{
		const FArrayProperty* Array = CastField<FArrayProperty>(Node.GetClass()->FindPropertyByName(*ArrayName));
		const FStructProperty* Inner = Array ? CastField<FStructProperty>(Array->Inner) : nullptr;
		if (Inner && Index.IsNumeric() && !Member.IsEmpty())
		{
			Node.FixupElementIds();
			FScriptArrayHelper Helper(Array, Array->ContainerPtrToValuePtr<void>(&Node));
			const int32 ElementIndex = FCString::Atoi(*Index);
			if (const FGuid* Id = Helper.IsValidIndex(ElementIndex) ? FindElementId(Inner->Struct, Helper.GetRawPtr(ElementIndex)) : nullptr)
			{
				return FMapForgeSettingPath(FName(*ArrayName), *Id, FName(*Member));
			}
		}
		return FMapForgeSettingPath();
	}

	if (Member.IsEmpty() && !Node.GetClass()->FindPropertyByName(*Property))
	{
		const UMapForgeGraph* Inner = Node.GetSubgraph();
		if (const FPropertyBagPropertyDesc* Variable = Inner ? Inner->FindVariable(FName(*Property)) : nullptr)
		{
			return FMapForgeSettingPath(UMapForgeNode::SubgraphOverridesName, Variable->ID);
		}
	}
	return FMapForgeSettingPath(FName(*Property), FGuid(), Member.IsEmpty() ? NAME_None : FName(*Member));
}
