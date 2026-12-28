#include <Base/NumericLimits.h>
#include <ControlRigTools/ControlRigConstantProperties.generated.h>
#include <ControlRigTools/ControlRigEventProperties.generated.h>
#include <ControlRigTools/ControlRigFlowNodeType.h>
#include <ControlRigTools/ControlRigNodeKeys.h>
#include <ControlRigTools/ControlRigNodePinList.h>
#include <ControlRigTools/ControlRigPinCountProperties.generated.h>
#include <ControlRigTools/ControlRigSwitchProperties.generated.h>
#include <ControlRigTools/ControlRigVariableProperties.generated.h>
#include <Core/Assert.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>

// 이벤트와 흐름 노드의 표다(Docs/Design/ControlRig 8.5절).
namespace rocks {

namespace {

using Kind = ControlRigFlowKind;

constexpr RigValueType AllRigTypes[] = {
    RigValueType::Bool,      RigValueType::Int,   RigValueType::Float,   RigValueType::Name,
    RigValueType::Vec2,      RigValueType::Vec3,  RigValueType::Rotator, RigValueType::Quaternion,
    RigValueType::Transform, RigValueType::Color, RigValueType::Element, RigValueType::Enum,
};
static_assert(sizeof(AllRigTypes) / sizeof(AllRigTypes[0]) == RigValueTypeCount,
              "flow nodes accept every rig value type");

constexpr RigNodePin EventPins[] = {RigExecuteOutputPin()};
constexpr RigNodePin CallEventPins[] = {RigExecuteInputPin(), RigExecuteOutputPin()};
constexpr RigNodePin ExecuteInputPins[] = {RigExecuteInputPin()};
constexpr RigNodePin BranchPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Condition", RigValueType::Bool),
    RigExecuteOutputPin("True"),
    RigExecuteOutputPin("False"),
    RigExecuteOutputPin("Completed"),
};
constexpr RigNodePin ForLoopPins[] = {
    RigExecuteInputPin(),
    RigInputPin("Count", RigValueType::Int, 1),
    RigExecuteOutputPin("Body"),
    RigOutputPin("Index", RigValueType::Int),
    RigOutputPin("Ratio", RigValueType::Float),
    RigExecuteOutputPin("Completed"),
};
constexpr RigNodePin ForEachPins[] = {
    RigExecuteInputPin(),
    RigArrayPin(RigAnyPin("Array", RigPinDirection::Input)),
    RigExecuteOutputPin("Body"),
    RigAnyPin("Element", RigPinDirection::Output),
    RigOutputPin("Index", RigValueType::Int),
    RigOutputPin("Ratio", RigValueType::Float),
    RigExecuteOutputPin("Completed"),
};
constexpr RigNodePin IfPins[] = {
    RigInputPin("Condition", RigValueType::Bool),
    RigAnyPin("True", RigPinDirection::Input),
    RigAnyPin("False", RigPinDirection::Input),
    RigAnyPin("Result", RigPinDirection::Output),
};
constexpr RigNodePin SelectPins[] = {
    RigInputPin("Index", RigValueType::Int),
    RigAnyPin("Result", RigPinDirection::Output),
};
constexpr RigNodePin SetVariablePins[] = {RigExecuteInputPin(), RigExecuteOutputPin()};

Result<uint32> ReadPinCount(nodegraph::NodePropertyReader& properties) noexcept {
    auto count = properties.ReadInteger("count", ControlRigPinCountProperties::DefaultCount);
    if (!count) {
        return Result<uint32>::Failure(count.Error());
    }

    return count.Value() >= 1 && count.Value() <= ControlRigPinCountProperties::MaxCount
               ? Result<uint32>::Success(static_cast<uint32>(count.Value()))
               : Result<uint32>::Failure(ErrorCode::InvalidArgument);
}

// 0부터 count - 1까지 번호가 붙은 핀을 더한다. key가 pin의 이름이다.
Result<void> AddNumberedPins(ControlRigNodePinList& pins, StringView key, StringView shown,
                             uint32 count, RigNodePin pin) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        auto name = pins.Join(key, index);
        auto displayName = pins.Join(shown, index);
        if (!name || !displayName) {
            return Result<void>::Failure(name ? displayName.Error() : name.Error());
        }

