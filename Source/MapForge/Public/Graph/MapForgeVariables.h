#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "StructUtils/PropertyBag.h"

#include "MapForgeVariables.generated.h"

class UMapForgeGraph;
class UMapForgeNode;
class UPackageMap;

/** Type of a graph variable, a bindable node setting or a value pin. */
struct MAPFORGE_API FMapForgeValueType
{
	EPropertyBagPropertyType Type = EPropertyBagPropertyType::None;
	/** The enum, struct or base class. Null for plain types. */
	const UObject* TypeObject = nullptr;

	FMapForgeValueType() = default;
	FMapForgeValueType(EPropertyBagPropertyType InType, const UObject* InTypeObject = nullptr) : Type(InType), TypeObject(InTypeObject) {}

	/** None if the property's type cannot be a variable. */
	static FMapForgeValueType FromProperty(const FProperty* Property);
	static FMapForgeValueType FromVariable(const FPropertyBagPropertyDesc& Variable) { return { Variable.ValueType, Variable.ValueTypeObject }; }

	/** Bool, Int, Float, Name, Enum, Vector2D, Gameplay Tag, Gameplay Tag Container, and hard or soft object references. */
	bool IsSupported() const;
	/** Bool, Int or Float: these convert into each other. */
	bool IsNumeric() const;
	/** True if a value of type Source can be written to a setting of this type. */
	bool CanAssignFrom(const FMapForgeValueType& Source) const;
	/** "Float", "Gameplay Tag", "Static Mesh"... */
	FString ToString() const;

	bool operator==(const FMapForgeValueType& Other) const { return Type == Other.Type && TypeObject == Other.TypeObject; }
	bool operator!=(const FMapForgeValueType& Other) const { return !(*this == Other); }
};

/** A value to read: a typed property in memory, or a plain number when Property is null. */
struct MAPFORGE_API FMapForgeValueRef
{
	const FProperty* Property = nullptr;
	const void* Memory = nullptr;
	double Number = 0.0;

	FMapForgeValueRef() = default;
	explicit FMapForgeValueRef(double InNumber) : Number(InNumber) {}
	FMapForgeValueRef(const FProperty* InProperty, const void* InMemory) : Property(InProperty), Memory(InMemory) {}

	/** Numbers and bools (true = 1). 0 for other types. */
	double ToNumber() const;
	FString ToString() const;

	/**
	 * Writes the value to DestMemory, converting between numeric types (integers are rounded).
	 * Returns true if the stored value changed.
	 */
	bool WriteTo(const FProperty* DestProperty, void* DestMemory) const;
	/** True if WriteTo would change the value. */
	bool DiffersFrom(const FProperty* DestProperty, const void* DestMemory) const;
};

/**
 * Typed values for some of a graph's variables, keyed by variable id: renaming a variable keeps its overrides.
 * Only overridden variables have an entry.
 * Map Types, world nodes, side-area choices, Subgraph nodes and the preview each hold one.
 */
USTRUCT(BlueprintType)
struct MAPFORGE_API FMapForgeVariableOverrides
{
	GENERATED_BODY()

	int32 Num() const { return GetEntries().Num(); }
	bool IsEmpty() const { return Num() == 0; }
	void Reset() { Values.Reset(); }

	TConstArrayView<FPropertyBagPropertyDesc> GetEntries() const;
	bool Contains(const FGuid& VariableId) const { return Values.FindPropertyDescByID(VariableId) != nullptr; }
	/** Property is null if the variable is not overridden. */
	FMapForgeValueRef Find(const FGuid& VariableId) const;

	/** Adds or replaces the value of a variable. Returns false if the value's type does not fit. */
	bool Set(const FPropertyBagPropertyDesc& Variable, const FMapForgeValueRef& Value);
	bool Remove(const FGuid& VariableId);
	/** Other's values win. */
	void Append(const FMapForgeVariableOverrides& Other);

	/** Sets a numeric variable of Graph by name. Logs and returns false if there is no such variable. */
	bool SetNumber(const UMapForgeGraph* Graph, FName VariableName, double Value);
	/** Sets a variable of Graph by name from text, as the details panel copies it ("12.5", "True", "(TagName=\"A.B\")"). */
	bool SetText(const UMapForgeGraph* Graph, FName VariableName, const FString& Value);

	/** Overrides of numeric variables by name, as SetNumber sets them. */
	static FMapForgeVariableOverrides FromNumbers(const UMapForgeGraph* Graph, const TMap<FName, double>& Numbers);

	/** "AreaLevel=2, CampCount=4", for logs. */
	FString ToString() const;

	/** Name the variable had when the entry was made (entries are stored under unique names). */
	static FString GetEntryName(const FPropertyBagPropertyDesc& Entry);

	bool operator==(const FMapForgeVariableOverrides& Other) const;
	bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);

private:
	UPROPERTY()
	FInstancedPropertyBag Values;
};

