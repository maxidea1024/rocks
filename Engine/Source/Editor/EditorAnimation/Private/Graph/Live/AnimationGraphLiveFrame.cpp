#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphLiveFrame.h"

#include "AnimationGraphLiveNames.h"

#include <AnimationGraph/AnimationGraphBinding.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <AnimationGraph/AnimationGraphProgram.h>
#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <AnimationRuntime/AnimationClipData.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Move.h>
#include <Core/Time/FrameRate.h>

namespace rocks::editor {

namespace animation_graph_live_frame {

// 셀 수 없는 수는 자기와도 같지 않아, 멈춰 있어도 자료가 늘 바뀐 것이 된다.
template <typename T>
T Finite(T value) noexcept {
    return math::IsFinite(value) ? value : T{};
}

Vec2d Finite(Vec2d value) noexcept {
    return Vec2d(Finite(value.x), Finite(value.y));
}

} // namespace animation_graph_live_frame

void AnimationGraphLiveFrame::Clear() noexcept {
    isValid = false;
    program = ContentHash{};
    path = Name{};
    poses.Clear();
    playbacks.Clear();
    machines.Clear();
    states.Clear();
    transitions.Clear();
}

Result<void> AnimationGraphLiveFrame::Read(const AnimationGraphTrace& trace, uint32 graph,
                                           AnimationGraphLiveNames& names) noexcept {
    Clear();
    // 노드가 하나도 없으면 돌지 않은 것이 아니라 갱신이 없었던 것이다.
    if (trace.updateFailed || graph >= trace.graphs.Size() || trace.graphs[graph].nodeCount == 0) {
        return Result<void>::Success();
    }

    program = trace.graphs[graph].binding->Data().programHash;
    path = trace.graphs[graph].path;
    Result<void> read = ReadPoses(trace, graph);
    read = read ? ReadPlaybacks(trace, graph, names) : Move(read);
    read = read ? ReadMachines(trace, graph) : Move(read);
    if (!read) {
        Clear();
        return read;
    }

    isValid = true;
    return read;
}

Result<void> AnimationGraphLiveFrame::ReadPoses(const AnimationGraphTrace& trace,
                                                uint32 graph) noexcept {
    using namespace animation_graph_live_frame;
    const AnimationTracedGraph& traced = trace.graphs[graph];
    const Span<const AnimationPoseNode> nodes = traced.binding->Data().program->Poses();
    if (auto sized = poses.TryResize(nodes.Size()); !sized) {
        return sized;
    }

    const Span<const AnimationTracedNode> ran =
        trace.nodes.View().Slice(traced.firstNode, traced.nodeCount);
    for (const AnimationTracedNode& node : ran) {
        Pose& pose = poses[node.node];
        pose.hasRun = true;
        pose.weight = Finite(node.weight);
    }

    for (const AnimationTracedNode& node : ran) {
        const Span<const uint32> inputs = nodes[node.node].poses;
        if (inputs.Size() < 2) {
            continue;
        }

        Pose& pose = poses[node.node];
        pose.inputCount = static_cast<uint32>(inputs.Size());
        for (usize index = 0; index < inputs.Size(); ++index) {
            const Pose& input = poses[inputs[index]];
            if (input.hasRun && (pose.topInput == NoAnimationGraphLiveIndex ||
                                 input.weight > pose.topInputWeight)) {
                pose.topInput = static_cast<uint32>(index);
                pose.topInputWeight = input.weight;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphLiveFrame::ReadPlaybacks(const AnimationGraphTrace& trace, uint32 graph,
                                                    AnimationGraphLiveNames& names) noexcept {
    using namespace animation_graph_live_frame;
    const AnimationGraphData& data = trace.graphs[graph].binding->Data();
    NamePool& pool = data.program->Names();
    for (const AnimationTracedPlayback& traced : trace.playbacks) {
        const AnimationTracedNode& node = trace.nodes[traced.node];
        if (node.graph != graph) {
            continue;
        }

        Playback playback;
        playback.kind = traced.kind;
        playback.asset = traced.asset;
        playback.position = Finite(traced.position);
        playback.length = Finite(traced.length);
        if (traced.kind == AnimationReferenceKind::Clip) {
            playback.frameRate = data.clips[traced.asset].data->playback.sampleRate.AsDecimal();
        }

        playback.weight = Finite(traced.weight);
        playback.leadsSync = traced.leadsSync;
        playback.followsComposition = traced.followsComposition;
        playback.blendInput = Finite(traced.blendInput);
        playback.blendSmoothed = Finite(traced.blendSmoothed);
        if (!traced.syncGroup.IsNone()) {
            const auto group = names.Add(pool, traced.syncGroup);
            if (!group) {
                return Result<void>::Failure(group.Error());
            }

            playback.syncGroup = group.Value();
        }

        if (auto added = playbacks.TryPushBack(playback); !added) {
            return added;
        }

        // 무작위 재생이 두 클립을 섞는 동안에는 재생이 둘이다. 같으면 먼저 진행한 것이다.
        uint32& top = poses[node.node].playback;
        if (top == NoAnimationGraphLiveIndex || playback.weight > playbacks[top].weight) {
            top = static_cast<uint32>(playbacks.Size() - 1);
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphLiveFrame::ReadMachines(const AnimationGraphTrace& trace,
                                                   uint32 graph) noexcept {
    using namespace animation_graph_live_frame;
    const auto isShown = [&trace, graph](uint32 machine) noexcept {
        return trace.nodes[trace.machines[machine].node].graph == graph;
    };
    for (const AnimationTracedState& traced : trace.states) {
        if (!isShown(traced.machine)) {
            continue;
        }

        if (auto added = states.TryPushBack(State{.machine = trace.machines[traced.machine].machine,
                                                  .state = traced.state,
                                                  .weight = Finite(traced.weight)});
            !added) {
            return added;
        }
    }

    for (const AnimationTracedTransition& traced : trace.transitions) {
        if (!isShown(traced.machine)) {
            continue;
        }

        const uint32 machine = trace.machines[traced.machine].machine;
        for (const uint32 step : trace.steps.View().Slice(traced.firstStep, traced.stepCount)) {
            // 겹친 섞기에 같은 전이가 있으면 나중에 시작한 것이 남는다.
            if (auto shown = ShowTransition({.machine = machine,
                                             .transition = step,
                                             .level = 1.0f,
                                             .progress = Optional<float>(Finite(traced.alpha))});
                !shown) {
                return shown;
            }
        }
    }

    for (usize index = 0; index < trace.machines.Size(); ++index) {
        const AnimationTracedMachine& traced = trace.machines[index];
        if (!isShown(static_cast<uint32>(index))) {
            continue;
        }

        const double seconds = Finite(traced.seconds);
        if (auto added = machines.TryPushBack(
                Machine{.machine = traced.machine, .state = traced.stateIndex, .seconds = seconds});
            !added) {
            return added;
        }

        const double left = 1.0 - seconds / AnimationGraphEndedTransitionSeconds;
        if (left <= 0.0) {
            continue;
        }

        for (const uint32 step : trace.steps.View().Slice(traced.firstStep, traced.stepCount)) {
            if (HasTransition(traced.machine, step)) {
                continue;
            }

            if (auto shown = ShowTransition({.machine = traced.machine,
                                             .transition = step,
                                             .level = static_cast<float>(left),
                                             .progress = {}});
                !shown) {
                return shown;
            }
        }
    }

    return Result<void>::Success();
}

bool AnimationGraphLiveFrame::HasTransition(uint32 machine, uint32 transition) const noexcept {
    for (const Transition& each : transitions) {
        if (each.machine == machine && each.transition == transition) {
            return true;
        }
    }

    return false;
}

Result<void> AnimationGraphLiveFrame::ShowTransition(const Transition& shown) noexcept {
    for (Transition& each : transitions) {
        if (each.machine == shown.machine && each.transition == shown.transition) {
            each = shown;
            return Result<void>::Success();
        }
    }

    return transitions.TryPushBack(shown);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
