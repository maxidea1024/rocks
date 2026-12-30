#include "BuiltInRigNodes.h"
#include "RigAim.h"
#include "RigChain.h"
#include "RigEase.h"
#include "RigElementAccess.h"
#include "RigFixedSteps.h"
#include "RigListTurn.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigScratch.h"
#include "RigSpatialMath.h"

#include <ControlRig/RigEaseType.generated.h>
#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigTransformMath.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>

// 사슬의 마디마다 진자를 매다는 노드다(Docs/Design/ControlRig 14.2절).
namespace rocks::rig_nodes {

namespace pendulum_rig_nodes_file {

namespace {

using Type = RigValueType;

enum PendulumPin : uint32 {
    Items,
    Stiffness,
    Gravity,
    Blend,
    Drag,
    Minimum,
    Maximum,
    Ease,
    UnwindAxis,
    UnwindMinimum,
    UnwindMaximum,
    Weight,
    MoveChildren
};

constexpr RigNodePin PendulumPins[] = {
    RigExecuteInputPin(),
    RigArrayPin(RigInputPin("Items", Type::Element)),
    RigInputPin("Stiffness", Type::Float, 2.0),
    RigInputPin("Gravity", Type::Vec3),
    RigInputPin("Blend", Type::Float, 0.75),
    RigInputPin("Drag", Type::Float, 0.98),
    RigInputPin("Minimum", Type::Float),
    RigInputPin("Maximum", Type::Float, 0.1),
    RigEnumPin("Ease", RigEaseType::Linear),
    Labeled(RigInputPin("UnwindAxis", Type::Vec3, Vec3d(0.0, 1.0, 0.0)), "Unwind Axis"),
    Labeled(RigInputPin("UnwindMinimum", Type::Float, 0.2), "Unwind Minimum"),
    Labeled(RigInputPin("UnwindMaximum", Type::Float, 0.05), "Unwind Maximum"),
    RigInputPin("Weight", Type::Float, 1.0),
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children"),
    RigExecuteOutputPin(),
};

struct PendulumState {
    // 아직 풀지 않은 시간(초)이다.
    double remaining;
    bool isRunning;
};

// 요소 하나의 기억이다.
struct PendulumPoint {
    // 앞 실행의 자세다. 앞 요소를 기준으로 하고, 첫 요소는 rig의 공간이다.
    Transform3d input;
    // rig의 공간에서 끝의 자리와 속도다.
    Vec3d place;
    Vec3d velocity;
    // 요소에서 끝까지다. 앞 걸음의 것과 마지막 걸음의 것이다.
    Vec3d offsetBefore;
    Vec3d offset;
};

struct PendulumTuning {
    Vec3d gravity;
    Vec3d unwindAxis;
    double stiffness = 0.0;
    double blend = 0.0;
    double drag = 0.0;
    double minimum = 0.0;
    double maximum = 0.0;
    double unwindMinimum = 0.0;
    double unwindMaximum = 0.0;
    RigEaseType ease = RigEaseType::Linear;
};

bool ReadTuning(RigNodeContext& context, Inputs inputs, PendulumTuning& out) noexcept {
    out.gravity = inputs[Gravity].Get<Vec3d>();
    if (!out.gravity.IsFinite()) {
        context.Fail(RigNodeError::NotFinite);
        return false;
    }

    if (!ReadFinite(context, inputs[Stiffness], out.stiffness) ||
        !ReadFinite(context, inputs[Blend], out.blend) ||
        !ReadFinite(context, inputs[Drag], out.drag) ||
        !ReadFinite(context, inputs[Minimum], out.minimum) ||
        !ReadFinite(context, inputs[Maximum], out.maximum) ||
        !ReadEase(context, inputs[Ease], out.ease) ||
        !ReadAimAxis(context, inputs[UnwindAxis], out.unwindAxis) ||
        !ReadFinite(context, inputs[UnwindMinimum], out.unwindMinimum) ||
        !ReadFinite(context, inputs[UnwindMaximum], out.unwindMaximum)) {
        return false;
    }

    out.blend = math::Clamp(out.blend, 0.0, 1.0);
    out.drag = math::Clamp(out.drag, 0.0, 1.0);
    return true;
}

// 쉬는 마디 reach를 offset 쪽으로 돌리고, 끝을 축으로 되감은 뒤, 세기만큼 섞는다.
Quatd SwingRotation(const PendulumTuning& tuning, const Quatd& rest, const Vec3d& reach,
                    const Vec3d& offset, double ratio) noexcept {
    const Quatd swung = ik_math::RotationBetween(reach, offset) * rest;
    const Vec3d along = ik_math::SafeNormal(offset);
    const double twist = ik_math::AngleAround(along, swung.RotateVector(tuning.unwindAxis),
                                              rest.RotateVector(tuning.unwindAxis));
    const double unwind = math::Lerp(tuning.unwindMinimum, tuning.unwindMaximum, ratio);
    const Quatd unwound = RotationAround(along, twist * unwind) * swung;
    const double strength = EaseBetween(tuning.ease, tuning.minimum, tuning.maximum, ratio);
    return NormalizedRigRotation(MixedRotation(rest, unwound, math::Clamp(strength, 0.0, 1.0)));
}

// 뿌리부터 내려가며 자세를 만든다. inputs는 앞 요소를 기준으로 한 쉬는 자세다. swing(번호, 붙든 점,
// 쉬는 마디)은 요소에서 끝까지의 벡터를 준다.
template <typename Swing>
void PoseChain(const PendulumTuning& tuning, Span<const Transform3d> inputs,
               Span<Transform3d> posed, Swing swing) noexcept {
    const usize count = inputs.Size();
    for (usize index = 0; index < count; ++index) {
        const Transform3d rest = index == 0 ? inputs[0] : PlacedIn(inputs[index], posed[index - 1]);
        // 마지막 요소의 끝은 앞 마디를 그만큼 더 늘인 자리다.
        const Vec3d reach =
            index + 1 < count
                ? rest.rotation.RotateVector(inputs[index + 1].translation * rest.scale)
                : rest.translation - posed[index - 1].translation;
        const Vec3d offset = swing(index, rest.translation, reach);
        posed[index] = rest;
        posed[index].rotation =
            SwingRotation(tuning, rest.rotation, reach, offset, EvenRatio(index, count));
    }
}

// 끝을 1/60초만큼 옮긴다. 요소에서 끝까지의 벡터를 돌려준다.
Vec3d SwingStep(const PendulumTuning& tuning, const Vec3d& anchor, const Vec3d& reach,
                PendulumPoint& point) noexcept {
    const Vec3d push = tuning.gravity + reach * tuning.stiffness;
    const Vec3d velocity = Lerp(point.velocity, push, tuning.blend) * tuning.drag;
    const Vec3d way = point.place + velocity * RigStepSeconds - anchor;
    const double length = way.Length();
    point.offsetBefore = point.offset;
    if (length > NearlyZeroLength) {
        point.offset = way * (reach.Length() / length);
    }

    const Vec3d place = anchor + point.offset;
    point.velocity = (place - point.place) / RigStepSeconds;
    point.place = place;
    return point.offset;
}

// 지난 시간만큼 끝을 옮긴다. 처음이면 쉬는 자리에서 속도 0으로 시작한다.
void AdvancePendulum(const PendulumTuning& tuning, double deltaSeconds, PendulumState& state,
                     Span<PendulumPoint> points, Span<const Transform3d> inputs,
                     Span<Transform3d> stepInputs, Span<Transform3d> posed,
                     double& shownRatio) noexcept {
    if (!state.isRunning) {
        state = PendulumState{0.0, true};
        PoseChain(tuning, inputs, posed,
                  [points](usize index, const Vec3d& anchor, const Vec3d& reach) noexcept {
                      points[index].place = anchor + reach;
                      points[index].velocity = Vec3d();
                      points[index].offsetBefore = reach;
                      points[index].offset = reach;
                      return reach;
                  });
        shownRatio = 1.0;
    } else {
        const RigStepPlan plan = PlanSteps(deltaSeconds, state.remaining);
        for (uint32 step = 0; step < plan.count; ++step) {
            for (usize index = 0; index < points.Size(); ++index) {
                stepInputs[index] =
                    BlendTransforms(points[index].input, inputs[index], plan.InputRatio(step));
            }

            PoseChain(tuning, stepInputs, posed,
                      [&](usize index, const Vec3d& anchor, const Vec3d& reach) noexcept {
                          return SwingStep(tuning, anchor, reach, points[index]);
                      });
        }

        shownRatio = plan.shownRatio;
    }

    for (usize index = 0; index < points.Size(); ++index) {
        points[index].input = inputs[index];
    }
}

bool AreFinite(Span<const PendulumPoint> points) noexcept {
    for (const PendulumPoint& point : points) {
        if (!point.place.IsFinite() || !point.velocity.IsFinite()) {
            return false;
        }
    }

    return true;
}

void ExecutePendulum(RigExecutionContext& context, const void*, Inputs inputs, Outputs) noexcept {
    const Span<const RigElementRef> items = inputs[Items].Values<RigElementRef>();
    const usize count = items.Size();
    double weight = 0.0;
    PendulumTuning tuning;
    if (!ReadWeightOrZero(context, inputs[Weight], weight) || !HasEnoughItems(context, items, 2) ||
        !ReadTuning(context, inputs, tuning)) {
        return;
    }

    RigChain chain;
    Span<Transform3d> rests;
    Span<Transform3d> stepInputs;
    if (!SplitScratch(context, RigScratchPart{chain.elements, count},
                      RigScratchPart{chain.before, count}, RigScratchPart{chain.after, count},
                      RigScratchPart{chain.blended, count}, RigScratchPart{rests, count},
                      RigScratchPart{stepInputs, count}) ||
        !FindChain(context, items, chain.elements)) {
        return;
    }

    bool isNew = false;
    const Span<PendulumPoint> points =
        context.History<PendulumPoint>(count, OwnerOf(context.Hierarchy(), chain.elements), isNew);
    if (points.Size() != count) {
        return;
    }

    PendulumState& state = context.State<PendulumState>();
    const double steps = (state.remaining + context.DeltaSeconds()) / RigStepSeconds;
    if (!context.Spend(static_cast<uint64>(count) *
                       static_cast<uint64>(
                           math::Min(steps + 1.0, static_cast<double>(RigStepPlan::MaxSteps))))) {
        return;
    }

    chain.Load(context.Hierarchy());
    for (usize index = 0; index < count; ++index) {
        rests[index] =
            index == 0 ? chain.before[0] : RelativeTo(chain.before[index], chain.before[index - 1]);
    }

    double shownRatio = 1.0;
    AdvancePendulum(tuning, context.DeltaSeconds(), state, points, rests, stepInputs, chain.after,
                    shownRatio);
    if (!AreFinite(points)) {
        state.isRunning = false;
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    if (weight <= 0.0) {
        return;
    }

    PoseChain(tuning, rests, chain.after, [&](usize index, const Vec3d&, const Vec3d&) noexcept {
        return Lerp(points[index].offsetBefore, points[index].offset, shownRatio);
    });
    chain.Write(context, weight, ReadChildMotion(inputs[MoveChildren]));
}

constexpr RigNodeType Nodes[] = {
    WithState<PendulumState>(
        ExecutionNode("Rig.ChainPendulum", "Chain Pendulum", "Simulation", PendulumPins,
                      &ExecutePendulum, "Harmonics Swing Dangle Follow Through Tail Hair Rope",
                      "Lets each item swing behind the movement of the chain and return to its "
                      "pose. Gravity pushes the ends at a speed in cm/s and Stiffness pulls them "
                      "back. The strength goes from Minimum at the first item to Maximum at the "
                      "last. For collisions, use physics instead."),
        RigStateUse::Continuous),
};

} // namespace

} // namespace pendulum_rig_nodes_file

Span<const RigNodeType> PendulumNodes() noexcept {
    return pendulum_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
