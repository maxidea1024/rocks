#pragma once

#include <AnimationGraph/AnimationNodeType.h>
#include <AnimationGraph/AnimationValueContext.h>

// 엔진 노드의 서술을 줄이는 도우미다.
namespace rocks::animation_nodes {

using ValueInputs = Span<const AnimationValueSlot>;
using ValueOutputs = Span<AnimationValueSlot>;

constexpr AnimationNodeType ValueNode(StringView key, StringView displayName, StringView category,
                                      Span<const AnimationNodePin> pins, AnimationValueFn evaluate,
                                      StringView tooltip = {}) noexcept {
    AnimationNodeType type;
    type.key = key;
    type.kind = AnimationNodeKind::Value;
    type.pins = pins;
    type.evaluate = evaluate;
    type.displayName = displayName;
    type.category = category;
    type.tooltip = tooltip;
    return type;
}

} // namespace rocks::animation_nodes
