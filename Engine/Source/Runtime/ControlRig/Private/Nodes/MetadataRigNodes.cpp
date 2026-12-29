#include "BuiltInRigNodes.h"
#include "RigArrayOperation.h"
#include "RigElementList.h"
#include "RigModuleScopes.h"
#include "RigNodeTable.h"
#include "RigValueConversion.h"

#include <ControlRig/RigElementFilter.generated.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigMetadataProperties.generated.h>
#include <ControlRig/RigMetadataType.h>
#include <NodeGraph/NodePropertyReader.h>

// 요소에 이름으로 단 값을 읽고 쓰는 노드다(Docs/Design/ControlRig 9.8절).
namespace rocks::rig_nodes {

namespace metadata_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr uint32 NoElement = RigHierarchy::NoElement;

constexpr RigNodePin ItemPin = RigInputPin("Item", Type::Element);
constexpr RigNodePin NamePin = RigInputPin("Name", Type::Name);

constexpr RigNodePin TargetPins[] = {ItemPin, NamePin};
constexpr RigNodePin HasPins[] = {ItemPin, NamePin, RigOutputPin("Found", Type::Bool)};
constexpr RigNodePin RemovePins[] = {RigExecuteInputPin(), ItemPin, NamePin, RigExecuteOutputPin(),
                                     RigOutputPin("Removed", Type::Bool)};
constexpr RigNodePin RemoveAllPins[] = {RigExecuteInputPin(), ItemPin, RigExecuteOutputPin(),
                                        RigOutputPin("Removed", Type::Bool)};
constexpr RigNodePin FindPins[] = {NamePin, RigEnumPin("Kind", RigElementFilter::All),
                                   RigArrayPin(RigOutputPin("Items", Type::Element))};

// 속성이 고른 핀의 타입이다.
Result<Type> ReadPinType(nodegraph::NodePropertyReader& properties) noexcept {
    auto type = properties.ReadInteger("type", static_cast<int64>(RigMetadataType::Float));
    if (!type) {
        return Result<Type>::Failure(type.Error());
    }

    return type.Value() >= 0 && type.Value() < RigMetadataTypeCount
               ? Result<Type>::Success(
                     RigPinValueTypeOf(static_cast<RigMetadataType>(type.Value())))
               : Result<Type>::Failure(ErrorCode::InvalidArgument);
}

constexpr RigNodePin ValuePin(RigNodePin pin, bool isArray) noexcept {
    return isArray ? RigArrayPin(pin) : pin;
}

template <bool IsArray>
Result<void> DescribeGetPins(nodegraph::NodePropertyReader& properties,
                             RigNodePinList& pins) noexcept {
    auto type = ReadPinType(properties);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const RigNodePin added[] = {
        ValuePin(RigInputPin("Default", type.Value()), IsArray),
        ValuePin(RigOutputPin(IsArray ? "Values" : "Value", type.Value()), IsArray),
        RigOutputPin("Found", Type::Bool),
    };
    const auto placed = AddPins(pins, added);
    return placed ? AddModulePin(properties, pins) : placed;
}

template <bool IsArray>
Result<void> DescribeSetPins(nodegraph::NodePropertyReader& properties,
                             RigNodePinList& pins) noexcept {
    auto type = ReadPinType(properties);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const RigNodePin added[] = {
        RigExecuteInputPin(),
        ItemPin,
        NamePin,
        ValuePin(RigInputPin(IsArray ? "Values" : "Value", type.Value()), IsArray),
        RigExecuteOutputPin(),
    };
    const auto placed = AddPins(pins, added);
    return placed ? AddModulePin(properties, pins) : placed;
}

// Item의 메타데이터를 찾는다. 이름이 없는 것은 알리지 않는다. 있는데 읽을 수 없는 타입이면
// InvalidValue를 알린다. 거짓이면 읽을 것이 없다.
bool FindReadable(RigNodeContext& context, const void* settings, Inputs inputs, Type type,
                  bool isArray, RigValueView& found) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return false;
    }

    const uint32 element = context.FindElement(inputs[0]);
    if (element == NoElement ||
        !context.Hierarchy().FindMetadata(element, inputs[1].Get<Name>(), found, module)) {
        return false;
    }

    if (found.IsArray() == isArray && CanConvertValue(found.Type(), type)) {
        return true;
    }

    context.Fail(RigNodeError::InvalidValue, context.Hierarchy().Key(element));
    return false;
}

