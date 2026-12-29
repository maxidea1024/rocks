#include "ControlRigCompilation.h"

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgramLimits.h>
#include <ControlRig/RigSettingsReader.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Algorithms.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <NodeGraph/GraphNameOrder.h>
#include <NodeGraph/NodePropertyReader.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 이벤트에서 닿는 노드를 열고 핀 사이의 연결을 찾는다. 닿지 않는 노드는 열지 않으므로 고치는 중인
// 노드가 있어도 컴파일된다.
namespace rocks {

namespace {

RigEvent EventOf(ControlRigFlowKind kind) noexcept {
    switch (kind) {
    case ControlRigFlowKind::Construction:
        return RigEvent::Construction;
    case ControlRigFlowKind::Backward:
        return RigEvent::Backward;
    case ControlRigFlowKind::Interaction:
        return RigEvent::Interaction;
    case ControlRigFlowKind::PostConstruction:
        return RigEvent::PostConstruction;
    case ControlRigFlowKind::PreForward:
        return RigEvent::PreForward;
    case ControlRigFlowKind::PostForward:
        return RigEvent::PostForward;
    case ControlRigFlowKind::Connect:
        return RigEvent::Connect;
    case ControlRigFlowKind::NamedEvent:
        return RigEvent::Named;
    default:
        return RigEvent::Forward;
    }
}

} // namespace

Result<Optional<Name>> ControlRigCompilation::ReadNodeName(uint32 node) noexcept {
    using Read = Result<Optional<Name>>;
    auto properties = OpenRigNodeProperties(
        nodes_[node].type->Properties()(), nodes_[node].graph->properties.bytes.View(), allocator_);
    auto text = properties ? properties.Value().ReadText("name")
                           : Result<StringView>::Failure(properties.Error());
    if (!text) {
        if (!IsControlRigDocumentError(text.Error())) {
            return Read::Failure(text.Error());
        }

        auto reported = Report(Code::InvalidProperties, node, Name(),
                               "The properties of the node cannot be read");
        return reported ? Read::Success(Optional<Name>()) : Read::Failure(reported.Error());
    }

    if (text.Value().IsEmpty()) {
        return Read::Success(Optional<Name>(Name()));
    }

    auto name = names_.TryIntern(text.Value());
    return name ? Read::Success(Optional<Name>(name.Value())) : Read::Failure(name.Error());
}

Result<void> ControlRigCompilation::AddEvent(uint32 node) noexcept {
    Event event;
    event.node = node;
    event.event = EventOf(nodes_[node].type->flow->kind);
    if (event.event != RigEvent::Named) {
        for (const Event& other : events_) {
            if (other.event == event.event) {
                return Report(Code::DuplicateEvent, node, Name(), "The rig already has this event");
            }
        }

        return events_.TryPushBack(event);
    }

    auto name = ReadNodeName(node);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (!name.Value().HasValue()) {
        return Result<void>::Success();
    }

    event.name = *name.Value();
    if (event.name.IsNone()) {
        return Report(Code::EmptyEventName, node, Name(), "The event has no name");
    }

    auto hasSeparator = HasSeparator(event.name);
    if (!hasSeparator) {
        return Result<void>::Failure(hasSeparator.Error());
    }

    if (hasSeparator.Value()) {
        return Report(Code::InvalidName, node, Name(), "The name of an event cannot contain '/'");
    }

    auto added = namedEvents_.FindOrAdd(event.name, uint32(node));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value().outcome == InsertOutcome::AlreadyPresent) {
        return Report(Code::DuplicateEvent, node, Name(), "Another event has the same name");
    }

    return events_.TryPushBack(event);
}

