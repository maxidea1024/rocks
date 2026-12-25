#include "AnimationProgramLinker.h"
#include "AnimationProgramTableCopy.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Containers/HashSet.h>

// 상태 기계의 연결이다(Docs/Design/AnimationGraph 16.6절).
namespace rocks {

using animation_program_detail::CopyToArena;
using animation_program_detail::LinkCorrupt;
using animation_program_detail::SliceTable;

namespace animation_program_machine {

// 이름이 비었거나 이미 있으면 CorruptData다.
Result<void> AddName(HashSet<Name>& names, Name name) noexcept {
    if (name.IsNone()) {
        return LinkCorrupt();
    }

    auto added = names.Add(name);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return added.Value() == InsertOutcome::AlreadyPresent ? LinkCorrupt() : Result<void>::Success();
}

} // namespace animation_program_machine

Result<void> AnimationProgramLinker::LinkMachines() noexcept {
    // LinkPoses가 상태 기계 노드를 순서대로 모았다. 표의 원소와 하나씩 짝이 맞아야 한다.
    if (tables_.machines.Size() != machines_.Size() || tables_.states.Size() > AnimationMaxNodes ||
        tables_.transitions.Size() > AnimationMaxNodes ||
        tables_.outgoing.Size() > AnimationMaxRequiredCommands) {
        return LinkCorrupt();
    }

    auto nodes = program_.arena_.TryNewArray<AnimationMachineNode>(machines_.Size());
    if (!nodes) {
        return Result<void>::Failure(nodes.Error());
    }

    if (auto sized = transitionOwners_.TryResize(tables_.transitions.Size()); !sized) {
        return sized;
    }

    HashSet<Name> names(allocator_);
    for (uint32 index = 0; index < machines_.Size(); ++index) {
        if (auto linked = LinkMachine(tables_.machines[index], index); !linked) {
            return linked;
        }

        const AnimationStateMachine& machine = *machines_[index].machine;
        if (auto added = animation_program_machine::AddName(names, machine.name); !added) {
            return added;
        }

        AnimationMachineNode& node = nodes.Value()[index];
        node.name = machine.name;
        node.pose = machines_[index].pose;
        node.machine = &machine;
    }

    program_.machines_ = nodes.Value();
    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::LinkMachine(const AnimationProgramMachine& table,
                                                 uint32 index) noexcept {
    AnimationStateMachine& machine = *machines_[index].machine;
    if (table.pose != machines_[index].pose || table.entry >= table.states.count) {
        return LinkCorrupt();
    }

    machine.index = index;
    machine.entry = table.entry;
    // 상태가 전이를 확인하므로 전이가 먼저다.
    if (auto linked = LinkTransitions(table, machine); !linked) {
        return linked;
    }

    return LinkStates(table, machine);
}

Result<void> AnimationProgramLinker::LinkTransitions(const AnimationProgramMachine& table,
                                                     AnimationStateMachine& machine) noexcept {
    Span<const AnimationProgramTransition> entries;
    if (!SliceTable(tables_.transitions, table.transitions, entries)) {
        return LinkCorrupt();
    }

    auto transitions = program_.arena_.TryNewArray<AnimationMachineTransition>(entries.Size());
    if (!transitions) {
        return Result<void>::Failure(transitions.Error());
    }

    for (uint32 index = 0; index < entries.Size(); ++index) {
        const AnimationProgramTransition& entry = entries[index];
        AnimationMachineTransition& transition = transitions.Value()[index];
        TransitionOwner& owner = transitionOwners_[table.transitions.first + index];
        // 한 전이를 두 상태 기계가 갖지 못한다.
        if (owner.transition != nullptr) {
            return LinkCorrupt();
        }

        owner.transition = &transition;
        owner.machine = machine.index;
        owner.index = index;
        if (entry.nodeType >= program_.nodeTypes_.Size() ||
            program_.nodeTypes_[entry.nodeType].type.kind != AnimationNodeKind::StateTransition ||
            entry.target >= table.states.count) {
            return LinkCorrupt();
        }

        ROCKS_ASSERT(program_.nodeTypes_[entry.nodeType].type.settingsSize == sizeof(transition));
        if (auto read = LinkNode(entry.nodeType, entry.properties, &transition); !read) {
            return Result<void>::Failure(read.Error());
        }

        transition.target = entry.target;
        transition.input = entry.input;
        if (auto linked = LinkCondition(entry.condition, transition.condition); !linked) {
            return linked;
        }
    }

    machines_[machine.index].transitions = transitions.Value();
    machine.transitions = transitions.Value();
    return Result<void>::Success();
}

bool AnimationProgramLinker::AreGraphInputsValid(const AnimationStateMachine& machine,
                                                 uint32 stateInputs,
                                                 usize poseInputs) const noexcept {
    uint32 next = stateInputs;
    for (const AnimationMachineTransition& transition : machine.transitions) {
        // 분기점으로 가는 전이는 섞지 않는다.
        const bool hasGraph = transition.mode == AnimationTransitionMode::Custom &&
                              !machine.states[transition.target].isJunction;
        if (transition.input != (hasGraph ? next : NoAnimationInput)) {
            return false;
        }

        next += hasGraph ? 1 : 0;
    }

    return next == poseInputs;
}

Result<void> AnimationProgramLinker::LinkStates(const AnimationProgramMachine& table,
                                                AnimationStateMachine& machine) noexcept {
    Span<const AnimationProgramState> entries;
    if (!SliceTable(tables_.states, table.states, entries)) {
        return LinkCorrupt();
    }

    auto states = program_.arena_.TryNewArray<AnimationMachineState>(entries.Size());
    if (!states) {
        return Result<void>::Failure(states.Error());
    }

    HashSet<Name> names(allocator_);
    uint32 inputs = 0;
    for (usize index = 0; index < entries.Size(); ++index) {
        const AnimationProgramState& entry = entries[index];
        AnimationMachineState& state = states.Value()[index];
        Span<const uint32> outgoing;
        if (entry.nodeType >= program_.nodeTypes_.Size() ||
            !SliceTable(tables_.outgoing, entry.outgoing, outgoing)) {
            return LinkCorrupt();
        }

        const AnimationNodeType& type = program_.nodeTypes_[entry.nodeType].type;
        const bool isJunction = type.kind == AnimationNodeKind::StateJunction;
        if (!isJunction && type.kind != AnimationNodeKind::State) {
            return LinkCorrupt();
        }

        for (const uint32 transition : outgoing) {
            // 분기점에는 재생이 없어 자동 전이가 볼 끝이 없다.
            if (transition >= machine.transitions.Size() ||
                (isJunction && machine.transitions[transition].automatic)) {
                return LinkCorrupt();
            }
        }

        ROCKS_ASSERT(type.settingsSize == sizeof(state));
        if (auto read = LinkNode(entry.nodeType, entry.properties, &state); !read) {
            return Result<void>::Failure(read.Error());
        }

        if (auto added = animation_program_machine::AddName(names, state.name); !added) {
            return added;
        }

        if (auto linked = LinkCondition(entry.condition, state.condition); !linked) {
            return linked;
        }

        auto copy = CopyToArena(program_.arena_, outgoing);
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        state.outgoing = copy.Value();
        state.isJunction = isJunction;
        if (isJunction) {
            ++machine.junctionCount;
        } else {
            state.input = inputs++;
        }
    }

    LinkedMachine& linked = machines_[machine.index];
    linked.states = states.Value();
    machine.states = states.Value();
    // 상태마다 pose 입력이 하나다. 분기점만 있는 상태 기계는 낼 pose가 없다.
    if (inputs == 0 ||
        !AreGraphInputsValid(machine, inputs, program_.poses_[linked.pose].poses.Size())) {
        return LinkCorrupt();
    }

    return Result<void>::Success();
}

Result<void> AnimationProgramLinker::LinkCondition(const AnimationProgramCondition& table,
                                                   AnimationCondition& out) noexcept {
    Span<const uint32> required;
    AnimationValueType type = AnimationValueType::Bool;
    if (!FindRequired(table.required, required) ||
        !FindType(table.value, static_cast<uint32>(resultTypes_.Size()), type) ||
        type != AnimationValueType::Bool) {
        return LinkCorrupt();
    }

    auto copy = CopyToArena(program_.arena_, required);
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    out.value = table.value;
    out.required = copy.Value();
    return Result<void>::Success();
}

// 상태마다 그 안의 재생을 모은다(16.8절). 저장한 pose는 읽는 노드가 모두 이 상태 안에 있을 때만
// 내려간다. 상태에 든 상태 기계의 전이 그래프는 재생을 세지 않고 지나가기만 한다. 그 그래프가 읽는
// 저장한 pose는 이 상태의 것이다.
Result<void> AnimationProgramLinker::FindPlayers() noexcept {
    struct SavedPose {
        // 읽는 노드의 수와, 지금 상태에서 만난 수다.
        uint32 readers = 0;
        uint32 met = 0;
        // 마지막으로 만난 상태의 표시다.
        uint32 mark = 0;
    };

    if (machines_.IsEmpty()) {
        return Result<void>::Success();
    }

    const Span<const AnimationPoseNode> poses = program_.poses_;
    Array<SavedPose> saved(allocator_);
    Array<uint32> pending(allocator_);
    Array<uint32> players(allocator_);
    if (auto sized = saved.TryResize(poses.Size()); !sized) {
        return sized;
    }

    for (const AnimationPoseNode& pose : poses) {
        if (pose.kind == AnimationNodeKind::UsePose) {
            ++saved[pose.poses[0]].readers;
        }
    }

    uint32 mark = 0;
    for (const LinkedMachine& linked : machines_) {
        for (AnimationMachineState& state : linked.states) {
            if (state.isJunction) {
                continue;
            }

            ++mark;
            players.Clear();
            pending.Clear();
            if (auto added = pending.TryPushBack(poses[linked.pose].poses[state.input]); !added) {
                return added;
            }

            while (!pending.IsEmpty()) {
                const uint32 node = pending[pending.Size() - 1];
                (void)pending.TryPopBack();
                const AnimationPoseNode& pose = poses[node];
                if (pose.kind == AnimationNodeKind::SavePose) {
                    SavedPose& entry = saved[node];
                    entry.met = entry.mark == mark ? entry.met + 1 : 1;
                    entry.mark = mark;
                    if (entry.met != entry.readers) {
                        continue;
                    }
                }

                const AnimationPoseFunctions& functions = program_.PoseFunctions(pose);
                if (pose.transition == NoAnimationTransition &&
                    functions.countsForRemainingTime != nullptr &&
                    functions.countsForRemainingTime(pose.settings)) {
                    if (auto added = players.TryPushBack(node); !added) {
                        return added;
                    }
                }

                if (auto added = pending.TryAppend(pose.poses); !added) {
                    return added;
                }
            }

            algo::Sort(players.View(),
                       [](uint32 left, uint32 right) noexcept { return left < right; });
            auto copy = CopyToArena(program_.arena_, Span<const uint32>(players.View()));
            if (!copy) {
                return Result<void>::Failure(copy.Error());
            }

            state.players = copy.Value();
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