void EvaluateGet(RigNodeContext& context, const void* settings, Inputs inputs,
                 Outputs outputs) noexcept {
    const Type type = outputs[0].Type();
    MoveItems(type, outputs[0].Data(), inputs[2].Data(), 1);
    RigValueView found;
    if (FindReadable(context, settings, inputs, type, false, found)) {
        ConvertValues(context, found.Type(), found.Data(), type, outputs[0].Data(), 1);
        outputs[1].Get<bool>() = true;
    }
}

void EvaluateGetArray(RigNodeContext& context, const void* settings, Inputs inputs,
                      Outputs outputs) noexcept {
    const Type type = outputs[0].Type();
    RigValueView found;
    const bool isFound = FindReadable(context, settings, inputs, type, true, found);
    const RigArray& source = isFound ? found.AsArray() : inputs[2].AsArray();
    const uint32 count = source.Count();
    if (!SpendItems(context, type, count) || !context.Resize(outputs[0], count)) {
        return;
    }

    if (count != 0) {
        ConvertValues(context, source.Type(), source.At(0), type, outputs[0].Item(0), count);
    }

    outputs[1].Get<bool>() = isFound;
}

void ReportMetadata(RigNodeContext& context, uint32 element, ErrorCode error) noexcept {
    context.Fail(error == ErrorCode::OutOfMemory ? RigNodeError::OutOfMemory
                                                 : RigNodeError::InvalidValue,
                 context.Hierarchy().Key(element));
}

// Item, Name, Value의 순서다.
void ExecuteSet(RigExecutionContext& context, const void* settings, Inputs inputs,
                Outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const uint32 element = context.FindElement(inputs[0]);
    if (element == NoElement) {
        return;
    }

    const auto slot = context.Hierarchy().EnsureMetadata(element, inputs[1].Get<Name>(),
                                                         inputs[2].Type(), false, module);
    if (slot) {
        MoveItems(inputs[2].Type(), slot.Value().Data(), inputs[2].Data(), 1);
        ResolveElements(context, inputs[2].Type(), slot.Value().Data(), 1);
    } else {
        ReportMetadata(context, element, slot.Error());
    }
}

void ExecuteSetArray(RigExecutionContext& context, const void* settings, Inputs inputs,
                     Outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const RigArray& source = inputs[2].AsArray();
    const uint32 element = context.FindElement(inputs[0]);
    if (element == NoElement || !SpendItems(context, source.Type(), source.Count())) {
        return;
    }

    const Name name = inputs[1].Get<Name>();
    if (const auto set = context.Hierarchy().SetMetadataArray(element, name, source, module);
        !set) {
        ReportMetadata(context, element, set.Error());
        return;
    }

    if (context.NeedsResolve() && source.Count() != 0) {
        // 방금 만든 것이라 실패하지 않는다.
        const auto slot =
            context.Hierarchy().EnsureMetadata(element, name, source.Type(), true, module);
        ResolveElements(context, source.Type(), slot.Value().Item(0), source.Count());
    }
}

void EvaluateHas(RigNodeContext& context, const void* settings, Inputs inputs,
                 Outputs outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const uint32 element = context.FindElement(inputs[0]);
    outputs[0].Get<bool>() = element != NoElement && context.Hierarchy().HasMetadata(
                                                         element, inputs[1].Get<Name>(), module);
}

void ExecuteRemove(RigExecutionContext& context, const void* settings, Inputs inputs,
                   Outputs outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const uint32 element = context.FindElement(inputs[0]);
    outputs[0].Get<bool>() = element != NoElement && context.Hierarchy().RemoveMetadata(
                                                         element, inputs[1].Get<Name>(), module);
}

void ExecuteRemoveAll(RigExecutionContext& context, const void* settings, Inputs inputs,
                      Outputs outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const uint32 element = context.FindElement(inputs[0]);
    outputs[0].Get<bool>() =
        element != NoElement && context.Hierarchy().ClearMetadata(element, module);
}