Result<void> ControlRigCompilation::FindEvents() noexcept {
    for (uint32 node = 0; node < nodes_.Size(); ++node) {
        const ControlRigCatalogNode* const type = nodes_[node].type;
        if (type == nullptr || type->flow == nullptr || !IsControlRigEvent(type->flow->kind)) {
            continue;
        }

        if (auto added = AddEvent(node); !added) {
            return added;
        }
    }

    if (events_.Size() > RigProgramLimits::Events) {
        return Report(Code::ProgramTooLarge, None, Name(), "The rig has too many events");
    }

    // 노드의 id와 무관한 차례다: 종류, 이름의 순서.
    Array<NameLease> texts(allocator_);
    Array<uint32> order(allocator_);
    for (uint32 index = 0; index < events_.Size(); ++index) {
        auto text = names_.Acquire(events_[index].name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        if (auto pushed = texts.TryPushBack(Move(text.Value())); !pushed) {
            return pushed;
        }

        if (auto pushed = order.TryPushBack(uint32(index)); !pushed) {
            return pushed;
        }
    }

    algo::Sort(order.View(), [&](uint32 left, uint32 right) noexcept {
        const RigEvent first = events_[left].event;
        const RigEvent second = events_[right].event;
        return first != second
                   ? first < second
                   : nodegraph::CompareNameText(texts[left].View(), texts[right].View()) < 0;
    });
    Array<Event> sorted(allocator_);
    if (auto reserved = sorted.TryReserve(events_.Size()); !reserved) {
        return reserved;
    }

    for (const uint32 index : order) {
        (void)sorted.TryPushBack(events_[index]);
    }

    events_ = Move(sorted);
    // 이제 이름은 이벤트의 번호를 가리킨다.
    for (uint32 index = 0; index < events_.Size(); ++index) {
        if (events_[index].event == RigEvent::Named) {
            *namedEvents_.Find(events_[index].name) = index;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::Reach(uint32 node) noexcept {
    if (nodes_[node].isReached) {
        return Result<void>::Success();
    }

    nodes_[node].isReached = true;
    return reached_.TryPushBack(uint32(node));
}

Result<void> ControlRigCompilation::Gather() noexcept {
    for (const Event& event : events_) {
        if (auto reached = Reach(event.node); !reached) {
            return reached;
        }
    }

    // 검사하는 값 함수는 읽는 노드가 없다.
    if (probe_ != None) {
        if (auto reached = Reach(probe_); !reached) {
            return reached;
        }
    }

    for (usize index = 0; index < reached_.Size(); ++index) {
        const uint32 node = reached_[index];
        if (auto opened = Open(node); !opened) {
            return opened;
        }

        if (!nodes_[node].pins) {
            continue;
        }

        if (IsFlow(node, Kind::CallFunction)) {
            if (auto opened = OpenCall(node); !opened) {
                return opened;
            }
        }

        if (auto linked = LinkInputs(node); !linked) {
            return linked;
        }

        if (auto linked = LinkOutputs(node); !linked) {
            return linked;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::Open(uint32 node) noexcept {
    Node& target = nodes_[node];
    if (target.isOpened) {
        return Result<void>::Success();
    }

    target.isOpened = true;
    if (target.type == nullptr) {
        auto name = names_.Acquire(target.graph->type);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        return ReportFormat(Code::UnknownNodeType, node, Name(),
                            "The node type '{}' is not registered", name.Value().View());
    }

    if (target.graph->typeSchemaVersion != target.type->Version()) {
        return ReportFormat(Code::NodeVersionMismatch, node, Name(),
                            "The node has version {} but version {} is registered",
                            target.graph->typeSchemaVersion, target.type->Version());
    }

    const Scope& scope = scopes_[target.scope];
    if ((IsFlow(node, Kind::FunctionInput) || IsFlow(node, Kind::FunctionOutput)) &&
        node != scope.input && node != scope.output) {
        return Report(Code::FunctionInvalid, node, Name(),
                      "The node only works in the graph of a function");
    }

    auto pins = UniquePtr<ControlRigNodePinList>::TryMake(allocator_, allocator_,
                                                          input_.catalog.PinTypes());
    if (!pins) {
        return Result<void>::Failure(pins.Error());
    }

    if (auto collected = input_.catalog.CollectPins(*target.graph, allocator_, *pins.Value());
        !collected) {
        return IsControlRigDocumentError(collected.Error())
                   ? Report(Code::InvalidProperties, node, Name(),
                            "The properties of the node cannot be read")
                   : Move(collected);
    }

    target.pins = Move(pins.Value());
    target.firstUse = static_cast<uint32>(uses_.Size());
    if (auto added = uses_.TryResize(uses_.Size() + PinsOf(node).Size()); !added) {
        return added;
    }

    for (const ControlRigNodePin& pin : PinsOf(node)) {
        if (IsRigUnknownEnumPinType(pin.type)) {
            if (auto reported = Report(Code::UnknownEnum, node, Name(),
                                       "The node uses an enumeration that is not registered");
                !reported) {
                return reported;
            }
        }
    }

    for (const ControlRigCompileDocument::DroppedValue& value :
         GraphOf(node).Document().DroppedValues()) {
        if (!(value.node == target.graph->id)) {
            continue;
        }

        if (auto reported = Report(Code::FunctionPinChanged, node, value.pin,
                                   "The function changed the type of the pin. The value written on "
                                   "the pin is not used",
                                   nodegraph::GraphDiagnosticSeverity::Warning);
            !reported) {
            return reported;
        }
    }

    if (auto checked = CheckComponentValues(node); !checked) {
        return checked;
    }

    return CheckSettings(node);
}

Result<void> ControlRigCompilation::CheckSettings(uint32 node) noexcept {
    const Node& target = nodes_[node];
    if (target.type->flow != nullptr || target.type->node.type.readSettings == nullptr) {
        return Result<void>::Success();
    }

    // 게임이 로드할 때 하는 일이다. 여기서 해 보면 어느 노드가 틀렸는지 알릴 수 있다.
    const RigNodeType& type = target.type->node.type;
    FrameArena arena(allocator_);
    auto memory = arena.TryAllocate(type.settingsSize, type.settingsAlign);
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    auto properties =
        OpenRigNodeProperties(type, target.graph->properties.bytes.View(), allocator_);
    Result<void> read = Result<void>::Success();
    if (properties) {
        RigSettingsReader reader(properties.Value(), names_, arena);
        read = type.readSettings(reader, memory.Value());
    } else {
        read = Result<void>::Failure(properties.Error());
    }

    return !read && IsControlRigDocumentError(read.Error())
               ? Report(Code::InvalidProperties, node, Name(),
                        "The properties of the node are not valid")
               : Move(read);
}

Result<Optional<ControlRigPinPath>> ControlRigCompilation::FindPin(uint32 node, Name name,
                                                                   bool isOutput) noexcept {
    using Found = Result<Optional<ControlRigPinPath>>;
    auto text = names_.Acquire(name);
    if (!text) {
        return Found::Failure(text.Error());
    }

    ControlRigPinPath path;
    const Span<const ControlRigNodePin> pins = PinsOf(node);
    if (FindControlRigPin(pins, text.Value().View(), path) &&
        (path.isOutput || pins[path.pin].pin.direction == RigPinDirection::Output) == isOutput) {
        return Found::Success(Optional<ControlRigPinPath>(path));
    }

    auto reported =
        Report(Code::RetainedPinConnected, node, name, "The pin no longer exists. Disconnect it");
    return reported ? Found::Success(Optional<ControlRigPinPath>())
                    : Found::Failure(reported.Error());
}

Result<void> ControlRigCompilation::LinkInput(uint32 node,
                                              const nodegraph::GraphEdge& edge) noexcept {
    auto path = FindPin(node, edge.toPin, false);
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    nodegraph::PinRef last;
    const Optional<nodegraph::PinRef> source =
        GraphOf(node).Links().SourceOf(nodegraph::PinRef{edge.toNode, edge.toPin}, &last);
    if (!path.Value().HasValue()) {
        return Result<void>::Success();
    }

    if (!source.HasValue()) {
        // 재경유에서 끊긴 연결은 없는 것과 같다. 접은 노드의 값이 재경유로 온 것은 빼고다.
        const uint32 reroute = IndexOf(node, last.node);
        return reroute != None && !nodes_[reroute].graph->inputDefaults.IsEmpty()
                   ? ReportLostValue(node, edge.toPin)
                   : Result<void>::Success();
    }

    const uint32 from = IndexOf(node, source->node);
    if (auto opened = Open(from); !opened) {
        return opened;
    }

    if (!nodes_[from].pins) {
        return Result<void>::Success();
    }

    auto fromPath = FindPin(from, source->pin, true);
    if (!fromPath) {
        return Result<void>::Failure(fromPath.Error());
    }

    if (!fromPath.Value().HasValue()) {
        return Result<void>::Success();
    }

    const uint32 pin = path.Value()->pin;
    const uint32 fromPin = fromPath.Value()->pin;
    const bool isExecution = PinsOf(node)[pin].pin.kind == RigPinKind::Execution;
    if (isExecution != (PinsOf(from)[fromPin].pin.kind == RigPinKind::Execution)) {
        return Report(Code::ExecutionMismatch, node, edge.toPin,
                      "An execution pin only connects to an execution pin");
    }

    if (isExecution) {
        // 앞의 노드가 닿으면 LinkOutputs가 잇는다. 여기서는 앞의 노드를 적기만 한다.
        nodes_[node].previous = from;
        return Result<void>::Success();
    }

    if (auto reached = Reach(from); !reached) {
        return reached;
    }

    uses_[nodes_[from].firstUse + fromPin].isRead = true;
    return connections_.TryPushBack(Connection{pin, path.Value()->component, from, fromPin,
                                               fromPath.Value()->component, edge.toPin});
}

Result<void> ControlRigCompilation::ReportLostValue(uint32 node, Name pin) noexcept {
    return Report(Code::CollapsedInvalid, node, pin,
                  "A value written on a collapsed node cannot reach a component of a pin or pass "
                  "through a reroute when the pin has no type. Connect a node to the pin of the "
                  "collapsed node");
}

Result<void> ControlRigCompilation::CheckComponentValues(uint32 node) noexcept {
    for (const nodegraph::PinValueEntry& entry : nodes_[node].graph->inputDefaults) {
        auto text = names_.Acquire(entry.pin);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        ControlRigPinPath path;
        if (!FindControlRigPin(PinsOf(node), text.Value().View(), path) ||
            path.component == RigValueComponent::Whole) {
            continue;
        }

        if (auto reported = ReportLostValue(node, entry.pin); !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::LinkInputs(uint32 node) noexcept {
    const ControlRigCompileGraph& graph = GraphOf(node);
    const uint32 first = static_cast<uint32>(connections_.Size());
    for (const nodegraph::GraphEdge& edge :
         graph.View().EdgesInto(graph.Source(), nodes_[node].graph->id)) {
        if (auto linked = LinkInput(node, edge); !linked) {
            return linked;
        }
    }

    nodes_[node].firstConnection = first;
    nodes_[node].connectionCount = static_cast<uint32>(connections_.Size()) - first;
    // 성분의 번호는 바깥 성분이 안쪽보다 작다.
    algo::Sort(Span<Connection>(connections_.Data() + first, nodes_[node].connectionCount),
               [](const Connection& left, const Connection& right) noexcept {
                   return left.pin != right.pin ? left.pin < right.pin
                                                : left.component < right.component;
               });
    return Result<void>::Success();
}

Result<void> ControlRigCompilation::LinkOutputs(uint32 node) noexcept {
    for (uint32 pin = 0; pin < PinsOf(node).Size(); ++pin) {
        const RigNodePin& output = PinsOf(node)[pin].pin;
        if (output.kind != RigPinKind::Execution || output.direction != RigPinDirection::Output) {
            continue;
        }

        auto name = names_.TryIntern(output.key);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        ends_.Clear();
        bool forked = false;
        if (auto found = GraphOf(node).Links().TargetsOf(
                nodegraph::PinRef{nodes_[node].graph->id, name.Value()}, ends_, forked);
            !found) {
            return found;
        }

        if (forked) {
            if (auto reported = Report(Code::ExecutionForked, node, name.Value(),
                                       "An execution output can only go to one place. Use Sequence "
                                       "to run more than one");
                !reported) {
                return reported;
            }

            continue;
        }

        if (ends_.IsEmpty()) {
            continue;
        }

        // 잇지 못하는 핀이면 그 노드의 LinkInput이 알린다.
        const uint32 target = IndexOf(node, ends_[0].node);
        uses_[nodes_[node].firstUse + pin].target = target;
        if (auto reached = Reach(target); !reached) {
            return reached;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
