#include "BuiltInRigNodes.h"
#include "RigAim.h"
#include "RigChain.h"
#include "RigElementAccess.h"
#include "RigFixedSteps.h"
#include "RigGoalPins.h"
#include "RigNodeTable.h"
#include "RigNumbers.h"
#include "RigPropertyFields.h"
#include "RigScratch.h"
#include "RigSpringChain.h"

#include <ControlRig/RigExecutionContext.h>
#include <ControlRig/RigNodePinList.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRig/RigSpringIkOverTimeProperties.generated.h>
#include <ControlRig/RigSpringIkProperties.generated.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>

// 사슬의 양끝을 붙들고 사이를 스프링으로 푸는 노드다(Docs/Design/ControlRig 14.2절).
namespace rocks::rig_nodes {

namespace spring_rig_nodes_file {

namespace {

using Type = RigValueType;

constexpr RigNodePin SpringPins[] = {
    RigExecuteInputPin(),
    RigArrayPin(RigInputPin("Items", Type::Element)),
    Labeled(RigInputPin("ChainStrength", Type::Float, 256.0), "Chain Strength"),
    Labeled(RigInputPin("EndStrength", Type::Float, 64.0), "End Strength"),
    Labeled(RigInputPin("EndRatio", Type::Float, 0.5), "End Ratio"),
    Labeled(RigInputPin("RootStrength", Type::Float, 64.0), "Root Strength"),
    Labeled(RigInputPin("RootRatio", Type::Float, 0.5), "Root Ratio"),
    RigInputPin("Damping", Type::Float, 0.4),
};
constexpr RigNodePin PolePin = RigInputPin("Pole", Type::Vec3, Vec3d(0.0, 0.0, 1.0));
constexpr RigNodePin PoleSpacePin = Labeled(RigInputPin("PoleSpace", Type::Element), "Pole Space");
constexpr RigNodePin SpringLastPins[] = {
    Labeled(RigInputPin("FlipPole", Type::Bool), "Flip Pole"),
    Labeled(RigInputPin("PrimaryAxis", Type::Vec3, Vec3d(1.0, 0.0, 0.0)), "Primary Axis"),
    Labeled(RigInputPin("SecondaryAxis", Type::Vec3, Vec3d(0.0, 1.0, 0.0)), "Secondary Axis"),
    RigInputPin("Weight", Type::Float, 1.0),
    Labeled(RigInputPin("MoveChildren", Type::Bool, true), "Move Children"),
    RigExecuteOutputPin(),
};

// 두 속성에 함께 있는 것이다.
template <typename T>
RigPropertyFields& ReadShared(RigPropertyFields& fields, T& out) noexcept {
    return fields.Bool("keepsLengths", out.keepsLengths)
        .Enum("poleKind", RigTargetKind::Direction, out.poleKind)
        .Bool("isPoleInSpace", out.isPoleInSpace);
}

Result<void> ReadProperties(nodegraph::NodePropertyReader& properties,
                            RigSpringIkProperties& out) noexcept {
    RigPropertyFields fields(properties);
    auto read = ReadShared(fields.Int("iterations", out.iterations), out).Finish();
    out.iterations = math::Clamp(out.iterations, 1, RigSpringIkProperties::MaxIterations);
    return read;
}

Result<void> ReadProperties(nodegraph::NodePropertyReader& properties,
                            RigSpringIkOverTimeProperties& out) noexcept {
    RigPropertyFields fields(properties);
    return ReadShared(fields, out).Finish();
}

template <typename T>
Result<void> ReadSettings(RigSettingsReader& reader, T& out) noexcept {
    return ReadProperties(reader.Properties(), out);
}

template <typename T>
Result<void> DescribeSpring(nodegraph::NodePropertyReader& properties,
                            RigNodePinList& pins) noexcept {
    T chosen;
    if (auto read = ReadProperties(properties, chosen); !read) {
        return read;
    }

    if (auto added = AddGoalPins(pins, PolePin, PoleSpacePin, chosen.isPoleInSpace); !added) {
        return added;
    }

    return AddPins(pins, SpringLastPins);
}

// 한 번 실행하는 데 쓰는 것이다.
struct SpringRun {
    RigChain chain;
    Span<RigSpringRest> rest;
    RigSpringTuning tuning;
    RigSpringEnds ends;
    RigAimAxes axes;
    double weight = 0.0;
};

bool ReadTuning(RigNodeContext& context, Inputs inputs, RigSpringTuning& out) noexcept {
    if (!ReadFinite(context, inputs[1], out.chainStrength) ||
        !ReadFinite(context, inputs[2], out.endStrength) ||
        !ReadFinite(context, inputs[3], out.endRatio) ||
        !ReadFinite(context, inputs[4], out.rootStrength) ||
        !ReadFinite(context, inputs[5], out.rootRatio) ||
        !ReadFinite(context, inputs[6], out.damping)) {
        return false;
    }

    out.flipsPole = inputs[inputs.Size() - 5].Get<bool>();
    out.Limit();
    return true;
}

// 핀을 읽고 사슬을 찾는다. 거짓이면 오류를 알렸다. scratch는 노드가 더 쓸 배열이다.
template <typename T, typename... Parts>
bool BeginSpring(RigExecutionContext& context, const T& chosen, Inputs inputs, SpringRun& run,
                 Parts... parts) noexcept {
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    const usize count = items.Size();
    const usize last = inputs.Size() - 1;
    uint32 next = 7;
    RigAimGoal pole;
    RigChain& chain = run.chain;
    if (!ReadWeightOrZero(context, inputs[last - 1], run.weight) ||
        !HasEnoughItems(context, items, 3) || !ReadTuning(context, inputs, run.tuning) ||
        !ReadGoalPins(context, inputs, next, chosen.poleKind, chosen.isPoleInSpace, pole) ||
        !ReadAimAxis(context, inputs[last - 3], run.axes.primary) ||
        !ReadAimAxis(context, inputs[last - 2], run.axes.secondary) ||
        !SplitScratch(context, RigScratchPart{chain.elements, count},
                      RigScratchPart{chain.before, count}, RigScratchPart{chain.after, count},
                      RigScratchPart{chain.blended, count}, RigScratchPart{run.rest, count},
                      parts...) ||
        !FindChain(context, items, chain.elements)) {
        return false;
    }

    const RigHierarchy& hierarchy = context.Hierarchy();
    chain.Load(hierarchy);
    MeasureSpringRest(hierarchy, chain.elements, run.rest);
    run.ends.first = chain.before[0].translation;
    run.ends.last = chain.before[count - 1].translation;
    run.ends.pole = pole.value;
    if (chosen.poleKind == RigTargetKind::Direction) {
        // 방향이면 두 끝의 가운데에서 사슬의 길이만큼 떨어진 점으로 한다.
        const double reach = math::Max(run.rest[count - 1].toRoot, 1.0);
        run.ends.pole =
            (run.ends.first + run.ends.last) * 0.5 + ik_math::SafeNormal(pole.value) * reach;
    }

    return true;
}

// 지금 자세의 점들을 극 쪽으로 돌린 것이다. 멈춰 있다.
void RestPoints(const RigChain& chain, const RigSpringEnds& ends, const RigPolePlane& plane,
                Span<RigSpringPoint> points) noexcept {
    for (usize index = 0; index < points.Size(); ++index) {
        points[index] = RigSpringPoint{chain.before[index].translation, Vec3d(), Vec3d(), Vec3d()};
    }

    FacePole(points, plane);
    for (usize index = 1; index + 1 < points.Size(); ++index) {
        RigSpringPoint& point = points[index];
        point.offset = point.place - ends.LineAt(index, points.Size() - 1);
        point.offsetBefore = point.offset;
    }
}

// 앞 걸음과 마지막 걸음의 사이를 자세로 만들어 쓴다. 두 끝은 지금의 자리다.
template <typename T>
void WriteSpring(RigExecutionContext& context, const T& chosen, Inputs inputs, SpringRun& run,
                 Span<const RigSpringPoint> points, double shownRatio) noexcept {
    for (usize index = 1; index + 1 < points.Size(); ++index) {
        run.chain.after[index].translation =
            run.ends.LineAt(index, points.Size() - 1) +
            Lerp(points[index].offsetBefore, points[index].offset, shownRatio);
    }

    FinishSpringChain(run.chain, run.rest, run.ends, run.axes, chosen.keepsLengths);
    run.chain.Write(context, run.weight, ReadChildMotion(inputs[inputs.Size() - 1]));
}

void ExecuteSpring(RigExecutionContext& context, const void* settings, Inputs inputs,
                   Outputs) noexcept {
    const auto& chosen = *static_cast<const RigSpringIkProperties*>(settings);
    const usize count = inputs[0].Values<RigElementRef>().Size();
    SpringRun run;
    Span<RigSpringPoint> points;
    if (!context.Spend(static_cast<uint64>(count) * static_cast<uint64>(chosen.iterations)) ||
        !BeginSpring(context, chosen, inputs, run, RigScratchPart{points, count}) ||
        run.weight <= 0.0) {
        return;
    }

    RigPolePlane plane = RigPolePlane::Of(run.ends, run.tuning.flipsPole);
    RestPoints(run.chain, run.ends, plane, points);
    for (int32 iteration = 0; iteration < chosen.iterations; ++iteration) {
        StepSpringChain(points, run.rest, run.tuning, run.ends, plane);
    }

    WriteSpring(context, chosen, inputs, run, points, 1.0);
}

struct SpringState {
    // 앞 실행의 것이다.
    RigSpringEnds ends;
    // 있던 면 가운데 마지막 것이다.
    RigPolePlane plane;
    // 아직 풀지 않은 시간(초)이다.
    double remaining;
    bool isRunning;
};

bool AreFinite(Span<const RigSpringPoint> points) noexcept {
    for (const RigSpringPoint& point : points) {
        if (!point.place.IsFinite() || !point.velocity.IsFinite()) {
            return false;
        }
    }

    return true;
}

void ExecuteSpringOverTime(RigExecutionContext& context, const void* settings, Inputs inputs,
                           Outputs) noexcept {
    const auto& chosen = *static_cast<const RigSpringIkOverTimeProperties*>(settings);
    const Span<const RigElementRef> items = inputs[0].Values<RigElementRef>();
    SpringRun run;
    if (!BeginSpring(context, chosen, inputs, run)) {
        return;
    }

    bool isNew = false;
    const Span<RigSpringPoint> points = context.History<RigSpringPoint>(
        items.Size(), OwnerOf(context.Hierarchy(), run.chain.elements), isNew);
    if (points.Size() != items.Size()) {
        return;
    }

    SpringState& state = context.State<SpringState>();
    RigStepPlan plan;
    if (state.isRunning) {
        plan = PlanSteps(context.DeltaSeconds(), state.remaining);
    } else {
        state.plane = RigPolePlane::Of(run.ends, run.tuning.flipsPole);
        RestPoints(run.chain, run.ends, state.plane, points);
        state.remaining = 0.0;
        state.isRunning = true;
    }

    if (!context.Spend(static_cast<uint64>(items.Size()) * (plan.count + 1))) {
        return;
    }

    for (uint32 step = 0; step < plan.count; ++step) {
        const double ratio = plan.InputRatio(step);
        const RigSpringEnds ends{Lerp(state.ends.first, run.ends.first, ratio),
                                 Lerp(state.ends.last, run.ends.last, ratio),
                                 Lerp(state.ends.pole, run.ends.pole, ratio)};
        StepSpringChain(points, run.rest, run.tuning, ends, state.plane);
    }

    state.ends = run.ends;
    if (!AreFinite(points)) {
        state.isRunning = false;
        context.Fail(RigNodeError::NotFinite);
        return;
    }

    if (run.weight > 0.0) {
        WriteSpring(context, chosen, inputs, run, points, plan.shownRatio);
    }
}

constexpr RigNodeType Nodes[] = {
    WithSettings<RigSpringIkProperties, &ReadSettings<RigSpringIkProperties>>(WithProperties(
        ExecutionNode("Rig.SpringIK", "Spring IK", "Solvers", SpringPins, &ExecuteSpring,
                      "Verlet Relax Chain Pole Vector Tail Tentacle",
                      "Holds the first and the last item and bends the items between them as if "
                      "springs connected them. Move the last item before this node. The chain "
                      "bends toward the pole. The result depends only on the current pose."),
        &GeneratedType<RigSpringIkProperties>::Schema, &DescribeSpring<RigSpringIkProperties>)),
    WithState<SpringState>(
        WithSettings<RigSpringIkOverTimeProperties, &ReadSettings<RigSpringIkOverTimeProperties>>(
            WithProperties(
                ExecutionNode("Rig.SpringIKOverTime", "Spring IK Over Time", "Simulation",
                              SpringPins, &ExecuteSpringOverTime,
                              "Live Simulation Verlet Chain Jiggle Tail Tentacle",
                              "Spring IK that continues from the previous frame, so the items "
                              "between the ends lag behind and settle over time."),
                &GeneratedType<RigSpringIkOverTimeProperties>::Schema,
                &DescribeSpring<RigSpringIkOverTimeProperties>)),
        RigStateUse::Continuous),
};

} // namespace

} // namespace spring_rig_nodes_file

Span<const RigNodeType> SpringNodes() noexcept {
    return spring_rig_nodes_file::Nodes;
}

} // namespace rocks::rig_nodes
