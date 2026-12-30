#include "AnimationProgramLinker.h"
#include "AnimationProgramTableCopy.h"

// 전이 그래프의 연결이다(Docs/Design/AnimationGraph 17.5절).
namespace rocks {

using animation_program_detail::LinkCorrupt;

Result<void> AnimationProgramLinker::LinkTransitionGraphs(Span<AnimationPoseNode> poses) noexcept {
    // 전이마다 그 그래프에 든 노드의 수다.
    Array<uint32> counts(allocator_);
    if (auto sized = counts.TryResize(transitionOwners_.Size()); !sized) {
        return sized;
    }

    if (auto assigned = AssignTransitionNodes(poses, counts.View()); !assigned) {
        return assigned;
    }

    return AreGraphEdgesValid(poses) ? ListTransitionNodes(counts.View()) : LinkCorrupt();
}

Result<void> AnimationProgramLinker::AssignTransitionNodes(Span<AnimationPoseNode> poses,
                                                           Span<uint32> counts) noexcept {
    for (usize index = 0; index < poses.Size(); ++index) {
        AnimationPoseNode& pose = poses[index];
        const uint32 transition = tables_.poses[index].transition;
        const bool isSource = pose.kind == AnimationNodeKind::TransitionSource;
        const bool isTarget = pose.kind == AnimationNodeKind::TransitionTarget;
        if (transition == NoAnimationTransition) {
            if (isSource || isTarget) {
                return LinkCorrupt();
            }

            continue;
        }

        // 상태 기계가 전이 그래프 안에 있으면 평가가 재귀가 된다.
        if (index == 0 || pose.kind == AnimationNodeKind::StateMachine ||
            transition >= transitionOwners_.Size() ||
            transitionOwners_[transition].transition == nullptr) {
            return LinkCorrupt();
        }

        const TransitionOwner& owner = transitionOwners_[transition];
        pose.machine = owner.machine;
        pose.transition = owner.index;
        owner.transition->readsSource = owner.transition->readsSource || isSource;
        owner.transition->readsTarget = owner.transition->readsTarget || isTarget;
        ++counts[transition];
    }

    return Result<void>::Success();
}

// 전이 그래프의 노드는 그 그래프 안에서만 읽고, 결과는 상태 기계의 그 입력만 읽는다. 안에서 바깥을
// 읽는 것은 저장한 pose뿐이다.
bool AnimationProgramLinker::AreGraphEdgesValid(
    Span<const AnimationPoseNode> poses) const noexcept {
    const auto transitionOf = [this](uint32 node) noexcept {
        return tables_.poses[node].transition;
    };
    for (uint32 index = 0; index < poses.Size(); ++index) {
        const AnimationPoseNode& pose = poses[index];
        if (pose.kind == AnimationNodeKind::StateMachine) {
            continue;
        }

        for (const uint32 input : pose.poses) {
            // CheckPoseUses가 읽기 노드의 입력이 저장 노드인 것을 확인했다.
            const bool isOuterSavedPose = pose.kind == AnimationNodeKind::UsePose &&
                                          transitionOf(input) == NoAnimationTransition;
            if (transitionOf(input) != transitionOf(index) && !isOuterSavedPose) {
                return false;
            }
        }
    }

    for (const LinkedMachine& linked : machines_) {
        const Span<const uint32> inputs = poses[linked.pose].poses;
        for (const AnimationMachineState& state : linked.states) {
            if (!state.isJunction && transitionOf(inputs[state.input]) != NoAnimationTransition) {
                return false;
            }
        }

        const uint32 first = tables_.machines[linked.machine->index].transitions.first;
        for (uint32 index = 0; index < linked.transitions.Size(); ++index) {
            const uint32 input = linked.transitions[index].input;
            if (input != NoAnimationInput && transitionOf(inputs[input]) != first + index) {
                return false;
            }
        }
    }

    return true;
}

// 전이마다 그 그래프의 노드를 번호가 커지는 순서로 적는다.
Result<void> AnimationProgramLinker::ListTransitionNodes(Span<uint32> counts) noexcept {
    uint32 total = 0;
    for (const uint32 count : counts) {
        total += count;
    }

    if (total == 0) {
        return Result<void>::Success();
    }

    auto nodes = program_.arena_.TryNewArray<uint32>(total);
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    // 계수 정렬이다. 목록을 나눈 뒤에는 counts가 다음에 적을 자리다.
    uint32 next = 0;
    for (usize index = 0; index < counts.Size(); ++index) {
        const uint32 count = counts[index];
        if (count != 0) {
            transitionOwners_[index].transition->nodes = nodes.Value().Slice(next, count);
        }

        counts[index] = next;
        next += count;
    }

    for (uint32 index = 0; index < tables_.poses.Size(); ++index) {
        const uint32 transition = tables_.poses[index].transition;
        if (transition != NoAnimationTransition) {
            nodes.Value()[counts[transition]++] = index;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::FindStateSpaces(Span<const AnimationPoseNode> poses,
                                                     Array<AnimationPoseSpace>& out) noexcept {
    Array<AnimationPoseSpace> spaces(allocator_);
    for (const LinkedMachine& linked : machines_) {
        spaces.Clear();
        for (const AnimationMachineState& state : linked.states) {
            if (state.isJunction) {
                continue;
            }

            const uint32 input = poses[linked.pose].poses[state.input];
            if (auto added = spaces.TryPushBack(AnimationPoseSpace(poses[input].space)); !added) {
                return added;
            }
        }

        const auto space =
            ResolveAnimationPoseSpace(AnimationPoseRule::SameAsInputs, spaces.View());
        if (!space) {
            return LinkCorrupt();
        }

        if (auto added = out.TryPushBack(AnimationPoseSpace(*space)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
