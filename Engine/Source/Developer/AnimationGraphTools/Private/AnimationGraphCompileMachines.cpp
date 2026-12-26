#include "AnimationGraphCompilation.h"

#include "AnimationValueRecord.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/Nodes/AnimationStateTransitionProperties.h>
#include <AnimationGraphTools/AnimationGraphCatalog.h>
#include <Base/InitializerList.h>
#include <Core/Algorithms.h>
#include <NodeGraph/NodePropertyReader.h>

// 상태 기계 그래프를 상태와 전이로 읽는다(Docs/Design/AnimationGraph 16.5절).
namespace rocks {

namespace {

struct MachineTransitionFields {
    bool disabled = false;
    bool automatic = false;
    bool onlyWhenActive = false;
    bool requiresSyncGroup = false;
    int64 priority = 0;
    float minTimeBeforeReentry = 0.0f;
    int64 mode = 0;
};

template <typename T>
Result<void> AssignMachineField(Result<T> read, T& out) noexcept {
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    out = read.Value();
    return Result<void>::Success();
}

Result<MachineTransitionFields>
ReadMachineTransition(nodegraph::NodePropertyReader& reader) noexcept {
    using Read = Result<MachineTransitionFields>;
    const AnimationStateTransitionProperties defaults;
    MachineTransitionFields out;
    const Result<void> reads[] = {
        AssignMachineField(reader.ReadBool("disabled", defaults.disabled), out.disabled),
        AssignMachineField(reader.ReadBool("automatic", defaults.automatic), out.automatic),
        AssignMachineField(reader.ReadBool("onlyWhenActive", defaults.onlyWhenActive),
                           out.onlyWhenActive),
        AssignMachineField(reader.ReadInteger("priority", defaults.priority), out.priority),
        AssignMachineField(reader.ReadFloat("minTimeBeforeReentry", defaults.minTimeBeforeReentry),
                           out.minTimeBeforeReentry),
        AssignMachineField(reader.ReadInteger("mode", static_cast<int64>(defaults.mode)), out.mode),
    };
    for (const Result<void>& read : reads) {
        if (!read) {
            return Read::Failure(read.Error());
        }
    }

    const auto syncGroup = reader.ReadText("requiredSyncGroup");
    if (!syncGroup) {
        return Read::Failure(syncGroup.Error());
    }

    out.requiresSyncGroup = !NameTextEquals(syncGroup.Value(), StringView());
    return Read::Success(out);
}

constexpr bool IsMachineState(AnimationNodeKind kind) noexcept {
    return kind == AnimationNodeKind::State || kind == AnimationNodeKind::StateJunction;
}

// 전이의 끝이 될 수 있는 종류다.
constexpr bool IsMachineStateEnd(AnimationNodeKind kind) noexcept {
    return IsMachineState(kind) || kind == AnimationNodeKind::StateAlias;
}

} // namespace

Result<void> AnimationGraphCompilation::OpenMachine(uint32 index) noexcept {
    const uint32 owned = nodes_[index].owned;
    if (owned == None || scopes_[owned].role != AnimationGraphRole::StateMachine) {
        return Report(Code::MissingSubgraph, index, Name(), "The state machine has no graph");
    }

    Machine machine;
    machine.node = index;
    machine.scope = owned;
    machine.states.first = static_cast<uint32>(machineStates_.Size());
    machine.transitions.first = static_cast<uint32>(machineTransitions_.Size());
    machine.aliases.first = static_cast<uint32>(machineAliases_.Size());
    nodes_[index].machineItem = static_cast<uint32>(machines_.Size());
    Name name;
    if (auto read = ReadMachineName(index, machineNames_, nodes_[index].machineItem, name); !read) {
        return read;
    }

    stateNames_.Clear();
    const Scope scope = scopes_[owned];
    for (uint32 at = 0; at < scope.nodes.count; ++at) {
        if (auto opened = OpenMachineItem(machine, scope.nodes.first + at); !opened) {
            return opened;
        }
    }

    for (uint32 at = 0; at < machine.aliases.count; ++at) {
        if (auto resolved = ResolveAlias(machine, machine.aliases.first + at); !resolved) {
            return resolved;
        }
    }

    for (const nodegraph::GraphEdge& edge : scope.graph->edges) {
        if (auto read = ReadMachineEdge(machine, edge); !read) {
            return read;
        }
    }

    bool hasState = false;
    for (const MachineState& state : StatesOf(machine)) {
        hasState = hasState || !state.isJunction;
    }

    if (!hasState) {
        return Report(Code::MissingState, index, Name(), "The state machine has no state");
    }

    if (auto resolved = ResolveEntry(machine); !resolved) {
        return resolved;
    }

    for (MachineTransition& transition : TransitionsOf(machine)) {
        if (auto resolved = ResolveTarget(machine, transition); !resolved) {
            return resolved;
        }

        if (auto reached = ReachTransitionGraph(machine, transition); !reached) {
            return reached;
        }
    }

    if (auto collected = CollectOutgoing(machine); !collected) {
        return collected;
    }

    if (auto found = FindReachable(machine); !found) {
        return found;
    }

    return machines_.TryPushBack(machine);
}

Result<void> AnimationGraphCompilation::OpenMachineItem(Machine& machine, uint32 index) noexcept {
    if (auto opened = Open(index); !opened) {
        return opened;
    }

    if (nodes_[index].type == nullptr) {
        return Result<void>::Success();
    }

    switch (KindOf(index)) {
    case AnimationNodeKind::State:
    case AnimationNodeKind::StateJunction:
        return OpenState(machine, index);
    case AnimationNodeKind::StateTransition:
        return OpenTransition(machine, index);
    case AnimationNodeKind::StateAlias:
        return OpenAlias(machine, index);
    default:
        return Reach(index);
    }
}

Result<void> AnimationGraphCompilation::OpenState(Machine& machine, uint32 index) noexcept {
    MachineState state;
    state.node = index;
    state.isJunction = KindOf(index) == AnimationNodeKind::StateJunction;
    if (auto read = ReadMachineName(index, stateNames_, machine.states.count, state.name); !read) {
        return read;
    }

    nodes_[index].machineItem = machine.states.count++;
    if (auto pushed = machineStates_.TryPushBack(state); !pushed) {
        return pushed;
    }

    if (auto reached = Reach(index); !reached) {
        return reached;
    }

    return ReachOwnedResult(index, state.isJunction ? AnimationGraphRole::Condition
                                                    : AnimationGraphRole::State);
}

Result<void> AnimationGraphCompilation::OpenAlias(Machine& machine, uint32 index) noexcept {
    auto reader = OpenAnimationNodeProperties(*nodes_[index].type, PropertiesOf(index), allocator_);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto allStates = reader.Value().ReadBool("allStates", false);
    if (!allStates) {
        return ReportUnless(allStates.Error(), Code::InvalidProperties, index, Name(),
                            "The node properties are not valid");
    }

    MachineAlias alias;
    alias.node = index;
    alias.allStates = allStates.Value();
    nodes_[index].machineItem = machine.aliases.count++;
    if (auto pushed = machineAliases_.TryPushBack(alias); !pushed) {
        return pushed;
    }

    return Reach(index);
}

Result<void> AnimationGraphCompilation::OpenTransition(Machine& machine, uint32 index) noexcept {
    auto reader = OpenAnimationNodeProperties(*nodes_[index].type, PropertiesOf(index), allocator_);
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto fields = ReadMachineTransition(reader.Value());
    if (!fields) {
        return ReportUnless(fields.Error(), Code::InvalidProperties, index, Name(),
                            "The node properties are not valid");
    }

    // 끈 전이는 조건까지 없는 것으로 본다.
    nodes_[index].disabled = fields.Value().disabled;
    if (nodes_[index].disabled) {
        return Result<void>::Success();
    }

    MachineTransition transition;
    transition.node = index;
    transition.priority = fields.Value().priority;
    transition.automatic = fields.Value().automatic;
    transition.guarded = fields.Value().onlyWhenActive || fields.Value().requiresSyncGroup ||
                         !(fields.Value().minTimeBeforeReentry < 0.0f);
    transition.custom = fields.Value().mode == static_cast<int64>(AnimationTransitionMode::Custom);
    nodes_[index].machineItem = machine.transitions.count++;
    if (auto pushed = machineTransitions_.TryPushBack(transition); !pushed) {
        return pushed;
    }

    if (auto reached = Reach(index); !reached) {
        return reached;
    }

    // 자동 전이는 조건 그래프를 보지 않는다.
    return transition.automatic ? Result<void>::Success()
                                : ReachOwnedResult(index, AnimationGraphRole::Condition);
}

Result<void> AnimationGraphCompilation::ReachOwnedResult(uint32 index,
                                                         AnimationGraphRole role) noexcept {
    const uint32 owned = nodes_[index].owned;
    if (owned == None || scopes_[owned].role != role) {
        return Report(Code::MissingSubgraph, index, Name(),
                      role == AnimationGraphRole::Condition
                          ? StringView("The node has no condition graph")
                          : StringView("The state has no pose graph"));
    }

    return Reach(scopes_[owned].result);
}

Result<void> AnimationGraphCompilation::ReadMachineName(uint32 index, HashMap<Name, uint32>& used,
                                                        uint32 item, Name& out) noexcept {
    const Node& node = nodes_[index];
    auto text = ReadAnimationNodeName(*node.graph, *node.type, allocator_);
    if (!text) {
        return ReportUnless(text.Error(), Code::InvalidProperties, index, Name(),
                            "The name of the node cannot be read");
    }

    auto name = names_.TryIntern(text.Value());
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (name.Value().IsNone()) {
        return Report(Code::EmptyName, index, Name(), "The node has no name");
    }

    // 상태의 이름은 경로에 들지 않는다.
    if (KindOf(index) == AnimationNodeKind::StateMachine) {
        bool isValid = true;
        if (auto checked = CheckPathName(index, Name(), text.Value(), isValid);
            !checked || !isValid) {
            return checked;
        }
    }

    out = name.Value();
    auto added = used.FindOrAdd(name.Value(), uint32(item));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    return added.Value().outcome != InsertOutcome::AlreadyPresent
               ? Result<void>::Success()
               : ReportFormat(Code::DuplicateName, index, Name(),
                              KindOf(index) == AnimationNodeKind::StateMachine
                                  ? StringView("Another state machine is also named '{}'")
                                  : StringView("Another state is also named '{}'"),
                              text.Value());
}

Result<void> AnimationGraphCompilation::ResolveAlias(Machine& machine, uint32 index) noexcept {
    const uint32 node = machineAliases_[index].node;
    AnimationProgramRange range{static_cast<uint32>(aliasStates_.Size()), 0};
    if (machineAliases_[index].allStates) {
        // 모든 상태를 가리키는 별칭은 목록 하나를 함께 쓴다.
        if (machine.allStates.count == 0) {
            for (uint32 state = 0; state < machine.states.count; ++state) {
                if (auto pushed = aliasStates_.TryPushBack(uint32(state)); !pushed) {
                    return pushed;
                }
            }

            range.count = machine.states.count;
            machine.allStates = range;
        }

        machineAliases_[index].states = machine.allStates;
        return Result<void>::Success();
    }

    Array<Guid> ids(allocator_);
    auto reader = OpenAnimationNodeProperties(*nodes_[node].type, PropertiesOf(node), allocator_);
    const Result<void> read = reader ? reader.Value().ReadGuidArray("states", ids)
                                     : Result<void>::Failure(reader.Error());
    if (!read) {
        return ReportUnless(read.Error(), Code::InvalidProperties, node, Name(),
                            "The node properties are not valid");
    }

    bool missing = false;
    for (const Guid& id : ids) {
        const uint32 found = IndexOf(id);
        if (found == None || nodes_[found].scope != machine.scope ||
            nodes_[found].type == nullptr || !IsMachineState(KindOf(found))) {
            missing = true;
            continue;
        }

        const uint32 item = nodes_[found].machineItem;
        MachineState& state = machineStates_[machine.states.first + item];
        if (state.alias == index) {
            continue;
        }

        state.alias = index;
        ++range.count;
        if (auto pushed = aliasStates_.TryPushBack(uint32(item)); !pushed) {
            return pushed;
        }
    }

    machineAliases_[index].states = range;
    if (range.count == 0) {
        return Warn(Code::AliasIncomplete, node, "The state alias does not stand for any state");
    }

    return missing ? Warn(Code::AliasIncomplete, node,
                          "The state alias refers to a state that is not in this state machine")
                   : Result<void>::Success();
}

Result<void> AnimationGraphCompilation::ReadMachineEdge(Machine& machine,
                                                        const nodegraph::GraphEdge& edge) noexcept {
    const uint32 from = IndexOf(edge.fromNode);
    const uint32 to = IndexOf(edge.toNode);
    if (from == None || to == None) {
        // 불변식(GI1)이 막는다.
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 여는 동안 진단한 노드와 끈 전이의 간선은 보지 않는다. 읽지 못한 전이와 별칭에는 번호가 없다.
    // 사라진 입력 핀은 OpenInputs가 알린다.
    const auto isSkipped = [this](uint32 index) noexcept {
        if (nodes_[index].type == nullptr) {
            return true;
        }

        const AnimationNodeKind kind = KindOf(index);
        return nodes_[index].machineItem == None && (kind == AnimationNodeKind::StateTransition ||
                                                     kind == AnimationNodeKind::StateAlias);
    };
    if (isSkipped(from) || isSkipped(to)) {
        // 끈 전이는 진단하지 않았다. 거기에만 이은 입구와 전이는 이어지지 않은 것으로 알린다.
        if (!nodes_[from].disabled && !nodes_[to].disabled) {
            MarkReportedEnd(machine, from, to);
        }

        return Result<void>::Success();
    }

    if (!HasPin(to, edge.toPin, true)) {
        return Result<void>::Success();
    }

    if (!HasPin(from, edge.fromPin, false)) {
        return Report(Code::RetainedPinConnected, from, edge.fromPin,
                      "The pin no longer exists. Disconnect it");
    }

    const AnimationNodeKind source = KindOf(from);
    const AnimationNodeKind target = KindOf(to);
    if (target == AnimationNodeKind::StateTransition && IsMachineStateEnd(source)) {
        TransitionsOf(machine)[nodes_[to].machineItem].from = from;
        return Result<void>::Success();
    }

    uint32* end = nullptr;
    if (IsMachineStateEnd(target) && source == AnimationNodeKind::StateTransition) {
        end = &TransitionsOf(machine)[nodes_[from].machineItem].to;
    } else if (IsMachineStateEnd(target) && source == AnimationNodeKind::StateEntry) {
        end = &machine.entryNode;
    }

    if (end == nullptr) {
        return Report(Code::TypeMismatch, to, edge.toPin,
                      "The pin is connected to a pin of another type");
    }

    if (*end != None) {
        return source == AnimationNodeKind::StateEntry
                   ? Report(Code::EntryNotConnected, from, edge.fromPin,
                            "The entry is connected to more than one state")
                   : Report(Code::TransitionNotConnected, from, edge.fromPin,
                            "The transition leads to more than one state");
    }

    *end = to;
    return Result<void>::Success();
}

void AnimationGraphCompilation::MarkReportedEnd(Machine& machine, uint32 from, uint32 to) noexcept {
    for (const uint32 index : {from, to}) {
        const Node& node = nodes_[index];
        if (node.type == nullptr) {
            continue;
        }

        if (node.type->kind == AnimationNodeKind::StateEntry) {
            machine.entryReported = true;
        } else if (node.type->kind == AnimationNodeKind::StateTransition &&
                   node.machineItem != None) {
            TransitionsOf(machine)[node.machineItem].endReported = true;
        }
    }
}

Result<void> AnimationGraphCompilation::ResolveEntry(Machine& machine) noexcept {
    const uint32 entry = scopes_[machine.scope].result;
    if (machine.entryNode == None && machine.entryReported) {
        return Result<void>::Success();
    }

    if (machine.entryNode == None) {
        return Report(Code::EntryNotConnected, entry, Name(),
                      "The entry is not connected to a state");
    }

    if (KindOf(machine.entryNode) == AnimationNodeKind::StateAlias) {
        return Report(Code::EntryNotConnected, entry, Name(),
                      "The entry must lead to a state, not to a state alias");
    }

    machine.entry = nodes_[machine.entryNode].machineItem;
    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::ResolveTarget(const Machine& machine,
                                                      MachineTransition& transition) noexcept {
    if (transition.from == None || transition.to == None) {
        if (transition.endReported) {
            return Result<void>::Success();
        }

        return Report(Code::TransitionNotConnected, transition.node, Name(),
                      "The transition must connect two states");
    }

    const uint32 item = nodes_[transition.to].machineItem;
    if (KindOf(transition.to) != AnimationNodeKind::StateAlias) {
        transition.target = item;
        return Result<void>::Success();
    }

    const MachineAlias& alias = machineAliases_[machine.aliases.first + item];
    if (alias.allStates || alias.states.count != 1) {
        return Report(Code::AliasNotSingle, transition.node, Name(),
                      "A transition can only lead to a state alias that stands for one state");
    }

    transition.target = aliasStates_[alias.states.first];
    return Result<void>::Success();
}

Result<void>
AnimationGraphCompilation::ReachTransitionGraph(const Machine& machine,
                                                MachineTransition& transition) noexcept {
    // 끝을 찾지 못한 전이는 이미 진단했고, 분기점으로 가는 전이는 섞지 않는다.
    transition.custom = transition.custom && transition.target != None &&
                        !StatesOf(machine)[transition.target].isJunction;
    if (!transition.custom) {
        return Result<void>::Success();
    }

    return nodes_[transition.node].transitionGraph == None
               ? Report(Code::MissingSubgraph, transition.node, Name(),
                        "The transition blends with its own graph, but it has no transition graph")
               : Reach(TransitionResultOf(transition.node));
}

// 전이가 떠나는 상태들이다. 별칭이 아니면 하나다.
Span<const uint32>
AnimationGraphCompilation::SourcesOf(const Machine& machine,
                                     const MachineTransition& transition) const noexcept {
    const uint32& item = nodes_[transition.from].machineItem;
    if (KindOf(transition.from) != AnimationNodeKind::StateAlias) {
        return Span<const uint32>(&item, 1);
    }

    const AnimationProgramRange states = machineAliases_[machine.aliases.first + item].states;
    return aliasStates_.View().Slice(states.first, states.count);
}

// 상태마다 나가는 전이를 우선순위 순으로 모은다. 우선순위가 같으면 노드 id 순이다.
Result<void> AnimationGraphCompilation::CollectOutgoing(const Machine& machine) noexcept {
    const Span<const MachineTransition> transitions = TransitionsOf(machine);
    // 별칭 때문에 목록은 전이의 수보다 훨씬 커질 수 있다. 만들기 전에 센다.
    uint64 total = machineOutgoing_.Size();
    for (const MachineTransition& transition : transitions) {
        total += transition.target != None ? SourcesOf(machine, transition).Size() : 0;
    }

    if (total > AnimationMaxRequiredCommands) {
        return Report(Code::ProgramTooLarge, machine.node, Name(),
                      "The state machine has too many transitions");
    }

    Array<uint32> order(allocator_);
    if (auto sized = order.TryResize(transitions.Size()); !sized) {
        return sized;
    }

    for (uint32 at = 0; at < order.Size(); ++at) {
        order[at] = at;
    }

    algo::Sort(order.View(), [&](uint32 left, uint32 right) noexcept {
        const int64 first = transitions[left].priority;
        const int64 second = transitions[right].priority;
        return first != second ? first < second : left < right;
    });
    links_.Clear();
    for (const uint32 transition : order) {
        if (auto added = AddLinks(machine, transition); !added) {
            return added;
        }
    }

    // 계수 정렬이다. 한 상태 안에서는 links_의 순서다.
    const Span<MachineState> states = StatesOf(machine);
    for (const MachineLink& link : links_) {
        ++states[link.state].outgoing.count;
    }

    auto first = static_cast<uint32>(machineOutgoing_.Size());
    if (auto sized = machineOutgoing_.TryResize(first + links_.Size()); !sized) {
        return sized;
    }

    for (MachineState& state : states) {
        state.outgoing.first = first;
        first += state.outgoing.count;
        state.outgoing.count = 0;
    }

    for (const MachineLink& link : links_) {
        AnimationProgramRange& outgoing = states[link.state].outgoing;
        machineOutgoing_[outgoing.first + outgoing.count++] = link.transition;
    }

    return Result<void>::Success();
}

// 전이가 떠나는 상태마다 하나씩 더한다.
Result<void> AnimationGraphCompilation::AddLinks(const Machine& machine,
                                                 uint32 transition) noexcept {
    const MachineTransition& entry = TransitionsOf(machine)[transition];
    if (entry.target == None) {
        return Result<void>::Success();
    }

    const bool allStates =
        KindOf(entry.from) == AnimationNodeKind::StateAlias &&
        machineAliases_[machine.aliases.first + nodes_[entry.from].machineItem].allStates;
    for (const uint32 source : SourcesOf(machine, entry)) {
        if (entry.automatic && StatesOf(machine)[source].isJunction) {
            // "모든 상태"에는 분기점이 저절로 든다. 고른 것이 아니므로 조용히 뺀다.
            if (allStates) {
                continue;
            }

            return Report(Code::AutomaticFromJunction, entry.node, Name(),
                          "An automatic transition cannot leave a junction. A junction has nothing "
                          "to play to its end");
        }

        if (auto pushed = links_.TryPushBack(MachineLink{source, transition}); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 입구에서 전이를 따라 닿는 상태를 적는다. 조건은 보지 않는다.
Result<void> AnimationGraphCompilation::FindReachable(const Machine& machine) noexcept {
    if (machine.entry == None) {
        return Result<void>::Success();
    }

    const Span<MachineState> states = StatesOf(machine);
    const Span<const MachineTransition> transitions = TransitionsOf(machine);
    stack_.Clear();
    states[machine.entry].reachable = true;
    if (auto pushed = stack_.TryPushBack(Frame{machine.entry, 0}); !pushed) {
        return pushed;
    }

    while (!stack_.IsEmpty()) {
        const uint32 from = stack_[stack_.Size() - 1].node;
        (void)stack_.TryPopBack();
        for (const uint32 transition : OutgoingOf(states[from])) {
            const uint32 target = transitions[transition].target;
            if (states[target].reachable) {
                continue;
            }

            states[target].reachable = true;
            if (auto pushed = stack_.TryPushBack(Frame{target, 0}); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::LinkMachineInputs() noexcept {
    for (Machine& machine : machines_) {
        const auto first = static_cast<uint32>(inputs_.Size());
        for (const MachineState& state : StatesOf(machine)) {
            if (state.isJunction) {
                continue;
            }

            if (auto appended = AppendMachineInput(OwnedResultOf(state.node)); !appended) {
                return appended;
            }
        }

        machine.stateInputs = static_cast<uint32>(inputs_.Size()) - first;
        for (const MachineTransition& transition : TransitionsOf(machine)) {
            if (!transition.custom) {
                continue;
            }

            if (auto appended = AppendMachineInput(TransitionResultOf(transition.node));
                !appended) {
                return appended;
            }
        }

        nodes_[machine.node].inputs = {first, static_cast<uint32>(inputs_.Size()) - first};
    }

    return Result<void>::Success();
}

Result<void> AnimationGraphCompilation::AppendMachineInput(uint32 result) noexcept {
    Input input;
    input.source = InputsOf(result)[0].source;
    return inputs_.TryPushBack(input);
}

} // namespace rocks
