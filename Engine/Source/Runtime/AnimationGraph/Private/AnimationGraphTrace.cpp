#include "AnimationGraphUnit.h"
#include "AnimationStateMachine.h"
#include "Nodes/StateMachineAnimationNode.h"

#include <AnimationGraph/AnimationBlendPlayback.h>
#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationGraphInstance.h>
#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Core/Assert.h>

// 진단이 읽는 실행 상태를 모으는 부분이다(Docs/Design/AnimationGraph 20.3절).
namespace rocks {

void AnimationGraphTrace::Clear() noexcept {
    graphs.Clear();
    updateFailed = false;
    nodes.Clear();
    playbacks.Clear();
    machines.Clear();
    states.Clear();
    transitions.Clear();
    steps.Clear();
}

const AnimationTracedNode* AnimationGraphTrace::FindNode(uint32 graph, uint32 node) const noexcept {
    const AnimationTracedGraph& owner = graphs[graph];
    uint32 first = owner.firstNode;
    uint32 last = owner.firstNode + owner.nodeCount;
    while (first < last) {
        const uint32 middle = first + (last - first) / 2;
        if (nodes[middle].node < node) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    return first < owner.firstNode + owner.nodeCount && nodes[first].node == node ? &nodes[first]
                                                                                  : nullptr;
}

Result<void> AnimationGraphInstance::CollectTrace(AnimationGraphTrace& out) const noexcept {
    ROCKS_ASSERT(unit_);
    out.Clear();
    auto collected = FillTrace(out);
    if (!collected) {
        out.Clear();
    }

    return collected;
}

Result<void> AnimationGraphInstance::FillTrace(AnimationGraphTrace& out) const noexcept {
    out.updateFailed = status_ == Status::UpdateFailed;
    for (const AnimationGraphUnit* const unit : units_) {
        AnimationTracedGraph graph;
        graph.path = unit->Path();
        graph.binding = &unit->Binding();
        graph.firstNode = static_cast<uint32>(out.nodes.Size());
        if (unit->Outer() != nullptr) {
            graph.caller = FindTracedGraph(out, *unit->Outer());
            graph.callerNode = unit->OuterNode();
            graph.next = unit->NextBinding();
        }

        if (auto added = out.graphs.TryPushBack(graph); !added) {
            return added;
        }

        if (status_ != Status::Ready) {
            continue;
        }

        if (auto traced = TraceNodes(*unit, out); !traced) {
            return traced;
        }

        if (auto traced = TraceMachines(*unit, out); !traced) {
            return traced;
        }
    }

    return status_ == Status::Ready ? TracePlaybacks(out) : Result<void>::Success();
}

void AnimationGraphInstance::VisitDebugViews(const AnimationDebugVisitor& visitor) const noexcept {
    if (status_ != Status::Ready) {
        return;
    }

    for (const AnimationGraphUnit* const unit : units_) {
        const Span<const AnimationPoseNode> poses = unit->Program().Poses();
        for (uint32 node = 0; node < poses.Size(); ++node) {
            const AnimationPoseFunctions& functions = unit->Program().PoseFunctions(poses[node]);
            if (functions.describe != nullptr && functions.debugKey() == visitor.key &&
                unit->Record(node).updated == succeeded_) {
                functions.describe(unit->NodeState(node), visitor.user, visitor.receive);
            }
        }
    }
}

uint32 AnimationGraphInstance::FindTracedGraph(const AnimationGraphTrace& out,
                                               const AnimationGraphUnit& unit) const noexcept {
    // units_와 순서가 같다.
    uint32 index = 0;
    while (index < out.graphs.Size() && units_[index] != &unit) {
        ++index;
    }

    ROCKS_ASSERT(index < out.graphs.Size());
    return index;
}

Result<void> AnimationGraphInstance::TraceNodes(const AnimationGraphUnit& unit,
                                                AnimationGraphTrace& out) const noexcept {
    AnimationTracedGraph& graph = out.graphs.Last();
    const Span<const AnimationPoseNode> poses = unit.Program().Poses();
    for (uint32 node = 0; node < poses.Size(); ++node) {
        const AnimationPoseRecord& record = unit.Record(node);
        if (record.updated != succeeded_) {
            continue;
        }

        AnimationTracedNode traced;
        traced.graph = static_cast<uint32>(out.graphs.Size() - 1);
        traced.node = node;
        traced.weight = record.weight;
        traced.rootMotion = record.rootMotion;
        if (poses[node].kind == AnimationNodeKind::InputPose && unit.Outer() != nullptr) {
            traced.callerInput = unit.OuterInput(poses[node].boundary);
        }

        if (auto added = out.nodes.TryPushBack(traced); !added) {
            return added;
        }

        ++graph.nodeCount;
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphInstance::TraceMachines(const AnimationGraphUnit& unit,
                                                   AnimationGraphTrace& out) const noexcept {
    const Span<const AnimationMachineNode> machines = unit.Program().Machines();
    for (uint32 index = 0; index < machines.Size(); ++index) {
        const AnimationTracedNode* const node =
            out.FindNode(static_cast<uint32>(out.graphs.Size() - 1), machines[index].pose);
        if (node == nullptr) {
            continue;
        }

        const auto found = unit.FindState(Name(), Name(), index);
        const AnimationMachineState& current = found->machine->states[found->state];
        AnimationTracedMachine traced;
        traced.path = unit.MachinePath(index);
        traced.node = static_cast<uint32>(node - out.nodes.Data());
        traced.state = current.isJunction ? Name() : current.name;
        traced.seconds = found->node->Seconds();
        traced.machine = index;
        traced.stateIndex = found->state;
        const Span<const uint32> path = found->node->LastPath();
        traced.firstStep = static_cast<uint32>(out.steps.Size());
        traced.stepCount = static_cast<uint32>(path.Size());
        if (auto added = out.steps.TryAppend(path); !added) {
            return added;
        }

        if (auto added = out.machines.TryPushBack(traced); !added) {
            return added;
        }

        for (uint32 state = 0; state < found->machine->states.Size(); ++state) {
            AnimationTracedState shown;
            shown.machine = static_cast<uint32>(out.machines.Size() - 1);
            shown.state = state;
            shown.name = found->machine->states[state].name;
            shown.weight = found->node->Weight(state);
            if (found->machine->states[state].isJunction || !(shown.weight > 0.0f)) {
                continue;
            }

            if (auto added = out.states.TryPushBack(shown); !added) {
                return added;
            }
        }

        if (auto traced = TraceTransitions(*found, out); !traced) {
            return traced;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphInstance::TraceTransitions(const AnimationFoundState& found,
                                                      AnimationGraphTrace& out) const noexcept {
    const Span<const AnimationActiveTransition> active = found.node->ActiveTransitions();
    for (uint32 index = 0; index < active.Size(); ++index) {
        const AnimationActiveTransition& transition = active[index];
        const Span<const uint32> path = found.node->ActivePath(index);
        AnimationTracedTransition traced;
        traced.machine = static_cast<uint32>(out.machines.Size() - 1);
        traced.from = transition.from;
        traced.to = transition.to;
        traced.fromName = found.machine->states[transition.from].name;
        traced.toName = found.machine->states[transition.to].name;
        traced.transition = transition.transition;
        traced.firstStep = static_cast<uint32>(out.steps.Size());
        traced.stepCount = static_cast<uint32>(path.Size());
        traced.seconds = transition.elapsed;
        traced.duration = transition.seconds;
        traced.alpha = transition.alpha;
        if (auto added = out.steps.TryAppend(path); !added) {
            return added;
        }

        if (auto added = out.transitions.TryPushBack(traced); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Optional<AnimationValueSlot>
AnimationGraphInstance::TracedValue(uint32 graph, AnimationValueRef value) const noexcept {
    ROCKS_ASSERT(unit_);
    if (status_ != Status::Ready || graph >= units_.Size()) {
        return Optional<AnimationValueSlot>();
    }

    return units_[graph]->Values().ValueAt(value, succeeded_);
}

Result<void> AnimationGraphInstance::TracePlaybacks(AnimationGraphTrace& out) const noexcept {
    for (const AnimationPlaybackRecord& playback : playbacks_) {
        const AnimationTracedNode* const node =
            out.FindNode(FindTracedGraph(out, *playback.unit), playback.node);
        // 재생을 적은 노드는 그 갱신을 마쳤다.
        ROCKS_ASSERT(node != nullptr);
        AnimationTracedPlayback traced;
        traced.node = static_cast<uint32>(node - out.nodes.Data());
        traced.weight = node->weight;
        const AnimationSyncRecord* sync = nullptr;
        if (playback.clip != nullptr) {
            const AnimationClipPlayback& clip = *playback.clip;
            traced.asset = clip.Clip();
            traced.position = clip.Seconds();
            traced.length = playback.unit->Binding().Data().clips[clip.Clip()].data->playLength;
            traced.weight *= clip.weight_;
            sync = &clip.sync_;
        } else {
            const AnimationBlendPlayback& blend = *playback.blend;
            traced.kind = AnimationReferenceKind::Blend;
            traced.asset = blend.Blend();
            traced.position = blend.Player().Position();
            traced.length = 1.0;
            traced.blendInput = Vec2d(blend.input_.x, blend.input_.y);
            traced.blendSmoothed = blend.Player().SmoothedInput();
            sync = &blend.sync_;
        }

        if (sync->update == succeeded_) {
            traced.syncGroup = sync->group;
            traced.leadsSync = sync->leads;
            traced.usesMarkers = sync->usesMarkers;
            traced.followsComposition = sync->followsComposition;
        }

        if (auto added = out.playbacks.TryPushBack(traced); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