        pin.key = name.Value();
        pin.displayName = displayName.Value();
        if (auto added = pins.Add(pin); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 타입이 type인 값의 핀이다. 열거형의 기본값은 0이거나, 0이 없으면 첫 열거자다.
RigNodePin ValuePin(StringView key, RigPinDirection direction, nodegraph::PinTypeId type,
                    const ControlRigPinTypeTable& types) noexcept {
    RigNodePin pin = RigInputPin(key, RigPinValueType(type));
    pin.direction = direction;
    pin.isArray = IsRigArrayPinType(type);
    if (pin.isArray) {
        pin.defaultValue = RigPinDefault();
        return pin;
    }

    const ControlRigEnum* found = types.Enum(type);
    if (found == nullptr || found->entries.IsEmpty()) {
        return pin;
    }

    int64 value = found->entries[0].value;
    for (const nodegraph::GraphPinEnumEntry& entry : found->entries) {
        value = entry.value == 0 ? 0 : value;
    }

    pin.defaultValue = RigPinDefault(static_cast<int32>(value));
    return pin;
}

Result<void> DescribeSequencePins(nodegraph::NodePropertyReader& properties,
                                  ControlRigNodePinList& pins) noexcept {
    auto count = ReadPinCount(properties);
    return count ? AddNumberedPins(pins, "Then", "Then ", count.Value(), RigExecuteOutputPin())
                 : Result<void>::Failure(count.Error());
}

Result<void> DescribeSelectPins(nodegraph::NodePropertyReader& properties,
                                ControlRigNodePinList& pins) noexcept {
    auto count = ReadPinCount(properties);
    return count ? AddNumberedPins(pins, "Value", "", count.Value(),
                                   RigAnyPin("", RigPinDirection::Input))
                 : Result<void>::Failure(count.Error());
}

// 열거자마다 실행 출력 하나다.
Result<void> AddEnumCases(const ControlRigEnum& source, ControlRigNodePinList& pins) noexcept {
    for (usize index = 0; index < source.entries.Size(); ++index) {
        auto key = pins.Join("Case", source.texts[index * 2].View());
        auto shown = pins.Join(StringView(), source.entries[index].name);
        if (!key || !shown) {
            return Result<void>::Failure(key ? shown.Error() : key.Error());
        }

        RigNodePin pin = RigExecuteOutputPin(key.Value());
        pin.displayName = shown.Value();
        if (auto added = pins.Add(pin); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> DescribeSwitchPins(nodegraph::NodePropertyReader& properties,
                                ControlRigNodePinList& pins) noexcept {
    auto enumType = properties.ReadText("enumType");
    if (!enumType) {
        return Result<void>::Failure(enumType.Error());
    }

    const bool usesEnum = !enumType.Value().IsEmpty();
    const nodegraph::PinTypeId type = usesEnum ? pins.Types().FindEnum(enumType.Value(), false)
                                               : RigPinTypeOf(RigValueType::Int, false);
    const RigNodePin value = ValuePin("Value", RigPinDirection::Input, type, pins.Types());
    if (auto added = pins.Add(value, type); !added) {
        return added;
    }

    if (!usesEnum) {
        auto count = ReadPinCount(properties);
        if (!count) {
            return Result<void>::Failure(count.Error());
        }

        if (auto added = AddNumberedPins(pins, "Case", "", count.Value(), RigExecuteOutputPin());
            !added) {
            return added;
        }
    } else if (const ControlRigEnum* found = pins.Types().Enum(type)) {
        if (auto added = AddEnumCases(*found, pins); !added) {
            return added;
        }
    }

    if (auto added = pins.Add(RigExecuteOutputPin("Default")); !added) {
        return added;
    }

    return pins.Add(RigExecuteOutputPin("Completed"));
}

// 속성이 고른 타입의 핀이다.
Result<void> AddTypedPin(nodegraph::NodePropertyReader& properties, StringView key,
                         RigPinDirection direction, ControlRigNodePinList& pins) noexcept {
    auto type = properties.ReadInteger("type", static_cast<int64>(RigValueType::Float));
    auto isArray = properties.ReadBool("isArray", false);
    auto enumType = properties.ReadText("enumType");
    if (!type || !isArray || !enumType) {
        return Result<void>::Failure(!type      ? type.Error()
                                     : !isArray ? isArray.Error()
                                                : enumType.Error());
    }

    if (type.Value() < 0 || type.Value() >= RigValueTypeCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto valueType = static_cast<RigValueType>(type.Value());
    const nodegraph::PinTypeId pinType =
        valueType == RigValueType::Enum ? pins.Types().FindEnum(enumType.Value(), isArray.Value())
                                        : RigPinTypeOf(valueType, isArray.Value());
    return pins.Add(ValuePin(key, direction, pinType, pins.Types()), pinType);
}

Result<void> DescribeGetVariablePins(nodegraph::NodePropertyReader& properties,
                                     ControlRigNodePinList& pins) noexcept {
    return AddTypedPin(properties, "Value", RigPinDirection::Output, pins);
}

Result<void> DescribeSetVariablePins(nodegraph::NodePropertyReader& properties,
                                     ControlRigNodePinList& pins) noexcept {
    return AddTypedPin(properties, "Value", RigPinDirection::Input, pins);
}

Result<void> DescribeConstantPins(nodegraph::NodePropertyReader& properties,
                                  ControlRigNodePinList& pins) noexcept {
    if (auto added = AddTypedPin(properties, "Value", RigPinDirection::Input, pins); !added) {
        return added;
    }

    return AddTypedPin(properties, "Result", RigPinDirection::Output, pins);
}

constexpr RigPropertiesSchemaFn EventProperties = &GeneratedType<ControlRigEventProperties>::Schema;
constexpr RigPropertiesSchemaFn CountProperties =
    &GeneratedType<ControlRigPinCountProperties>::Schema;
constexpr RigPropertiesSchemaFn SwitchProperties =
    &GeneratedType<ControlRigSwitchProperties>::Schema;
constexpr RigPropertiesSchemaFn ConstantProperties =
    &GeneratedType<ControlRigConstantProperties>::Schema;
constexpr RigPropertiesSchemaFn VariableProperties =
    &GeneratedType<ControlRigVariableProperties>::Schema;

constexpr ControlRigFlowNodeType FlowNodes[] = {
    {.kind = Kind::Construction,
     .key = ControlRigConstructionNodeKey,
     .pins = EventPins,
     .describePins = nullptr,
     .properties = nullptr,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = true,
     .displayName = "Construction Event",
     .category = "Events",
     .keywords = "Create Build Spawn Setup Init",
     .tooltip = "Runs when the rig is built. It can add elements to the hierarchy."},
    {.kind = Kind::Forward,
     .key = ControlRigForwardNodeKey,
     .pins = EventPins,
     .describePins = nullptr,
     .properties = nullptr,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = true,
     .displayName = "Forward Solve",
     .category = "Events",
     .keywords = "Begin Update Tick Forwards",
     .tooltip = "Runs every update. It moves the bones from the controls."},
    {.kind = Kind::Backward,
     .key = ControlRigBackwardNodeKey,
     .pins = EventPins,
     .describePins = nullptr,
     .properties = nullptr,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = true,
     .displayName = "Backward Solve",
     .category = "Events",
     .keywords = "Inverse Reverse Backwards",
     .tooltip =
         "Moves the controls from the bones. It is used to turn an animation into controls."},
    {.kind = Kind::Interaction,
     .key = ControlRigInteractionNodeKey,
     .pins = EventPins,
     .describePins = nullptr,
     .properties = nullptr,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = true,
     .displayName = "Interaction Event",
     .category = "Events",
     .keywords = "Manipulation Drag",
     .tooltip = "Runs while a user moves a control in the editor."},
    {.kind = Kind::NamedEvent,
     .key = ControlRigNamedEventNodeKey,
     .pins = EventPins,
     .describePins = nullptr,
     .properties = EventProperties,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "Event",
     .category = "Events",
     .keywords = "Custom User Defined",
     .tooltip = "An event with its own name. Call Event nodes and the game can run it."},
    {.kind = Kind::CallEvent,
     .key = ControlRigCallEventNodeKey,
     .pins = CallEventPins,
     .describePins = nullptr,
     .properties = EventProperties,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "Call Event",
     .category = "Events",
     .keywords = "Run Invoke Trigger",
     .tooltip = "Runs a named event of this rig and then continues."},
    {.kind = Kind::Sequence,
     .key = ControlRigSequenceNodeKey,
     .pins = ExecuteInputPins,
     .describePins = &DescribeSequencePins,
     .properties = CountProperties,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "Sequence",
     .category = "Execution",
     .keywords = "Order Then",
     .tooltip = "Runs every output in order."},
    {.kind = Kind::Branch,
     .key = ControlRigBranchNodeKey,
     .pins = BranchPins,
     .describePins = nullptr,
     .properties = nullptr,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "Branch",
     .category = "Execution",
     .keywords = "If Condition",
     .tooltip = "Runs True or False and then Completed."},
    {.kind = Kind::Switch,
     .key = ControlRigSwitchNodeKey,
     .pins = ExecuteInputPins,
     .describePins = &DescribeSwitchPins,
     .properties = SwitchProperties,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "Switch",
     .category = "Execution",
     .keywords = "Case Select Enum",
     .tooltip = "Runs the output of the value and then Completed. Other values run Default."},
    {.kind = Kind::ForLoop,
     .key = ControlRigForLoopNodeKey,
     .pins = ForLoopPins,
     .describePins = nullptr,
     .properties = nullptr,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "For Loop",
     .category = "Execution",
     .keywords = "Iterate Repeat",
     .tooltip = "Runs Body as many times as Count and then Completed."},
    {.kind = Kind::ForEach,
     .key = ControlRigForEachNodeKey,
     .pins = ForEachPins,
     .describePins = nullptr,
     .properties = nullptr,
     .anyTypes = AllRigTypes,
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "For Each",
     .category = "Execution",
     .keywords = "Iterate Array Loop",
     .tooltip = "Runs Body for every element of the array and then Completed."},
    {.kind = Kind::Break,
     .key = ControlRigBreakNodeKey,
     .pins = ExecuteInputPins,
     .describePins = nullptr,
     .properties = nullptr,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "Break",
     .category = "Execution",
     .keywords = "Stop Exit Loop",
     .tooltip = "Leaves the loop. Completed of the loop runs next."},
    {.kind = Kind::Continue,
     .key = ControlRigContinueNodeKey,
     .pins = ExecuteInputPins,
     .describePins = nullptr,
     .properties = nullptr,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "Continue",
     .category = "Execution",
     .keywords = "Skip Next Loop",
     .tooltip = "Skips the rest of the loop body and starts the next turn."},
    {.kind = Kind::If,
     .key = ControlRigIfNodeKey,
     .pins = IfPins,
     .describePins = nullptr,
     .properties = nullptr,
     .anyTypes = AllRigTypes,
     .anyAcceptsArrays = true,
     .isSinglePerDocument = false,
     .displayName = "If",
     .category = "Execution",
     .keywords = "Ternary Choose Branch",
     .tooltip = "Returns True or False. Only the chosen input is computed."},
    {.kind = Kind::Select,
     .key = ControlRigSelectNodeKey,
     .pins = SelectPins,
     .describePins = &DescribeSelectPins,
     .properties = CountProperties,
     .anyTypes = AllRigTypes,
     .anyAcceptsArrays = true,
     .isSinglePerDocument = false,
     .displayName = "Select",
     .category = "Execution",
     .keywords = "Choose Pick Index",
     .tooltip = "Returns the value at Index. Only that input is computed. "
                "An index outside the range returns the first value."},
    {.kind = Kind::GetVariable,
     .key = ControlRigGetVariableNodeKey,
     .pins = {},
     .describePins = &DescribeGetVariablePins,
     .properties = VariableProperties,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "Get Variable",
     .category = "Variables",
     .keywords = "Read",
     .tooltip = "Reads a variable at the time the value is used."},
    {.kind = Kind::SetVariable,
     .key = ControlRigSetVariableNodeKey,
     .pins = SetVariablePins,
     .describePins = &DescribeSetVariablePins,
     .properties = VariableProperties,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "Set Variable",
     .category = "Variables",
     .keywords = "Write Assign Store",
     .tooltip = "Writes a variable. The value stays after the event."},
    {.kind = Kind::Constant,
     .key = ControlRigConstantNodeKey,
     .pins = {},
     .describePins = &DescribeConstantPins,
     .properties = ConstantProperties,
     .anyTypes = {},
     .anyAcceptsArrays = false,
     .isSinglePerDocument = false,
     .displayName = "Constant",
     .category = "Math",
     .keywords = "Value Literal Make",
     .tooltip = "Returns the value written on the pin. Use it to share one value between nodes."},
};

constexpr usize FlowNodeCount = sizeof(FlowNodes) / sizeof(FlowNodes[0]);

constexpr bool AreFlowNodesInOrder() noexcept {
    for (usize index = 0; index < FlowNodeCount; ++index) {
        if (static_cast<usize>(FlowNodes[index].kind) != index) {
            return false;
        }
    }

    return FlowNodeCount == static_cast<usize>(Kind::Constant) + 1;
}

static_assert(AreFlowNodesInOrder(), "flow nodes are listed in the order of their kinds");

} // namespace

Span<const ControlRigFlowNodeType> ControlRigFlowNodes() noexcept {
    return FlowNodes;
}

const ControlRigFlowNodeType& FindControlRigFlowNode(ControlRigFlowKind kind) noexcept {
    const auto index = static_cast<usize>(kind);
    ROCKS_ASSERT(index < FlowNodeCount);
    return FlowNodes[index];
}

} // namespace rocks
