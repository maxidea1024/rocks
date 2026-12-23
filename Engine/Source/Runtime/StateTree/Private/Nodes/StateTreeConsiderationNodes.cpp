#include "StateTreeValueConsideration.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Curves/TangentCurve.h>
#include <StateTree/Considerations/StateTreeConstantConsideration.h>
#include <StateTree/Considerations/StateTreeConstantConsiderationInstanceData.generated.h>
#include <StateTree/Considerations/StateTreeFloatInputConsideration.h>
#include <StateTree/Considerations/StateTreeFloatInputConsiderationInstanceData.generated.h>

// 표준 consideration이다(UE StateTreeCommonConsiderations.cpp — Docs/Design/StateTree 11.4절).
namespace rocks {

namespace {

// value가 구간의 어디쯤인지다(UE TInterval::GetRangePct — 구간 밖은 [0, 1] 밖이다). 뒤집힌 구간은
// 0이고, 폭이 없는 구간은 끝에 닿았는지만 본다.
float RangeRatio(const Interval<float>& interval, float value) noexcept {
    // 끝이 NaN이어도 0이다.
    if (!(interval.min <= interval.max)) {
        return 0.0f;
    }

    const float size = interval.Size();
    if (math::IsNearlyZero(size, math::SmallNumber<float>)) {
        return value >= interval.max ? 1.0f : 0.0f;
    }

    return (value - interval.min) / size;
}

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeConstantConsideration::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    return MakeStateTreeValueConsideration<StateTreeConstantConsiderationInstanceData>(
        context, [](const StateTreeConstantConsiderationInstanceData& data) noexcept {
            return data.constant;
        });
}

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeFloatInputConsideration::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    TangentCurve curve(context.NodeAllocator());
    if (auto copied = responseCurve.TryFlattenInto(context.Assets(), context.Access(), curve);
        !copied) {
        return Result<UniquePtr<StateTreeRuntimeNode>>::Failure(copied.Error());
    }

    return MakeStateTreeValueConsideration<StateTreeFloatInputConsiderationInstanceData>(
        context,
        [curve = Move(curve)](const StateTreeFloatInputConsiderationInstanceData& data) noexcept {
            const float ratio = math::Clamp(RangeRatio(data.interval, data.input), 0.0f, 1.0f);
            return curve.KeyCount() != 0 ? curve.Evaluate(ratio) : ratio;
        });
}

StateTreeInstanceDefaults StateTreeConstantConsideration::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

StateTreeInstanceDefaults StateTreeFloatInputConsideration::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

} // namespace rocks
