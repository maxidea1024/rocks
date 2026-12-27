#pragma once

#include "AnimationGraphToolsTestEnv.h"

#include <AnimationGraph/AnimationNodePinList.h>
#include <NodeGraph/NodePropertyReader.h>

// 속성에 적은 수만큼 입력을 갖는 시험용 값 노드다(Docs/Design/AnimationGraph 13.3절).
namespace animation_graph_tools_test {

inline void EvaluateSum(AnimationValueContext&, const void*, Span<const AnimationValueSlot> in,
                        Span<AnimationValueSlot> out) noexcept {
    float sum = 0.0f;
    for (const AnimationValueSlot& value : in) {
        sum += value.AsFloat();
    }

    out[0] = AnimationValueSlot::FromFloat(sum);
}

inline constexpr AnimationNodePin SumPins[] = {
    AnimationOutputPin("Result", AnimationPinType::Float),
};

inline constexpr StringView SumInputs[] = {"In0", "In1", "In2"};

// 속성의 intValue만큼 입력을 낸다.
inline Result<void> DescribeSumPins(nodegraph::NodePropertyReader& properties,
                                    AnimationNodePinList& pins) noexcept {
    auto count = properties.ReadInteger("intValue", 0);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (count.Value() < 0 || count.Value() > 3) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (int64 index = 0; index < count.Value(); ++index) {
        if (auto added = pins.Add(AnimationInputPin(SumInputs[index], AnimationPinType::Float));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

inline constexpr StringView SumNodeKey = "Test.Sum";

inline AnimationNodeType SumNode() noexcept {
    AnimationNodeType type;
    type.key = SumNodeKey;
    type.pins = SumPins;
    type.properties = &GeneratedType<AnimationGraphValue>::Schema;
    type.describePins = &DescribeSumPins;
    type.evaluate = &EvaluateSum;
    type.displayName = "Sum";
    type.category = "Test";
    return type;
}

inline Array<uint8> SumInputCount(ToolsEnv& env, int32 count) noexcept {
    AnimationGraphValue value;
    value.intValue = count;
    return env.Save(value);
}

} // namespace animation_graph_tools_test
