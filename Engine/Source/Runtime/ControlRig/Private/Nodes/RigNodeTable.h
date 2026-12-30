#pragma once

#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigNodeType.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 엔진 노드의 서술을 줄이는 도우미다.
namespace rocks::rig_nodes {

using Inputs = Span<const RigValueView>;
using Outputs = Span<const RigValueSlot>;

inline constexpr RigNodePin AnyResultPin = RigAnyPin("Result", RigPinDirection::Output);

constexpr RigNodePin AnyInputPin(StringView key) noexcept {
    return RigAnyPin(key, RigPinDirection::Input);
}

// 화면에 보이는 이름이 key와 다른 핀이다. 단위를 적는 데 쓴다.
constexpr RigNodePin Labeled(RigNodePin pin, StringView displayName) noexcept {
    pin.displayName = displayName;
    return pin;
}

// describePins가 핀 여럿을 차례로 더한다.
inline Result<void> AddPins(RigNodePinList& pins, Span<const RigNodePin> added) noexcept {
    for (const RigNodePin& pin : added) {
        if (auto result = pins.Add(pin); !result) {
            return result;
        }
    }

    return Result<void>::Success();
}

constexpr RigNodeType PureNode(StringView key, StringView displayName, StringView category,
                               Span<const RigNodePin> pins, RigEvaluateFn evaluate,
                               StringView keywords, StringView tooltip) noexcept {
    RigNodeType type;
    type.key = key;
    type.pins = pins;
    type.evaluate = evaluate;
    type.displayName = displayName;
    type.category = category;
    type.keywords = keywords;
    type.tooltip = tooltip;
    return type;
}

// Any 핀이 있는 노드다.
constexpr RigNodeType PureAnyNode(StringView key, StringView displayName, StringView category,
                                  Span<const RigNodePin> pins, Span<const RigValueType> anyTypes,
                                  RigEvaluateFn evaluate, StringView keywords,
                                  StringView tooltip) noexcept {
    RigNodeType type = PureNode(key, displayName, category, pins, evaluate, keywords, tooltip);
    type.anyTypes = anyTypes;
    return type;
}

// 계층을 바꾸는 노드다.
constexpr RigNodeType ExecutionNode(StringView key, StringView displayName, StringView category,
                                    Span<const RigNodePin> pins, RigExecuteFn execute,
                                    StringView keywords, StringView tooltip) noexcept {
    RigNodeType type = PureNode(key, displayName, category, pins, nullptr, keywords, tooltip);
    type.kind = RigNodeKind::Execution;
    type.execute = execute;
    return type;
}

// 속성에 따라 핀이 달라지는 노드로 바꾼다.
constexpr RigNodeType WithProperties(RigNodeType type, RigPropertiesSchemaFn properties,
                                     RigDescribePinsFn describePins) noexcept {
    type.properties = properties;
    type.describePins = describePins;
    return type;
}

// 시간이나 World의 자리를 읽는 노드로 바꾼다.
constexpr RigNodeType ChangingOverTime(RigNodeType type) noexcept {
    type.changesOverTime = true;
    return type;
}

// 상태를 갖는 노드로 바꾼다.
template <typename T>
constexpr RigNodeType WithState(RigNodeType type, RigStateUse use) noexcept {
    type.stateSize = sizeof(T);
    type.stateAlign = alignof(T);
    type.stateUse = use;
    return type;
}

// 속성을 설정으로 읽는 노드로 바꾼다.
template <typename T, Result<void> (*Read)(RigSettingsReader&, T&) noexcept>
constexpr RigNodeType WithSettings(RigNodeType type) noexcept {
    type.settingsSize = sizeof(T);
    type.settingsAlign = alignof(T);
    type.readSettings = &ReadRigSettings<T, Read>;
    return type;
}

} // namespace rocks::rig_nodes
