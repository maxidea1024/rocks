#include "AnimationBlendDamping.h"

#include <Animation/Blend/AnimationBlend.h>
#include <AnimationRuntime/Blend/AnimationBlendInputSmoother.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {
namespace animation_blend_input_smoother {

// Exponential과 Spring의 시정수는 완화 시간 ÷ e다.
constexpr double EulersNumber = 2.71828182845904523536;

// 지난 입력을 평균하는 방식인지다.
bool UsesRecords(const AnimationBlendAxis& axis) noexcept {
    return axis.smoothingTime > 0.0f && axis.smoothing != AnimationBlendSmoothing::Exponential &&
           axis.smoothing != AnimationBlendSmoothing::Spring;
}

// 완화 시간의 비율 age(0 = 지금, 1 = 완화 시간만큼 전)에 있는 입력의 가중이다
// (UE FFIRFilterTimeBased::GetInterpolationCoefficient).
double RecordWeight(AnimationBlendSmoothing smoothing, double age) noexcept {
    switch (smoothing) {
    case AnimationBlendSmoothing::Average:
        return 1.0;
    case AnimationBlendSmoothing::Linear:
        return 1.0 - age;
    case AnimationBlendSmoothing::Cubic:
        return 1.0 - age * age * age;
    case AnimationBlendSmoothing::EaseInOut:
        return 1.0 - 4.0 * math::Square(age - 0.5);
    case AnimationBlendSmoothing::Exponential:
    case AnimationBlendSmoothing::Spring:
        break;
    }

    return 0.0;
}

// maxSpeed가 있으면 한 번의 변화량을 자른다.
double LimitStep(double from, double to, double maxSpeed, double deltaSeconds) noexcept {
    if (maxSpeed <= 0.0) {
        return to;
    }

    const double step = maxSpeed * deltaSeconds;
    return math::Clamp(to, from - step, from + step);
}

// 스프링의 결과를 축 범위로 자르고, 자른 쪽으로 가던 속도를 없앤다.
void ClampSpring(const AnimationBlendAxis& axis, double& value, double& rate) noexcept {
    const double min = static_cast<double>(axis.min);
    const double max = static_cast<double>(axis.max);
    if (value > max) {
        value = max;
        rate = math::Min(rate, 0.0);
    } else if (value < min) {
        value = min;
        rate = math::Max(rate, 0.0);
    }
}

} // namespace animation_blend_input_smoother

AnimationBlendInputSmoother::AnimationBlendInputSmoother(Allocator& allocator) noexcept
    : axes_{AxisState(allocator), AxisState(allocator)} {
}

Result<void> AnimationBlendInputSmoother::Initialize(Span<const AnimationBlendAxis> axes) noexcept {
    using namespace animation_blend_input_smoother;
    ROCKS_ASSERT(!axes.IsEmpty() && axes.Size() <= AnimationBlendMaxAxes);
    Allocator& allocator = axes_[0].records.GetAllocator();
    Array<Record> records[AnimationBlendMaxAxes] = {Array<Record>(allocator),
                                                    Array<Record>(allocator)};
    for (usize at = 0; at < axes.Size(); ++at) {
        if (!UsesRecords(axes[at])) {
            continue;
        }

        if (auto sized = records[at].TryResize(AnimationBlendMaxInputRecords); !sized) {
            return sized;
        }
    }

    for (usize at = 0; at < AnimationBlendMaxAxes; ++at) {
        axes_[at].records = Move(records[at]);
    }

    axisCount_ = static_cast<uint32>(axes.Size());
    Reset();
    return Result<void>::Success();
}

void AnimationBlendInputSmoother::Reset() noexcept {
    for (AxisState& state : axes_) {
        state.recordCount = 0;
        state.lastRecord = 0;
        state.time = 0.0;
        state.value = 0.0;
        state.rate = 0.0;
    }

    started_ = false;
}

Vec2d AnimationBlendInputSmoother::Advance(Span<const AnimationBlendAxis> axes, Vec2d input,
                                           double deltaSeconds) noexcept {
    using namespace animation_blend_input_smoother;
    ROCKS_ASSERT(axes.Size() == axisCount_ && axisCount_ > 0);
    ROCKS_ASSERT(math::IsFinite(input.x) && math::IsFinite(input.y));
    ROCKS_ASSERT(math::IsFinite(deltaSeconds) && deltaSeconds >= 0.0);
    double values[AnimationBlendMaxAxes] = {input.x, input.y};
    const bool advances = deltaSeconds > animation_blend_detail::SmoothingMinDeltaSeconds;
    for (uint32 at = 0; at < axisCount_; ++at) {
        AxisState& state = axes_[at];
        if (axes[at].smoothingTime <= 0.0f) {
            continue;
        }

        if (!started_) {
            state.value = values[at];
        }

        values[at] =
            advances ? AdvanceAxis(axes[at], state, values[at], deltaSeconds) : state.value;
    }

    started_ = started_ || advances;
    return Vec2d(values[0], axisCount_ > 1 ? values[1] : 0.0);
}

