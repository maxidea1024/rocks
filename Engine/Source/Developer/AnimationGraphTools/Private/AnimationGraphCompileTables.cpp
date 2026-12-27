#include "AnimationGraphCompilation.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <Core/Algorithms.h>
#include <Platform/Memory.h>

// 순서를 정하고 프로그램의 표를 채운다. 여기부터 그래프에는 순환도 빈 자세 입력도 없다.
namespace rocks {

uint64
AnimationGraphCompilation::ConstantKeyHash::operator()(const ConstantKey& key) const noexcept {
    uint64 hash = static_cast<uint64>(key.type);
    for (uint32 index = 0; index < AnimationValueSlot::ComponentCount; ++index) {
        hash = HashCombine(hash, platform::BitCast<uint32>(key.slot.Component(index)));
    }

    return hash;
}

// 입력을 거꾸로 방문하고 늦게 끝난 노드부터 놓는다. 받는 노드가 주는 노드보다 앞에 오고, 한 노드의
// 입력은 핀 순서대로 놓이고, 저장한 자세는 그것을 읽는 노드가 모두 앞에 온다.
Result<void> AnimationGraphCompilation::OrderPoses() noexcept {
    ResetVisits();
    stack_.Clear();
    nodes_[output_].visit = Visit::Done;
    if (auto pushed = stack_.TryPushBack(Frame{output_, 0}); !pushed) {
        return pushed;
    }

    while (!stack_.IsEmpty()) {
        Frame& frame = stack_[stack_.Size() - 1];
        const Span<const Input> inputs = InputsOf(frame.node);
        if (frame.next == inputs.Size()) {
            if (auto pushed = poseOrder_.TryPushBack(uint32(frame.node)); !pushed) {
                return pushed;
            }

            (void)stack_.TryPopBack();
            continue;
        }

        const Input& input = InputToVisit(frame.node, frame.next++);
        if (!IsPoseInput(frame.node, input) || nodes_[input.source].visit == Visit::Done) {
            continue;
        }

        nodes_[input.source].visit = Visit::Done;
        if (auto pushed = stack_.TryPushBack(Frame{input.source, 0}); !pushed) {
            return pushed;
        }
    }

    const usize count = poseOrder_.Size();
    for (usize index = 0; index < count / 2; ++index) {
        const uint32 other = poseOrder_[count - 1 - index];
        poseOrder_[count - 1 - index] = poseOrder_[index];
        poseOrder_[index] = other;
    }

    for (uint32 index = 0; index < count; ++index) {
        nodes_[poseOrder_[index]].pose = index;
    }

    return count > AnimationMaxNodes ? ReportTooLarge() : Result<void>::Success();
}

// 뒤의 입력부터다. 상태 기계는 상태를 모두 방문한 뒤에 전이 그래프를 방문한다. 그러면 표에서 전이
// 그래프가 상태들보다 앞에 놓이고, 뒤에서부터 정하는 자세의 종류를 상태들에서 받을 수 있다.
const AnimationGraphCompilation::Input&
AnimationGraphCompilation::InputToVisit(uint32 index, uint32 at) const noexcept {
    const Span<const Input> inputs = InputsOf(index);
    const auto count = static_cast<uint32>(inputs.Size());
    const uint32 states = KindOf(index) == AnimationNodeKind::StateMachine
                              ? machines_[nodes_[index].machineItem].stateInputs
                              : count;
    return at < states ? inputs[states - 1 - at] : inputs[count - 1 - (at - states)];
}

Result<void> AnimationGraphCompilation::BuildCommands() noexcept {
    ResetVisits();
    for (const uint32 index : poseOrder_) {
        for (const Input& input : InputsOf(index)) {
            if (!IsValueInput(index, input) || input.source == None) {
                continue;
            }

            if (auto appended = AppendCommands(input.source); !appended) {
                return appended;
            }
        }
    }

    for (const uint32 index : reached_) {
        if (KindOf(index) != AnimationNodeKind::ConditionOutput ||
            InputsOf(index)[0].source == None) {
            continue;
        }

        if (auto appended = AppendCommands(InputsOf(index)[0].source); !appended) {
            return appended;
        }
    }

    return tables_.commands.Size() > AnimationMaxNodes ? ReportTooLarge() : Result<void>::Success();
}

// root와 그 입력을 만드는 명령을 더한다. 입력이 앞에 온다.
Result<void> AnimationGraphCompilation::AppendCommands(uint32 root) noexcept {
    if (nodes_[root].visit == Visit::Done) {
        return Result<void>::Success();
    }

    nodes_[root].visit = Visit::Done;
    stack_.Clear();
    if (auto pushed = stack_.TryPushBack(Frame{root, 0}); !pushed) {
        return pushed;
    }

    while (!stack_.IsEmpty()) {
        Frame& frame = stack_[stack_.Size() - 1];
        const Span<const Input> inputs = InputsOf(frame.node);
        if (frame.next == inputs.Size()) {
            const uint32 node = frame.node;
            (void)stack_.TryPopBack();
            if (nodes_[node].type->kind != AnimationNodeKind::Value) {
                continue;
            }

            if (auto appended = AppendCommand(node); !appended) {
                return appended;
            }

            continue;
        }

        const uint32 source = inputs[frame.next++].source;
        if (source == None || nodes_[source].visit == Visit::Done) {
            continue;
        }

        nodes_[source].visit = Visit::Done;
        if (auto pushed = stack_.TryPushBack(Frame{source, 0}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::AppendCommand(uint32 index) noexcept {
    Node& node = nodes_[index];
    AnimationProgramCommand command;
    auto type = AppendNodeType(*node.type);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    command.nodeType = type.Value();
    if (auto appended = AppendInputs(index, command.inputs); !appended) {
        return appended;
    }

    if (auto appended = AppendProperties(index, command.properties); !appended) {
        return appended;
    }

    node.command = static_cast<uint32>(tables_.commands.Size());
    node.firstResult = resultCount_;
    for (const Pin& pin : PinsOf(index)) {
        resultCount_ += pin.type.input ? 0 : 1;
    }

    return tables_.commands.TryPushBack(command);
}

Result<void> AnimationGraphCompilation::BuildPoses() noexcept {
    for (const uint32 index : poseOrder_) {
        const Node& node = nodes_[index];
        AnimationProgramPose pose;
        auto type = AppendNodeType(*node.type);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        pose.nodeType = type.Value();
        pose.space = *node.space;
        pose.poses.first = static_cast<uint32>(tables_.poseInputs.Size());
        pose.required.first = static_cast<uint32>(tables_.requiredCommands.Size());
        for (const Input& input : InputsOf(index)) {
            if (IsPoseInput(index, input)) {
                if (auto pushed = tables_.poseInputs.TryPushBack(uint32(nodes_[input.source].pose));
                    !pushed) {
                    return pushed;
                }

                continue;
            }

            if (input.source == None) {
                continue;
            }

            if (auto appended = AppendRequired(index, input.source); !appended) {
                return appended;
            }
        }

        pose.poses.count = static_cast<uint32>(tables_.poseInputs.Size()) - pose.poses.first;
        pose.required.count =
            static_cast<uint32>(tables_.requiredCommands.Size()) - pose.required.first;
        if (tables_.requiredCommands.Size() > AnimationMaxRequiredCommands) {
            return ReportTooLarge();
        }

        algo::Sort(tables_.requiredCommands.View().Slice(pose.required.first, pose.required.count));
        if (auto appended = AppendInputs(index, pose.inputs); !appended) {
            return appended;
        }

        if (auto appended = AppendProperties(index, pose.properties); !appended) {
            return appended;
        }

        if (auto pushed = tables_.poses.TryPushBack(pose); !pushed) {
            return pushed;
        }
    }

    return tables_.constants.Size() > AnimationMaxNodes ? ReportTooLarge()
                                                        : Result<void>::Success();
}

Result<void> AnimationGraphCompilation::BuildMachines() noexcept {
    // 표는 자세의 번호 순이다.
    algo::Sort(machines_.View(), [this](const Machine& left, const Machine& right) noexcept {
        return nodes_[left.node].pose < nodes_[right.node].pose;
    });
    for (const Machine& machine : machines_) {
        if (auto built = BuildMachine(machine); !built) {
            return built;
        }
    }

    // 전이의 번호가 모두 정해졌다.
    for (const uint32 index : poseOrder_) {
        if (IsInTransitionGraph(index)) {
            const uint32 owner = scopes_[nodes_[index].scope].owner;
            tables_.poses[nodes_[index].pose].transition = nodes_[owner].transition;
        }
    }

    const bool tooLarge = tables_.states.Size() > AnimationMaxNodes ||
                          tables_.transitions.Size() > AnimationMaxNodes ||
                          tables_.outgoing.Size() > AnimationMaxRequiredCommands ||
                          tables_.requiredCommands.Size() > AnimationMaxRequiredCommands ||
                          tables_.constants.Size() > AnimationMaxNodes;
    return tooLarge ? ReportTooLarge() : Result<void>::Success();
}

Result<void> AnimationGraphCompilation::BuildMachine(const Machine& machine) noexcept {
    AnimationProgramMachine out;
    out.pose = nodes_[machine.node].pose;
    out.entry = machine.entry;
    out.states = {static_cast<uint32>(tables_.states.Size()), machine.states.count};
    out.transitions = {static_cast<uint32>(tables_.transitions.Size()), machine.transitions.count};
    for (const MachineState& state : StatesOf(machine)) {
        auto type = AppendNodeType(*nodes_[state.node].type);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        AnimationProgramState entry;
        entry.nodeType = type.Value();
        entry.outgoing.first = static_cast<uint32>(tables_.outgoing.Size());
        entry.outgoing.count = state.outgoing.count;
        if (auto appended = tables_.outgoing.TryAppend(OutgoingOf(state)); !appended) {
            return appended;
        }

        if (auto appended = AppendProperties(state.node, entry.properties); !appended) {
            return appended;
        }

        if (auto appended = AppendCondition(state.isJunction ? state.node : None, entry.condition);
            !appended) {
            return appended;
        }

        if (auto pushed = tables_.states.TryPushBack(entry); !pushed) {
            return pushed;
        }
    }

    uint32 nextInput = machine.stateInputs;
    for (const MachineTransition& transition : TransitionsOf(machine)) {
        if (auto built = BuildTransition(transition, nextInput); !built) {
            return built;
        }
    }

    return tables_.machines.TryPushBack(out);
}

// nextInput은 전이 그래프의 결과를 받을 다음 pose 입력이다.
Result<void> AnimationGraphCompilation::BuildTransition(const MachineTransition& transition,
                                                        uint32& nextInput) noexcept {
    auto type = AppendNodeType(*nodes_[transition.node].type);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    AnimationProgramTransition entry;
    entry.nodeType = type.Value();
    entry.target = transition.target;
    entry.input = transition.custom ? nextInput++ : NoAnimationInput;
    if (auto appended = AppendProperties(transition.node, entry.properties); !appended) {
        return appended;
    }

    if (auto appended =
            AppendCondition(transition.automatic ? None : transition.node, entry.condition);
        !appended) {
        return appended;
    }

    nodes_[transition.node].transition = static_cast<uint32>(tables_.transitions.Size());
    return tables_.transitions.TryPushBack(entry);
}

Result<void> AnimationGraphCompilation::AppendCondition(uint32 owner,
                                                        AnimationProgramCondition& out) noexcept {
    out.required = {static_cast<uint32>(tables_.requiredCommands.Size()), 0};
    if (owner == None) {
        if (falseValue_ == None) {
            auto added = AddValue(AnimationValueType::Bool, AnimationGraphValue());
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            falseValue_ = added.Value();
        }

        auto constant = AppendConstant(falseValue_);
        if (!constant) {
            return Result<void>::Failure(constant.Error());
        }

        out.value = constant.Value();
        return Result<void>::Success();
    }

    const uint32 result = OwnedResultOf(owner);
    const Input& input = InputsOf(result)[0];
    auto value = ValueOf(input);
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    out.value = value.Value();
    if (input.source == None) {
        return Result<void>::Success();
    }

    if (auto appended = AppendRequired(result, input.source); !appended) {
        return appended;
    }

    out.required.count = static_cast<uint32>(tables_.requiredCommands.Size()) - out.required.first;
    algo::Sort(tables_.requiredCommands.View().Slice(out.required.first, out.required.count));
    return Result<void>::Success();
}

// 필요 목록에 root와 그 아래의 명령을 한 번씩 더한다. 순서는 부르는 쪽이 맞춘다. user는 목록을 쓰는
// 노드이고 목록마다 다르다.
Result<void> AnimationGraphCompilation::AppendRequired(uint32 user, uint32 root) noexcept {
    stack_.Clear();
    if (auto pushed = stack_.TryPushBack(Frame{root, 0}); !pushed) {
        return pushed;
    }

    while (!stack_.IsEmpty() && tables_.requiredCommands.Size() <= AnimationMaxRequiredCommands) {
        const uint32 index = stack_[stack_.Size() - 1].node;
        (void)stack_.TryPopBack();
        Node& node = nodes_[index];
        if (node.command == None || node.requiredBy == user) {
            continue;
        }

        node.requiredBy = user;
        if (auto pushed = tables_.requiredCommands.TryPushBack(uint32(node.command)); !pushed) {
            return pushed;
        }

        for (const Input& input : InputsOf(index)) {
            if (input.source == None) {
                continue;
            }

            if (auto pushed = stack_.TryPushBack(Frame{input.source, 0}); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::AppendInputs(uint32 index,
                                                     AnimationProgramRange& out) noexcept {
    out.first = static_cast<uint32>(tables_.valueInputs.Size());
    for (const Input& input : InputsOf(index)) {
        if (!IsValueInput(index, input)) {
            continue;
        }

        auto value = ValueOf(input);
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        if (auto pushed = tables_.valueInputs.TryPushBack(value.Value()); !pushed) {
            return pushed;
        }
    }

    out.count = static_cast<uint32>(tables_.valueInputs.Size()) - out.first;
    return Result<void>::Success();
}

Result<AnimationValueRef> AnimationGraphCompilation::ValueOf(const Input& input) noexcept {
    using Found = Result<AnimationValueRef>;
    if (input.source == None) {
        return AppendConstant(input.value);
    }

    const Node& source = nodes_[input.source];
    if (source.constant != None) {
        return AppendConstant(source.constant);
    }

    return Found::Success(
        source.parameter != None
            ? AnimationValueRef::Make(AnimationValueTable::Parameter, source.parameter)
            : AnimationValueRef::Make(AnimationValueTable::Result,
                                      source.firstResult + input.output));
}

Result<AnimationValueRef> AnimationGraphCompilation::AppendConstant(uint32 value) noexcept {
    using Found = Result<AnimationValueRef>;
    const Value& source = values_[value];
    const auto next = static_cast<uint32>(tables_.constants.Size());
    auto added = constants_.FindOrAdd(
        ConstantKey{source.type, MakeAnimationValueSlot(source.type, source.value)}, uint32(next));
    if (!added) {
        return Found::Failure(added.Error());
    }

    const uint32 index = *added.Value().value;
    if (index == next) {
        if (auto pushed =
                tables_.constants.TryPushBack(AnimationProgramConstant{source.type, source.value});
            !pushed) {
            return Found::Failure(pushed.Error());
        }
    }

    return Found::Success(AnimationValueRef::Make(AnimationValueTable::Constant, index));
}

Result<void> AnimationGraphCompilation::AppendProperties(uint32 index,
                                                         AnimationProgramRange& out) noexcept {
    const Span<const uint8> bytes = PropertiesOf(index);
    out.first = static_cast<uint32>(tables_.properties.Size());
    out.count = static_cast<uint32>(bytes.Size());
    return tables_.properties.TryAppend(bytes);
}

Result<uint32> AnimationGraphCompilation::AppendNodeType(const AnimationNodeType& type) noexcept {
    for (uint32 index = 0; index < nodeTypes_.Size(); ++index) {
        if (nodeTypes_[index] == &type) {
            return Result<uint32>::Success(index);
        }
    }

    const auto index = static_cast<uint32>(nodeTypes_.Size());
    if (auto pushed = nodeTypes_.TryPushBack(&type); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    AnimationProgramNodeType entry;
    entry.key = type.key;
    entry.version = type.version;
    auto pushed = tables_.nodeTypes.TryPushBack(entry);
    return pushed ? Result<uint32>::Success(index) : Result<uint32>::Failure(pushed.Error());
}

Result<void> AnimationGraphCompilation::ReportTooLarge() noexcept {
    return Report(Code::ProgramTooLarge, None, Name(), "The compiled graph is too large");
}

} // namespace rocks
