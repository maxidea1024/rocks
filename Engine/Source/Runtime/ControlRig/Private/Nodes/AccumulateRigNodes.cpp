#include "BuiltInRigNodes.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigSpatialMath.h"
#include "RigTimedValue.h"

#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>

// 값을 쌓거나 앞 실행의 값과 견주는 노드다(Docs/Design/ControlRig 14.3절).
namespace rocks::rig_nodes {

namespace accumulate_rig_nodes_file {

namespace {

using Type = RigValueType;
using Role = RigTimedRole;

constexpr Type NumberTypes[] = {Type::Float, Type::Vec2, Type::Vec3};
constexpr Type TimedTypes[] = {Type::Float, Type::Vec2, Type::Vec3, Type::Quaternion,
                               Type::Transform};

constexpr RigNodePin PerSecondPin = Labeled(RigInputPin("PerSecond", Type::Bool), "Per Second");
constexpr RigNodePin AccumulatePins[] = {AnyInputPin("Increment"), AnyInputPin("Start"),
                                         PerSecondPin, AnyResultPin};
constexpr RigNodePin MultiplyPins[] = {RigAnyFactorPin("Factor"), RigAnyFactorPin("Start"),
                                       PerSecondPin, RigInputPin("Before", Type::Bool),
                                       AnyResultPin};
constexpr RigNodePin BlendPins[] = {AnyInputPin("Target"), AnyInputPin("Start"),
                                    RigInputPin("Blend", Type::Float, 1.0), PerSecondPin,
                                    AnyResultPin};
constexpr RigNodePin RangePins[] = {AnyInputPin("Value"),
                                    RigAnyPin("Minimum", RigPinDirection::Output),
                                    RigAnyPin("Maximum", RigPinDirection::Output)};
constexpr RigNodePin DeltaPins[] = {AnyInputPin("Value"),
                                    RigAnyPin("Delta", RigPinDirection::Output),
                                    RigAnyPin("Previous", RigPinDirection::Output)};

struct AccumulateState {
    Transform3d value;
    // 처음 실행이 틀린 입력으로 끝나면 다음 실행이 Start에서 시작한다.
    bool hasStarted;
};

struct RangeState {
    Vec3d minimum;
    Vec3d maximum;
    bool hasStarted;
};

// 쌓는 세 노드가 함께 하는 일이다. next(실행의 시간, 앞의 값)는 새 값이다.
template <typename Next>
void Accumulate(RigNodeContext& context, const RigValueView& startPin, Role role,
                const RigValueSlot& output, Next next) noexcept {
    AccumulateState& state = context.State<AccumulateState>();
    Transform3d start;
    if (!ReadTimed(context, startPin, role, start)) {
        return;
    }

    if (!state.hasStarted) {
        state.value = start;
        state.hasStarted = true;
    } else if (context.DeltaSeconds() > 0.0 &&
               !KeepTimed(context, next(context.DeltaSeconds(), state.value), state.value)) {
        return;
    }

    WriteTimed(context, state.value, role, output);
}

void EvaluateAccumulate(RigNodeContext& context, const void*, Inputs inputs,
                        Outputs outputs) noexcept {
    Transform3d increment;
    if (!ReadTimed(context, inputs[0], Role::Amount, increment)) {
        return;
    }

    const bool isPerSecond = inputs[2].Get<bool>();
    Accumulate(context, inputs[1], Role::Amount, outputs[0],
               [&](double seconds, const Transform3d& value) noexcept {
                   Transform3d next = value;
                   next.translation += increment.translation * (isPerSecond ? seconds : 1.0);
                   return next;
               });
}

// 이동, 회전, 크기를 따로 나아가게 한다. 함께 거듭제곱하면 나선이 되어 프레임을 나누는 방법에 따라
// 달라진다.
Transform3d MultiplyOverTime(const Transform3d& value, const Transform3d& factor, bool isBefore,
                             double seconds) noexcept {
    const Quatd turn = ScaledRotation(factor.rotation, seconds);
    return Transform3d(
        NormalizedRigRotation(isBefore ? value.rotation * turn : turn * value.rotation),
        value.translation + factor.translation * seconds,
        value.scale * Vec3d(platform::PlatformMath::Pow(factor.scale.x, seconds),
                            platform::PlatformMath::Pow(factor.scale.y, seconds),
                            platform::PlatformMath::Pow(factor.scale.z, seconds)));
}

void EvaluateMultiply(RigNodeContext& context, const void*, Inputs inputs,
                      Outputs outputs) noexcept {
    Transform3d factor;
    if (!ReadTimed(context, inputs[0], Role::Factor, factor)) {
        return;
    }

    const bool isPerSecond = inputs[2].Get<bool>();
    const bool isBefore = inputs[3].Get<bool>();
    if (isPerSecond && factor.scale.MinComponent() < 0.0) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    Accumulate(context, inputs[1], Role::Factor, outputs[0],
               [&](double seconds, const Transform3d& value) noexcept {
                   if (isPerSecond) {
                       return MultiplyOverTime(value, factor, isBefore, seconds);
                   }

                   return isBefore ? PlacedIn(factor, value) : PlacedIn(value, factor);
               });
}

void EvaluateBlend(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    Transform3d target;
    double blend = 0.0;
    if (!ReadTimed(context, inputs[0], Role::Amount, target) ||
        !ReadFinite(context, inputs[2], blend)) {
        return;
    }

    // 음수면 목표에서 멀어지며 커진다.
    if (blend < 0.0) {
        context.Fail(RigNodeError::InvalidValue);
        return;
    }

    const bool isPerSecond = inputs[3].Get<bool>();
    Accumulate(context, inputs[1], Role::Amount, outputs[0],
               [&](double seconds, const Transform3d& value) noexcept {
                   const double ratio = isPerSecond
                                            ? 1.0 - platform::PlatformMath::Exp(-blend * seconds)
                                            : math::Min(blend, 1.0);
                   return MixTimed(value, target, ratio);
               });
}

void EvaluateRange(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    RangeState& state = context.State<RangeState>();
    Transform3d value;
    if (!ReadTimed(context, inputs[0], Role::Amount, value)) {
        return;
    }

    if (!state.hasStarted) {
        state = RangeState{value.translation, value.translation, true};
    } else if (context.DeltaSeconds() > 0.0) {
        state.minimum = ComponentMin(state.minimum, value.translation);
        state.maximum = ComponentMax(state.maximum, value.translation);
    }

    WriteTimed(context, Transform3d(Quatd(), state.minimum, Vec3d::One()), Role::Amount,
               outputs[0]);
    WriteTimed(context, Transform3d(Quatd(), state.maximum, Vec3d::One()), Role::Amount,
               outputs[1]);
}

void EvaluateDelta(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    AccumulateState& state = context.State<AccumulateState>();
    Transform3d value;
    if (!ReadTimed(context, inputs[0], Role::Amount, value)) {
        return;
    }

    if (!state.hasStarted) {
        state = AccumulateState{value, true};
    }

    WriteTimed(context, state.value, Role::Amount, outputs[1]);
    if (context.DeltaSeconds() <= 0.0 || context.IsFirstRun()) {
        // 멈춰 있으면 달라진 것이 없다. 멈춘 동안 바뀐 것은 다시 흐를 때 한 번에 나온다.
        WriteTimed(context, Transform3d(), Role::Amount, outputs[0]);
        return;
    }

    WriteTimed(context, RelativeTo(value, state.value), Role::Amount, outputs[0]);
    state.value = value;
}

constexpr StringView Category = "Simulation|Accumulate";

template <typename State>
constexpr RigNodeType Following(StringView key, StringView displayName, Span<const RigNodePin> pins,
                                Span<const RigValueType> types, RigEvaluateFn evaluate,
                                StringView keywords, StringView tooltip) noexcept {
    return WithState<State>(ChangingOverTime(PureAnyNode(key, displayName, Category, pins, types,
                                                         evaluate, keywords, tooltip)),
                            RigStateUse::Continuous);
}

constexpr RigNodeType Nodes[] = {
    Following<AccumulateState>(
        "Rig.Accumulate", "Accumulate", AccumulatePins, NumberTypes, &EvaluateAccumulate,
        "Add Sum Integrate Total Count",
        "Starts at Start and adds Increment on every update. Turn on Per Second to add it at the "
        "same speed at any frame rate."),
    Following<AccumulateState>(
        "Rig.AccumulateMultiply", "Accumulate Multiply", MultiplyPins, TimedTypes,
        &EvaluateMultiply, "Scale Power Spin Rotate Grow Decay",
        "Starts at Start and multiplies by Factor on every update. Turn on Per Second to apply "
        "Factor once per second at any frame rate. For rotations and transforms, Before applies "
        "Factor in the axes of the result instead of the axes of its parent."),
    Following<AccumulateState>(
        "Rig.AccumulateBlend", "Accumulate Blend", BlendPins, TimedTypes, &EvaluateBlend,
        "Lerp Smooth Follow Ease",
        "Starts at Start and moves toward Target by the ratio Blend on every update. Turn on Per "
        "Second to follow at the same speed at any frame rate."),
    Following<RangeState>("Rig.AccumulateRange", "Accumulate Range", RangePins, NumberTypes,
                          &EvaluateRange, "Minimum Maximum Bounds Extent",
                          "Returns the smallest and the largest value so far, per component."),
    Following<AccumulateState>(
        "Rig.DeltaFromPrevious", "Delta From Previous", DeltaPins, TimedTypes, &EvaluateDelta,
        "Difference Change Velocity Last Frame",
        "Returns how much the value changed since the previous update. Divide by Delta Seconds to "
        "get a speed. Rotations and transforms are relative to the previous value."),
};

} // namespace

} // namespace accumulate_rig_nodes_file

Span<const RigNodeType> AccumulateNodes() noexcept {
    return accumulate_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