double AnimationBlendInputSmoother::AdvanceAxis(const AnimationBlendAxis& axis, AxisState& state,
                                                double input, double deltaSeconds) noexcept {
    using namespace animation_blend_input_smoother;
    if (axis.wrapInput) {
        MoveNearInput(axis, state, input);
    }

    state.time += deltaSeconds;
    if (UsesRecords(axis)) {
        state.value = AverageRecords(axis, state, input);
        return state.value;
    }

    const double smoothingTime = static_cast<double>(axis.smoothingTime) / EulersNumber;
    const double maxSpeed = static_cast<double>(axis.maxSpeed);
    const double from = state.value;
    if (axis.smoothing == AnimationBlendSmoothing::Exponential) {
        const double to =
            animation_blend_detail::SmoothExponentially(from, input, deltaSeconds, smoothingTime);
        state.value = LimitStep(from, to, maxSpeed, deltaSeconds);
        return state.value;
    }

    const animation_blend_detail::DampedValue to = animation_blend_detail::SmoothWithSpring(
        {from, state.rate}, input, deltaSeconds, smoothingTime,
        static_cast<double>(axis.dampingRatio));
    state.value = LimitStep(from, to.value, maxSpeed, deltaSeconds);
    state.rate = maxSpeed > 0.0 ? math::Clamp(to.rate, -maxSpeed, maxSpeed) : to.rate;
    if (!axis.wrapInput) {
        ClampSpring(axis, state.value, state.rate);
    }

    return state.value;
}

// 감싸는 축의 상태를 범위의 정수 배만큼 옮겨 input에서 범위의 절반 안에 둔다. 가까운 쪽으로 돈다.
void AnimationBlendInputSmoother::MoveNearInput(const AnimationBlendAxis& axis, AxisState& state,
                                                double input) noexcept {
    const double range = static_cast<double>(axis.max) - static_cast<double>(axis.min);
    const double half = range * 0.5;
    double offset = state.value - input;
    if (offset >= -half && offset <= half) {
        return;
    }

    offset = math::Fmod(offset, range);
    if (offset > half) {
        offset -= range;
    } else if (offset < -half) {
        offset += range;
    }

    const double moved = input + offset;
    for (usize at = 0; at < state.recordCount; ++at) {
        Record& record = state.records[at];
        record.valueSum += static_cast<double>(record.count) * (moved - state.value);
    }

    state.value = moved;
}

// input을 기록하고 완화 시간 안의 기록을 가중 평균한다.
double AnimationBlendInputSmoother::AverageRecords(const AnimationBlendAxis& axis, AxisState& state,
                                                   double input) noexcept {
    using namespace animation_blend_input_smoother;
    const double window = static_cast<double>(axis.smoothingTime);
    // 마지막 기록에서 이보다 짧은 시간이 지났으면 그 기록에 합친다. 그래서 자리를 다 써도 완화
    // 시간을 모두 담는다. 완화 시간 안에 기록이 하나뿐이면 합치지 않는다. 합치면 EaseInOut에서
    // 시작 입력의 가중이 사라진다. 이때 기록 하나가 간격 없이 더 들어가므로 자리를 하나 남긴다.
    const double spacing = window / static_cast<double>(AnimationBlendMaxInputRecords - 2);
    const usize previous =
        (state.lastRecord + AnimationBlendMaxInputRecords - 1) % AnimationBlendMaxInputRecords;
    if (state.recordCount > 1 && state.time - state.records[previous].firstTime <= window &&
        state.time - state.records[state.lastRecord].firstTime < spacing) {
        Record& last = state.records[state.lastRecord];
        last.timeSum += state.time;
        last.valueSum += input;
        ++last.count;
    } else {
        state.lastRecord =
            state.recordCount == 0 ? 0 : (state.lastRecord + 1) % AnimationBlendMaxInputRecords;
        state.recordCount = math::Min(state.recordCount + 1, AnimationBlendMaxInputRecords);
        state.records[state.lastRecord] = Record{state.time, state.time, input, 1};
    }

    double weightSum = 0.0;
    double valueSum = 0.0;
    for (usize at = 0; at < state.recordCount; ++at) {
        const Record& record = state.records[at];
        const double count = static_cast<double>(record.count);
        const double elapsed = math::Max(state.time - record.timeSum / count, 0.0);
        if (elapsed > window) {
            continue;
        }

        const double weight = RecordWeight(axis.smoothing, elapsed / window);
        weightSum += weight * count;
        valueSum += weight * record.valueSum;
    }

    // EaseInOut은 가장 새 기록의 가중이 0이라 기록이 하나면 합이 0이다.
    return weightSum > 0.0 ? valueSum / weightSum : input;
}

} // namespace rocks