template<>
struct TStructOpsTypeTraits<FMapForgeVariableOverrides> : public TStructOpsTypeTraitsBase2<FMapForgeVariableOverrides>
{
	enum
	{
		WithNetSerializer = true,
		WithIdenticalViaEquality = true
	};
};

/** Override access for Blueprints and editor scripts. */
UCLASS()
class MAPFORGE_API UMapForgeVariableLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Overrides a Bool, Int or Float variable of Graph. Returns false if there is none with this name. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Variables")
	static bool SetNumberOverride(UPARAM(ref) FMapForgeVariableOverrides& Overrides, const UMapForgeGraph* Graph, FName VariableName, double Value);

	/** Overrides a variable of any type from its text form. */
	UFUNCTION(BlueprintCallable, Category = "MapForge|Variables")
	static bool SetTextOverride(UPARAM(ref) FMapForgeVariableOverrides& Overrides, const UMapForgeGraph* Graph, FName VariableName, const FString& Value);

	UFUNCTION(BlueprintPure, Category = "MapForge|Variables")
	static FString OverridesToString(const FMapForgeVariableOverrides& Overrides) { return Overrides.ToString(); }
};

/**
 * Names one setting of a node:
 *   Property                     a plain setting ("SizeX");
 *   Property + Member            a field of a struct setting;
 *   Property + Element + Member  a field of an array entry, found by the entry's ElementId, so reordering keeps the binding ("Slots", id, "Count");
 *   Property + Element           Subgraph nodes: the override of the inner graph's variable with this id.
 */
USTRUCT()
struct MAPFORGE_API FMapForgeSettingPath
{
	GENERATED_BODY()

	FMapForgeSettingPath() = default;
	explicit FMapForgeSettingPath(FName InProperty, const FGuid& InElement = FGuid(), FName InMember = NAME_None) : Property(InProperty), Element(InElement), Member(InMember) {}

	UPROPERTY()
	FName Property;

	UPROPERTY()
	FGuid Element;

	UPROPERTY()
	FName Member;

	bool IsValid() const { return !Property.IsNone(); }
	/** Name of the value pin that stands for this setting. */
	FName GetPinName() const;

	bool operator==(const FMapForgeSettingPath& Other) const { return Property == Other.Property && Element == Other.Element && Member == Other.Member; }
};

/** Drives a node setting from a graph variable, or from whatever is linked to the setting's value pin. */
USTRUCT()
struct MAPFORGE_API FMapForgeBinding
{
	GENERATED_BODY()

	UPROPERTY()
	FMapForgeSettingPath Setting;

	/** Id of the graph variable. Not used when the setting is shown as a pin. */
	UPROPERTY()
	FGuid Variable;

	/** The setting is a value pin on the node. An unlinked pin uses the setting's own value. */
	UPROPERTY()
	bool bShowAsPin = false;
};

namespace UE::MapForge
{
	/** Name of the GUID field that identifies entries of bindable struct arrays. */
	MAPFORGE_API extern const FName ElementIdName;

	/** The value of a variable in a bag. Property is null if the bag has no such variable. */
	MAPFORGE_API FMapForgeValueRef GetBagValue(const FInstancedPropertyBag& Bag, const FGuid& VariableId);
	/** Writes a variable's value in a bag. Returns false if the variable is missing or the type does not fit. */
	MAPFORGE_API bool SetBagValue(FInstancedPropertyBag& Bag, const FGuid& VariableId, const FMapForgeValueRef& Value);

	/** The id graph builders and scripts give a variable: the same name always gets the same id, so rebuilding a graph keeps the overrides made for it elsewhere. */
	MAPFORGE_API FGuid MakeVariableId(FName VariableName);

	/** Type of the setting at Path. None if the path leads nowhere or the setting cannot be bound. */
	MAPFORGE_API FMapForgeValueType GetSettingType(const UMapForgeNode& Node, const FMapForgeSettingPath& Path);
	/** The setting's value. Property is null if the path leads nowhere, and for variables of a Subgraph node that are not overridden. */
	MAPFORGE_API FMapForgeValueRef GetSettingValue(const UMapForgeNode& Node, const FMapForgeSettingPath& Path);
	/** Writes a value to a setting. */
	MAPFORGE_API void WriteSetting(UMapForgeNode& Node, const FMapForgeSettingPath& Path, const FMapForgeValueRef& Value);
	/** True if WriteSetting would change the setting. */
	MAPFORGE_API bool SettingDiffers(const UMapForgeNode& Node, const FMapForgeSettingPath& Path, const FMapForgeValueRef& Value);
	/** "Size X", "Slots (Side) Count"... */
	MAPFORGE_API FString DescribeSetting(const UMapForgeNode& Node, const FMapForgeSettingPath& Path);
	/**
	 * Parses "SizeX", "Noise.Octaves" or "Slots[2].Count" (an index, turned into the entry's id).
	 * For a Subgraph node, a name that is not one of its properties is a variable of the inner graph.
	 * Invalid if an index is out of range.
	 */
	MAPFORGE_API FMapForgeSettingPath ParseSettingPath(UMapForgeNode& Node, const FString& Text);
}
