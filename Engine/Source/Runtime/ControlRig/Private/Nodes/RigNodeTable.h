#pragma once

#include <ControlRig/RigNodeContext.h>
#include <ControlRig/RigNodeType.h>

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

} // namespace rocks::rig_nodes
