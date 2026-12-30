#include "BuiltInRigNodes.h"
#include "RigFixedSteps.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigSpatialMath.h"
#include "RigSpringMotion.h"
#include "RigTimedValue.h"

#include <ControlRig/RigAlphaInterpolateProperties.generated.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRig/RigSpringInterpolateProperties.generated.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>

// 목표를 뒤늦게 따라가는 노드다(Docs/Design/ControlRig 14.3절).
namespace rocks::rig_nodes {

namespace follow_rig_nodes_file {

namespace {

using Type = RigValueType;
using Role = RigTimedRole;

constexpr Type DampTypes[] = {Type::Float, Type::Vec3, Type::Quaternion};
constexpr Type LinearTypes[] = {Type::Float, Type::Vec3};

constexpr RigNodePin DampPins[] = {
    AnyInputPin("Target"),
    Labeled(RigInputPin("SmoothingSeconds", Type::Float, 0.2), "Smoothing Seconds"),
    AnyResultPin,
};

struct DampState {
    Transform3d value;
    bool hasStarted;
};

void EvaluateDamp(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    DampState& state = context.State<DampState>();
    Transform3d target;
    double seconds = 0.0;
    if (!ReadTimed(context, inputs[0], Role::Amount, target) ||
        !ReadFinite(context, inputs[1], seconds)) {
        return;
    }

    if (!state.hasStarted) {
        state = DampState{target, true};
    } else if (context.DeltaSeconds() > 0.0) {
        const double ratio =
            seconds > 0.0 ? 1.0 - platform::PlatformMath::Exp(-context.DeltaSeconds() / seconds)
                          : 1.0;
        if (!KeepTimed(context, MixTimed(state.value, target, ratio), state.value)) {
            return;
        }
    }

    WriteTimed(context, state.value, Role::Amount, outputs[0]);
}

constexpr RigNodePin StrengthPin = RigInputPin("Strength", Type::Float, 4.0);
constexpr RigNodePin DampingPin = RigInputPin("Damping", Type::Float, 1.0);
constexpr RigNodePin TargetVelocityPin =
    Labeled(RigInputPin("TargetVelocity", Type::Float), "Target Velocity Amount");

struct SpringSettings {
    bool usesCurrent = false;
};

Result<void> ReadSpringProperties(nodegraph::NodePropertyReader& properties,
                                  SpringSettings& out) noexcept {
    return RigPropertyFields(properties).Bool("usesCurrent", out.usesCurrent).Finish();
}

Result<void> ReadSpring(RigSettingsReader& reader, SpringSettings& out) noexcept {
    return ReadSpringProperties(reader.Properties(), out);
}

// 두 스프링 노드의 핀이다. 회전이면 힘과 속도가 축마다의 도다.
template <bool IsRotation>
Result<void> DescribeSpring(nodegraph::NodePropertyReader& properties,
                            RigNodePinList& pins) noexcept {
    SpringSettings chosen;
    if (auto read = ReadSpringProperties(properties, chosen); !read) {
        return read;
    }

    if (chosen.usesCurrent) {
        const RigNodePin current =
            IsRotation ? RigInputPin("Current", Type::Quaternion) : AnyInputPin("Current");
        if (auto added = pins.Add(current); !added) {
            return added;
        }
    }

    const RigNodePin rest[] = {
        StrengthPin,
        DampingPin,
        IsRotation ? Labeled(RigInputPin("Force", Type::Vec3), "Force (deg/s²)")
                   : AnyInputPin("Force"),
        TargetVelocityPin,
        IsRotation ? RigOutputPin("Result", Type::Quaternion) : AnyResultPin,
        IsRotation ? Labeled(RigOutputPin("Velocity", Type::Vec3), "Velocity (deg/s)")
                   : RigAnyPin("Velocity", RigPinDirection::Output),
    };
    return AddPins(pins, rest);
}

constexpr RigNodePin SpringPins[] = {AnyInputPin("Target")};
constexpr RigNodePin SpringRotationPins[] = {RigInputPin("Target", Type::Quaternion)};

// 두 스프링 노드가 읽는 것이다.
struct SpringInput {
    Transform3d target;
    Transform3d current;
    Transform3d force;
    double strength = 0.0;
    double damping = 0.0;
    double targetVelocity = 0.0;
};

bool ReadSpringInput(RigNodeContext& context, bool usesCurrent, Inputs inputs,
                     SpringInput& out) noexcept {
    const uint32 next = usesCurrent ? 2 : 1;
    if (!ReadTimed(context, inputs[0], Role::Amount, out.target) ||
        (usesCurrent && !ReadTimed(context, inputs[1], Role::Amount, out.current)) ||
        !ReadFinite(context, inputs[next], out.strength) ||
        !ReadFinite(context, inputs[next + 1], out.damping) ||
        !ReadTimed(context, inputs[next + 2], Role::Amount, out.force) ||
        !ReadFinite(context, inputs[next + 3], out.targetVelocity)) {
        return false;
    }

    out.targetVelocity = math::Clamp(out.targetVelocity, 0.0, 1.0);
    return true;
}

struct SpringState {
    Vec3d place;
    Vec3d velocity;
    // 앞 실행의 목표다.
    Vec3d target;
    bool hasStarted;
};

void WriteLinear(RigNodeContext& context, const Vec3d& value, const RigValueSlot& output) noexcept {
    WriteTimed(context, Transform3d(Quatd::Identity(), value, Vec3d::One()), Role::Amount, output);
}

void EvaluateSpring(RigNodeContext& context, const void* settings, Inputs inputs,
                    Outputs outputs) noexcept {
    const bool usesCurrent = static_cast<const SpringSettings*>(settings)->usesCurrent;
    SpringState& state = context.State<SpringState>();
    SpringInput input;
    if (!ReadSpringInput(context, usesCurrent, inputs, input)) {
        return;
    }

    const Vec3d& target = input.target.translation;
    const double seconds = context.DeltaSeconds();
    SpringState next = state;
    if (!next.hasStarted) {
        next = SpringState{target, Vec3d(), target, true};
    }

    next.place = usesCurrent ? input.current.translation : next.place;
    if (state.hasStarted && seconds > 0.0) {
        const Vec3d targetVelocity = (target - next.target) * (input.targetVelocity / seconds);
        RigSpringMotion(input.strength, input.damping)
            .Advance(next.place, next.velocity, target, input.force.translation, targetVelocity,
                     seconds);
        next.target = target;
    }

    if (!next.place.IsFinite() || !next.velocity.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    state = next;
    WriteLinear(context, state.place, outputs[0]);
    WriteLinear(context, state.velocity, outputs[1]);
}

struct SpringRotationState {
    // 앞 걸음의 것과 마지막 걸음의 것이다. 속도는 도는 값의 축을 기준으로 한 라디안이다.
    Quatd turnBefore;
    Quatd turn;
    Vec3d velocityBefore;
    Vec3d velocity;
    // 앞 실행의 목표다.
    Quatd target;
    // 아직 풀지 않은 시간(초)이다.
    double remaining;
    bool hasStarted;
};

// 회전을 축 × 각(라디안)으로 적은 것이다. 짧은 쪽이다.
Vec3d TurnVector(const Quatd& rotation) noexcept {
    Vec3d axis;
    double angle = 0.0;
    SplitRotation(rotation, axis, angle);
    return axis * angle;
}

Quatd TurnFromVector(const Vec3d& vector) noexcept {
    const double angle = vector.Length();
    return angle > 0.0 ? RotationAround(vector / angle, angle) : Quatd::Identity();
}

// 목표에서 벗어난 만큼을 벡터로 보고 스프링의 식으로 푼 뒤, 움직인 만큼을 값의 축에서 돌린다.
void StepSpringRotation(const RigSpringMotion& spring, const Quatd& target, const Vec3d& force,
                        const Vec3d& targetVelocity, double seconds,
                        SpringRotationState& state) noexcept {
    const Vec3d start = TurnVector(target.Conjugate() * state.turn);
    Vec3d end = start;
    state.turnBefore = state.turn;
    state.velocityBefore = state.velocity;
    spring.Advance(end, state.velocity, Vec3d(), force, targetVelocity, seconds);
    state.turn = NormalizedRigRotation(state.turn * TurnFromVector(end - start));
}

void EvaluateSpringRotation(RigNodeContext& context, const void* settings, Inputs inputs,
                            Outputs outputs) noexcept {
    const bool usesCurrent = static_cast<const SpringSettings*>(settings)->usesCurrent;
    SpringRotationState& state = context.State<SpringRotationState>();
    SpringInput input;
    if (!ReadSpringInput(context, usesCurrent, inputs, input)) {
        return;
    }

    constexpr double Degree = math::Pi<double> / 180.0;
    const Quatd& target = input.target.rotation;
    const double seconds = context.DeltaSeconds();
    SpringRotationState next = state;
    if (!next.hasStarted) {
        next = SpringRotationState{target, target, Vec3d(), Vec3d(), target, 0.0, true};
    }

    if (usesCurrent) {
        next.turn = input.current.rotation;
        next.turnBefore = next.turn;
    }

    double shownRatio = 1.0;
    if (state.hasStarted) {
        const RigSpringMotion spring(input.strength, input.damping);
        const Vec3d force = input.force.translation * Degree;
        const Vec3d targetVelocity = seconds > 0.0 ? TurnVector(next.target.Conjugate() * target) *
                                                         (input.targetVelocity / seconds)
                                                   : Vec3d();
        if (usesCurrent) {
            // 받은 자리에서 이 프레임이 끝나는 때까지 고르게 나눠 푼다. 넘는 시간은 버린다.
            constexpr double Most = RigStepSeconds * RigStepPlan::MaxSteps;
            const double passed = math::Min(seconds, Most);
            const double count = math::Ceil(passed / RigStepSeconds - NearlyZeroNumber);
            for (double step = 0.0; step < count; step += 1.0) {
                StepSpringRotation(spring, target, force, targetVelocity, passed / count, next);
            }
        } else {
            const RigStepPlan plan = PlanSteps(seconds, next.remaining);
            for (uint32 step = 0; step < plan.count; ++step) {
                StepSpringRotation(spring,
                                   MixedRotation(next.target, target, plan.InputRatio(step)), force,
                                   targetVelocity, RigStepSeconds, next);
            }

            shownRatio = plan.shownRatio;
        }

        next.target = seconds > 0.0 ? target : next.target;
    }

    if (!next.turn.IsFinite() || !next.velocity.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    state = next;
    WriteRotation(context, MixedRotation(state.turnBefore, state.turn, shownRatio), outputs[0]);
    WriteLinear(context, Lerp(state.velocityBefore, state.velocity, shownRatio) / Degree,
                outputs[1]);
}

constexpr RigNodePin VerletPins[] = {
    RigInputPin("Target", Type::Vec3),         RigInputPin("Strength", Type::Float, 64.0),
    RigInputPin("Damping", Type::Float, 0.01), RigInputPin("Blend", Type::Float, 5.0),
    RigInputPin("Force", Type::Vec3),          RigOutputPin("Position", Type::Vec3),
    RigOutputPin("Velocity", Type::Vec3),      RigOutputPin("Acceleration", Type::Vec3),
};

struct VerletPoint {
    Vec3d place;
    Vec3d velocity;
    Vec3d acceleration;
};

struct VerletState {
    VerletPoint before;
    VerletPoint point;
    // 앞 실행의 목표다.
    Vec3d target;
    // 아직 풀지 않은 시간(초)이다.
    double remaining;
    bool hasStarted;
};

struct VerletTuning {
    // 1/60초마다의 값이다. 0에서 1이다.
    double blend;
    double keep;
    double strength;
    Vec3d force;
};

VerletTuning MakeVerletTuning(double strength, double damping, double blend,
                              const Vec3d& force) noexcept {
    VerletTuning tuning;
    tuning.blend = math::Clamp(blend * RigStepSeconds, 0.0, 1.0);
    tuning.keep = math::Clamp(1.0 - damping, 0.0, 1.0);
    // 이보다 세면 걸음마다 목표를 지나쳐 떨고, 두 배부터는 멀어진다.
    const double gain = RigStepSeconds * tuning.blend * tuning.keep;
    const double most = 1.0 + (1.0 - tuning.blend) * tuning.keep;
    constexpr double Least = 1.0e-4;
    tuning.strength = math::Max(strength, Least);
    tuning.strength = tuning.strength * gain > most ? most / gain : tuning.strength;
    tuning.force = force;
    return tuning;
}

void StepVerlet(const VerletTuning& tuning, const Vec3d& target, VerletState& state) noexcept {
    state.before = state.point;
    VerletPoint& point = state.point;
    const Vec3d push = (target - point.place) * tuning.strength + tuning.force;
    const Vec3d velocity = Lerp(point.velocity, push, tuning.blend) * tuning.keep;
    point.acceleration = (velocity - point.velocity) / RigStepSeconds;
    point.velocity = velocity;
    point.place += velocity * RigStepSeconds;
}

void EvaluateVerlet(RigNodeContext& context, const void*, Inputs inputs, Outputs outputs) noexcept {
    VerletState& state = context.State<VerletState>();
    const Vec3d& target = inputs[0].Get<Vec3d>();
    const Vec3d& force = inputs[4].Get<Vec3d>();
    double strength = 0.0;
    double damping = 0.0;
    double blend = 0.0;
    if (!target.IsFinite() || !force.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    if (!ReadFinite(context, inputs[1], strength) || !ReadFinite(context, inputs[2], damping) ||
        !ReadFinite(context, inputs[3], blend)) {
        return;
    }

    VerletState next = state;
    double shownRatio = 1.0;
    if (!next.hasStarted) {
        next.point = VerletPoint{target, Vec3d(), Vec3d()};
        next.before = next.point;
        next.target = target;
        next.hasStarted = true;
    } else {
        const VerletTuning tuning = MakeVerletTuning(strength, damping, blend, force);
        const RigStepPlan plan = PlanSteps(context.DeltaSeconds(), next.remaining);
        for (uint32 step = 0; step < plan.count; ++step) {
            StepVerlet(tuning, Lerp(next.target, target, plan.InputRatio(step)), next);
        }

        shownRatio = plan.shownRatio;
        next.target = context.DeltaSeconds() > 0.0 ? target : next.target;
    }

    if (!next.point.place.IsFinite() || !next.point.velocity.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    state = next;
    WriteVector(context, Lerp(state.before.place, state.point.place, shownRatio), outputs[0]);
    WriteVector(context, Lerp(state.before.velocity, state.point.velocity, shownRatio), outputs[1]);
    WriteVector(context, Lerp(state.before.acceleration, state.point.acceleration, shownRatio),
                outputs[2]);
}

constexpr RigNodePin AlphaPins[] = {AnyInputPin("Value")};
constexpr RigNodePin MapRangePins[] = {
    Labeled(RigInputPin("SourceMinimum", Type::Float), "Source Minimum"),
    Labeled(RigInputPin("SourceMaximum", Type::Float, 1.0), "Source Maximum"),
    Labeled(RigInputPin("TargetMinimum", Type::Float), "Target Minimum"),
    Labeled(RigInputPin("TargetMaximum", Type::Float, 1.0), "Target Maximum"),
};
constexpr RigNodePin ScalePins[] = {RigInputPin("Scale", Type::Float, 1.0),
                                    RigInputPin("Bias", Type::Float)};
constexpr RigNodePin ClampPins[] = {
    Labeled(RigInputPin("ClampMinimum", Type::Float), "Clamp Minimum"),
    Labeled(RigInputPin("ClampMaximum", Type::Float, 1.0), "Clamp Maximum"),
};
constexpr RigNodePin InterpolatePins[] = {
    Labeled(RigInputPin("SpeedUp", Type::Float, 10.0), "Speed Up"),
    Labeled(RigInputPin("SpeedDown", Type::Float, 10.0), "Speed Down"),
};

Result<void> ReadAlphaProperties(nodegraph::NodePropertyReader& properties,
                                 RigAlphaInterpolateProperties& out) noexcept {
    return RigPropertyFields(properties)
        .Bool("mapsRange", out.mapsRange)
        .Bool("clampsResult", out.clampsResult)
        .Bool("interpolatesResult", out.interpolatesResult)
        .Finish();
}

Result<void> ReadAlpha(RigSettingsReader& reader, RigAlphaInterpolateProperties& out) noexcept {
    return ReadAlphaProperties(reader.Properties(), out);
}

Result<void> DescribeAlpha(nodegraph::NodePropertyReader& properties,
                           RigNodePinList& pins) noexcept {
    RigAlphaInterpolateProperties chosen;
    if (auto read = ReadAlphaProperties(properties, chosen); !read) {
        return read;
    }

    const Span<const RigNodePin> none;
    const Span<const RigNodePin> groups[] = {
        chosen.mapsRange ? Span<const RigNodePin>(MapRangePins) : none,
        ScalePins,
        chosen.clampsResult ? Span<const RigNodePin>(ClampPins) : none,
        chosen.interpolatesResult ? Span<const RigNodePin>(InterpolatePins) : none,
    };
    for (const Span<const RigNodePin> group : groups) {
        if (auto added = AddPins(pins, group); !added) {
            return added;
        }
    }

    return pins.Add(AnyResultPin);
}

struct AlphaState {
    Vec3d value;
    bool hasStarted;
};

// 켠 것의 핀 값이다. 끈 것은 값을 바꾸지 않는다.
struct AlphaTuning {
    double sourceMinimum = 0.0;
    double sourceMaximum = 1.0;
    double targetMinimum = 0.0;
    double targetMaximum = 1.0;
    double scale = 1.0;
    double bias = 0.0;
    double clampMinimum = 0.0;
    double clampMaximum = 1.0;
    double speedUp = 0.0;
    double speedDown = 0.0;

    bool Read(RigNodeContext& context, const RigAlphaInterpolateProperties& chosen,
              Inputs inputs) noexcept {
        uint32 pin = 1;
        const auto read = [&](bool isUsed, double& first, double& second) noexcept {
            if (!isUsed) {
                return true;
            }

            pin += 2;
            return ReadFinite(context, inputs[pin - 2], first) &&
                   ReadFinite(context, inputs[pin - 1], second);
        };
        return read(chosen.mapsRange, sourceMinimum, sourceMaximum) &&
               read(chosen.mapsRange, targetMinimum, targetMaximum) && read(true, scale, bias) &&
               read(chosen.clampsResult, clampMinimum, clampMaximum) &&
               read(chosen.interpolatesResult, speedUp, speedDown);
    }

    double Shape(const RigAlphaInterpolateProperties& chosen, double value) const noexcept {
        if (chosen.mapsRange) {
            const double width = sourceMaximum - sourceMinimum;
            // 폭이 없는 범위는 계단이다(UE FMath::GetRangePct와 같다).
            const double ratio = math::Abs(width) > NearlyZeroNumber
                                     ? (value - sourceMinimum) / width
                                     : (value >= sourceMaximum ? 1.0 : 0.0);
            value = math::Lerp(targetMinimum, targetMaximum, ratio);
        }

        value = value * scale + bias;
        return chosen.clampsResult ? math::Max(math::Min(value, clampMaximum), clampMinimum)
                                   : value;
    }

    // 커질 때와 작아질 때의 속도가 다르다. 0 이하면 바로 간다.
    double Follow(double from, double to, double seconds) const noexcept {
        const double speed = to >= from ? speedUp : speedDown;
        return speed > 0.0
                   ? math::Lerp(from, to, 1.0 - platform::PlatformMath::Exp(-speed * seconds))
                   : to;
    }
};

void EvaluateAlpha(RigNodeContext& context, const void* settings, Inputs inputs,
                   Outputs outputs) noexcept {
    const auto& chosen = *static_cast<const RigAlphaInterpolateProperties*>(settings);
    AlphaState& state = context.State<AlphaState>();
    Transform3d given;
    AlphaTuning tuning;
    if (!ReadTimed(context, inputs[0], Role::Amount, given) ||
        !tuning.Read(context, chosen, inputs)) {
        return;
    }

    const Vec3d& value = given.translation;
    Vec3d next(tuning.Shape(chosen, value.x), tuning.Shape(chosen, value.y),
               tuning.Shape(chosen, value.z));
    if (chosen.interpolatesResult && state.hasStarted) {
        const double seconds = context.DeltaSeconds();
        const Vec3d& last = state.value;
        next = seconds > 0.0 ? Vec3d(tuning.Follow(last.x, next.x, seconds),
                                     tuning.Follow(last.y, next.y, seconds),
                                     tuning.Follow(last.z, next.z, seconds))
                             : last;
    }

    if (!next.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    state = AlphaState{next, true};
    WriteLinear(context, next, outputs[0]);
}

constexpr StringView Category = "Simulation|Follow";

constexpr RigNodeType Nodes[] = {
    WithState<DampState>(
        ChangingOverTime(PureAnyNode("Rig.Damp", "Damp", Category, DampPins, DampTypes,
                                     &EvaluateDamp, "Smooth Follow Exponential Lag Ease",
                                     "Follows Target smoothly, quickly at first and slower as it "
                                     "gets near. Smoothing Seconds is the time in which about 63% "
                                     "of the distance is covered.")),
        RigStateUse::Continuous),
    WithState<SpringState>(
        WithSettings<SpringSettings, &ReadSpring>(WithProperties(
            ChangingOverTime(PureAnyNode(
                "Rig.SpringInterpolate", "Spring Interpolate", Category, SpringPins, LinearTypes,
                &EvaluateSpring, "Spring Interp Damper Bounce Overshoot Critical Follow",
                "Pulls the result toward Target with a spring. Strength is how many times per "
                "second it swings without damping. Damping 1 reaches the target as fast as "
                "possible without overshooting, and lower values bounce.")),
            &GeneratedType<RigSpringInterpolateProperties>::Schema, &DescribeSpring<false>)),
        RigStateUse::Continuous),
    WithState<SpringRotationState>(
        WithSettings<SpringSettings, &ReadSpring>(WithProperties(
            ChangingOverTime(
                PureNode("Rig.SpringRotation", "Spring Rotation", Category, SpringRotationPins,
                         &EvaluateSpringRotation, "Spring Interp Quaternion Damper Bounce Follow",
                         "Turns the result toward Target with a spring, the shorter way. Force and "
                         "Velocity are in the axes of the result.")),
            &GeneratedType<RigSpringInterpolateProperties>::Schema, &DescribeSpring<true>)),
        RigStateUse::Continuous),
    WithState<VerletState>(
        ChangingOverTime(PureNode("Rig.Verlet", "Verlet", Category, VerletPins, &EvaluateVerlet,
                                  "Integrate Simulate Point Spring Follow Jiggle",
                                  "Moves a point toward Target with a velocity that Blend changes "
                                  "slowly. Spring Interpolate is easier to tune.")),
        RigStateUse::Continuous),
    WithState<AlphaState>(
        WithSettings<RigAlphaInterpolateProperties, &ReadAlpha>(WithProperties(
            ChangingOverTime(PureAnyNode(
                "Rig.AlphaInterpolate", "Alpha Interpolate", Category, AlphaPins, LinearTypes,
                &EvaluateAlpha, "Scale Bias Clamp Map Range Interp Weight",
                "Prepares a weight in one node. In this order it maps the range, multiplies by "
                "Scale and adds Bias, clamps, and follows the result smoothly. Turn on the steps "
                "you need in the node.")),
            &GeneratedType<RigAlphaInterpolateProperties>::Schema, &DescribeAlpha)),
        RigStateUse::Continuous),
};

} // namespace

} // namespace follow_rig_nodes_file

Span<const RigNodeType> FollowNodes() noexcept {
    return follow_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