void EvaluateFind(RigNodeContext& context, const void* settings, Inputs inputs,
                  Outputs outputs) noexcept {
    uint32 module = RigHierarchy::NoModule;
    if (!ReadMetadataModule(context, *static_cast<const RigMetadataScopeProperties*>(settings),
                            inputs, module)) {
        return;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    const uint32 count = hierarchy.ElementCount();
    if (!context.Spend(count)) {
        return;
    }

    const Name name = inputs[0].Get<Name>();
    const RigElementFilter filter = ReadFilter(inputs[1]);
    RigElementList found(context);
    for (uint32 element = 0; element < count; ++element) {
        if (PassesFilter(hierarchy.Kind(element), filter) &&
            hierarchy.HasMetadata(element, name, module)) {
            found.Add(element);
        }
    }

    found.WriteTo(outputs[0]);
}

constexpr StringView Category = "Hierarchy|Metadata";

constexpr RigNodeType Nodes[] = {
    WithSettings<RigMetadataScopeProperties, &ReadMetadataScope>(WithProperties(
        PureNode("Rig.GetMetadata", "Get Metadata", Category, TargetPins, &EvaluateGet,
                 "Attribute Custom Data Value Load",
                 "Returns a value stored on an item under a name. Returns Default when the item "
                 "has no metadata with the name. Reports an error when the stored value has a type "
                 "that cannot be converted."),
        &GeneratedType<RigMetadataProperties>::Schema, &DescribeGetPins<false>)),
    WithSettings<RigMetadataScopeProperties, &ReadMetadataScope>(WithProperties(
        ExecutionNode("Rig.SetMetadata", "Set Metadata", Category, {}, &ExecuteSet,
                      "Attribute Custom Data Value Save Store",
                      "Stores a value on an item under a name. A value of another type with the "
                      "same name is replaced. The value stays until it is removed, or until the "
                      "construction event runs again."),
        &GeneratedType<RigMetadataProperties>::Schema, &DescribeSetPins<false>)),
    WithSettings<RigMetadataScopeProperties, &ReadMetadataScope>(WithProperties(
        PureNode("Rig.GetMetadataArray", "Get Metadata Array", Category, TargetPins,
                 &EvaluateGetArray, "Attribute Custom Data Values List Load",
                 "Returns an array stored on an item under a name. Returns Default when the item "
                 "has no metadata with the name."),
        &GeneratedType<RigMetadataProperties>::Schema, &DescribeGetPins<true>)),
    WithSettings<RigMetadataScopeProperties, &ReadMetadataScope>(WithProperties(
        ExecutionNode("Rig.SetMetadataArray", "Set Metadata Array", Category, {}, &ExecuteSetArray,
                      "Attribute Custom Data Values List Save Store",
                      "Stores an array on an item under a name. Use it to keep lists that belong "
                      "together, such as the chain of each finger on the first bone of the "
                      "finger."),
        &GeneratedType<RigMetadataProperties>::Schema, &DescribeSetPins<true>)),
    WithMetadataScope(PureNode(
        "Rig.HasMetadata", "Has Metadata", Category, HasPins, &EvaluateHas,
        "Attribute Custom Data Contains Exists",
        "Returns true when the item has metadata with the name. The type does not matter.")),
    WithMetadataScope(ExecutionNode("Rig.RemoveMetadata", "Remove Metadata", Category, RemovePins,
                                    &ExecuteRemove, "Attribute Custom Data Delete Clear",
                                    "Removes the metadata with the name.")),
    WithMetadataScope(ExecutionNode("Rig.RemoveAllMetadata", "Remove All Metadata", Category,
                                    RemoveAllPins, &ExecuteRemoveAll,
                                    "Attribute Custom Data Delete Clear",
                                    "Removes every metadata value of an item. Tags stay.")),
    WithMetadataScope(PureNode(
        "Rig.GetItemsWithMetadata", "Get Items With Metadata", Category, FindPins, &EvaluateFind,
        "Attribute Custom Data Search Find Collection",
        "Returns the items of a kind that have metadata with the name. The node looks at "
        "every item, so run it in the construction event and keep the result in a variable.")),
};

} // namespace

} // namespace metadata_rig_nodes_file

Span<const RigNodeType> MetadataNodes() noexcept {
    return metadata_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
