#include "ControlRigCompilation.h"

#include "ControlRigAnyResolver.h"

#include <ControlRig/RigNodeRegistry.h>
#include <ControlRig/RigProgramLimits.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Math/MathUtility.h>
#include <NodeGraph/NodePropertyReader.h>

// 연결된 노드의 타입, 변수, 순환, 이벤트를 본다. 명령을 만들기 전에 문서의 잘못을 되도록 모두
// 알린다.
namespace rocks {

// --- Any 핀 ---

Result<void> ControlRigCompilation::SettleAnyTypes() noexcept {
    for (const uint32 node : reached_) {
        if (nodes_[node].isAnySettled || !HasAnyPin(node)) {
            continue;
        }

        if (auto settled = SettleAnyType(node); !settled) {
            return settled;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::SettleAnyType(uint32 node) noexcept {
    const ControlRigCompileGraph& graph = GraphOf(node);
    ControlRigAnyType type(allocator_);
    if (auto resolved =
            ResolveControlRigAnyType(graph.View(), graph.Source(), input_.catalog,
                                     nodes_[node].graph->id, nothingPending_, allocator_, type);
        !resolved) {
        return resolved;
    }

    for (const ControlRigAnyType::Member& member : type.members) {
        Node& target = nodes_[IndexOf(node, member.node)];
        target.isAnySettled = true;
        target.element = type.element;
        target.isAnyArray = member.isArray;
    }

    switch (type.status) {
    case ControlRigAnyStatus::Resolved:
        return Result<void>::Success();
    case ControlRigAnyStatus::Unknown:
        return Report(Code::AnyTypeUnknown, node, Name(),
                      "The type of the node is not known. Connect a pin that has a type");
    case ControlRigAnyStatus::Conflict:
        break;
    }

    return ReportConflict(node, type);
}

Result<void> ControlRigCompilation::ReportConflict(uint32 first,
                                                   const ControlRigAnyType& type) noexcept {
    const uint32 scope = nodes_[first].scope;
    const auto isAny = [&](uint32 node, uint32 pin) noexcept {
        if (nodes_[node].scope != scope || !IsRigAnyPinType(PinsOf(node)[pin].type)) {
            return false;
        }

        for (const ControlRigAnyType::Member& member : type.members) {
            if (member.node == nodes_[node].graph->id) {
                return true;
            }
        }

        return false;
    };
    // 묶음의 경계를 지나는 연결마다 어느 타입인지 적는다.
    bool isReported = false;
    for (const uint32 node : reached_) {
        for (const Connection& connection : InputsOf(node)) {
            const bool isInside = isAny(node, connection.pin);
            if (isInside == isAny(connection.source, connection.sourcePin)) {
                continue;
            }

            const nodegraph::PinTypeId outer =
                isInside
                    ? TypeOf(connection.source, connection.sourcePin, connection.sourceComponent)
                    : TypeOf(node, connection.pin, connection.component);
            isReported = true;
            if (auto reported = ReportFormat(
                    Code::AnyTypeConflict, node, connection.name,
                    "This connection has the type {}, which does not fit the other connections",
                    TypeName(outer));
                !reported) {
                return reported;
            }
        }
    }

    return isReported ? Result<void>::Success()
                      : Report(Code::AnyTypeConflict, IndexOf(first, type.members[0].node), Name(),
                               "The connections of the node have types that do not fit together");
}

// --- 연결 ---

Result<void> ControlRigCompilation::CheckConnections() noexcept {
    for (const uint32 node : reached_) {
        for (const Connection& connection : InputsOf(node)) {
            const nodegraph::PinTypeId from =
                TypeOf(connection.source, connection.sourcePin, connection.sourceComponent);
            const nodegraph::PinTypeId to = TypeOf(node, connection.pin, connection.component);
            if (CanConnectRigPinTypes(from, to)) {
                continue;
            }

            if (auto reported = ReportFormat(Code::TypeMismatch, node, connection.name,
                                             "A value of type {} cannot be used as {}",
                                             TypeName(from), TypeName(to));
                !reported) {
                return reported;
            }
        }
    }

    return Result<void>::Success();
}

// --- 변수 ---

Result<void> ControlRigCompilation::CheckVariables() noexcept {
    if (input_.variables.Size() > RigProgramLimits::Variables) {
        return Report(Code::ProgramTooLarge, None, Name(), "The rig has too many variables");
    }

    for (const ControlRigVariable& variable : input_.variables) {
        if (auto added = AddVariable(variable); !added) {
            return added;
        }
    }

    // 게임이 로드할 때 거절하는 크기다.
    return variableNumbers_ > RigProgramLimits::Numbers
               ? Report(Code::ProgramTooLarge, None, Name(),
                        "The default values of the variables are too large")
               : Result<void>::Success();
}

Result<bool> ControlRigCompilation::HasSeparator(Name name) noexcept {
    auto text = names_.Acquire(name);
    return text ? Result<bool>::Success(text.Value().View().Contains("/"))
                : Result<bool>::Failure(text.Error());
}

Result<nodegraph::PinTypeId>
ControlRigCompilation::CheckVariableType(const ControlRigVariable& source, uint32 node) noexcept {
    using Checked = Result<nodegraph::PinTypeId>;
    const auto reject = [](const Result<void>& reported) noexcept {
        return reported ? Checked::Success(nodegraph::PinTypeId(nodegraph::UnresolvedPinType))
                        : Checked::Failure(reported.Error());
    };
    if (static_cast<uint32>(source.type) >= RigValueTypeCount) {
        return reject(Report(Code::InvalidVariable, node, source.name,
                             "The variable has a type that does not exist"));
    }

    if (source.type != RigValueType::Enum) {
        return Checked::Success(RigPinTypeOf(source.type, source.isArray));
    }

    auto text = names_.Acquire(source.enumType);
    if (!text) {
        return Checked::Failure(text.Error());
    }

    const nodegraph::PinTypeId type =
        input_.catalog.PinTypes().FindEnum(text.Value().View(), source.isArray);
    return IsRigUnknownEnumPinType(type)
               ? reject(ReportFormat(Code::UnknownEnum, node, source.name,
                                     "The enumeration '{}' of the variable is not registered",
                                     text.Value().View()))
               : Checked::Success(nodegraph::PinTypeId(type));
}

Result<ControlRigCompilation::Storage>
ControlRigCompilation::ReadVariable(const ControlRigVariable& source, uint32 node) noexcept {
    using Read = Result<Storage>;
    Storage storage;
    storage.name = source.name;
    const auto reject = [&](const Result<void>& reported) noexcept {
        return reported ? Read::Success(storage) : Read::Failure(reported.Error());
    };
    if (source.name.IsNone()) {
        return reject(Report(Code::InvalidVariable, node, Name(), "A variable has no name"));
    }

    auto type = CheckVariableType(source, node);
    if (!type) {
        return Read::Failure(type.Error());
    }

    storage.type = type.Value();
    if (storage.type == nodegraph::UnresolvedPinType) {
        return Read::Success(storage);
    }

    ControlRigValue initial(allocator_);
    if (auto copied = initial.numbers.TryAppend(source.defaultValue.numbers.View()); !copied) {
        return Read::Failure(copied.Error());
    }

    if (auto copied = initial.names.TryAppend(source.defaultValue.names.View()); !copied) {
        return Read::Failure(copied.Error());
    }

    if (auto filled = FillDefault(storage.type, RigPinDefault::Of(source.type), initial); !filled) {
        return Read::Failure(filled.Error());
    }

    auto isValid = IsValueOf(storage.type, initial);
    if (!isValid) {
        return Read::Failure(isValid.Error());
    }

    if (!isValid.Value()) {
        return reject(Report(Code::InvalidVariable, node, source.name,
                             "The default value does not fit the type of the variable"));
    }

    if (auto warned = WarnUnknownElements(node, source.name, storage.type, initial); !warned) {
        return Read::Failure(warned.Error());
    }

    auto constant = AddConstant(storage.type, initial);
    if (!constant) {
        return Read::Failure(constant.Error());
    }

    storage.initial = constant.Value();
    return Read::Success(storage);
}

Result<void> ControlRigCompilation::AddVariable(const ControlRigVariable& source) noexcept {
    const auto index = static_cast<uint32>(variables_.Size());
    auto read = ReadVariable(source, None);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (source.name.IsNone()) {
        return Result<void>::Success();
    }

    auto hasSeparator = HasSeparator(source.name);
    if (!hasSeparator) {
        return Result<void>::Failure(hasSeparator.Error());
    }

    if (hasSeparator.Value()) {
        return Report(Code::InvalidName, None, source.name,
                      "The name of a variable cannot contain '/'");
    }

    auto added = variableIndices_.FindOrAdd(source.name, uint32(index));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value().outcome == InsertOutcome::AlreadyPresent) {
        return Report(Code::DuplicateVariable, None, source.name,
                      "Another variable has the same name");
    }

    Storage& storage = read.Value();
    storage.place = RigOperand::Make(RigOperandTable::Variable, index);
    RigProgramVariable variable;
    variable.name = source.name;
    variable.isArray = source.isArray;
    variable.isPublic = source.isPublic;
    if (!storage.initial.IsNone()) {
        variable.type = source.type;
        variable.initial = storage.initial.Index();
        // 같은 기본값은 상수 하나로 합쳐지지만 인스턴스는 변수마다 사본을 갖는다.
        variableNumbers_ += static_cast<uint64>(constants_[variable.initial].count) *
                            RigValueLayoutOf(variable.type).numberCount;
    }

    if (auto pushed = storages_.TryPushBack(storage); !pushed) {
        return pushed;
    }

    return variables_.TryPushBack(variable);
}

Result<void> ControlRigCompilation::CheckVariableNodes() noexcept {
    for (const uint32 node : reached_) {
        if (!IsFlow(node, Kind::GetVariable) && !IsFlow(node, Kind::SetVariable)) {
            continue;
        }

        if (auto checked = CheckVariableNode(node); !checked) {
            return checked;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::CheckVariableNode(uint32 node) noexcept {
    uint32 reportAt = node;
    auto found = FindStorage(node, reportAt);
    if (!found || found.Value() == None) {
        return found ? Result<void>::Success() : Result<void>::Failure(found.Error());
    }

    Storage& storage = storages_[found.Value()];
    nodes_[node].reference = found.Value();
    storage.isUsed = true;
    const nodegraph::PinTypeId written = TypeOf(node, FindPinIndex(node, "Value"));
    if (written == storage.type) {
        return Result<void>::Success();
    }

    // 다른 rig의 함수면 이은 변수의 타입이 틀린 것이다.
    return reportAt == node
               ? ReportFormat(Code::VariableTypeMismatch, node, Name(),
                              "The node uses the type {} but the variable has {}",
                              TypeName(written), TypeName(storage.type))
               : ReportFormat(Code::VariableTypeMismatch, reportAt, storage.name,
                              "The function needs a variable of type {} but the variable has {}",
                              TypeName(written), TypeName(storage.type));
}

Result<uint32> ControlRigCompilation::FindStorage(uint32 node, uint32& reportAt) noexcept {
    using Found = Result<uint32>;
    const auto reject = [](const Result<void>& reported) noexcept {
        return reported ? Found::Success(uint32(None)) : Found::Failure(reported.Error());
    };
    auto written = ReadNodeName(node);
    if (!written) {
        return Found::Failure(written.Error());
    }

    if (!written.Value().HasValue()) {
        return Found::Success(uint32(None));
    }

    Name name = *written.Value();
    if (name.IsNone()) {
        return reject(Report(Code::UnknownVariable, node, Name(), "The node has no variable"));
    }

    auto text = names_.Acquire(name);
    auto properties = OpenRigNodeProperties(
        nodes_[node].type->Properties()(), nodes_[node].graph->properties.bytes.View(), allocator_);
    auto isLocal = properties ? properties.Value().ReadBool("isLocal", false)
                              : Result<bool>::Failure(properties.Error());
    if (!text) {
        return Found::Failure(text.Error());
    }

    if (!isLocal) {
        return IsControlRigDocumentError(isLocal.Error())
                   ? reject(Report(Code::InvalidProperties, node, Name(),
                                   "The properties of the node cannot be read"))
                   : Found::Failure(isLocal.Error());
    }

    if (isLocal.Value()) {
        const Scope& scope = scopes_[nodes_[node].scope];
        for (uint32 index = 0; index < scope.localCount; ++index) {
            if (storages_[scope.firstLocal + index].name == name) {
                return Found::Success(scope.firstLocal + index);
            }
        }

        return reject(ReportFormat(Code::UnknownVariable, node, Name(),
                                   "The function has no local variable '{}'", text.Value().View()));
    }

    // 다른 rig로 건너간 부르기마다 그 노드가 이은 이름으로 바꾼다.
    for (uint32 scope = nodes_[node].scope; scope != 0;) {
        const uint32 call = scopes_[scope].call;
        scope = nodes_[call].scope;
        if (IsProbe(call) || GraphOf(call).Document().Asset() ==
                                 scopes_[nodes_[call].callee].graph->Document().Asset()) {
            continue;
        }

        auto outer = FindOuterVariable(call, name);
        if (!outer) {
            return IsControlRigDocumentError(outer.Error())
                       ? reject(Report(Code::InvalidProperties, call, Name(),
                                       "The properties of the node cannot be read"))
                       : Found::Failure(outer.Error());
        }

        reportAt = call;
        if (!outer.Value().HasValue()) {
            auto inner = names_.Acquire(name);
            return inner ? reject(ReportFormat(Code::FunctionVariableUnmapped, call, name,
                                               "The function uses the variable '{}' of its rig. "
                                               "Choose the variable of this rig to use for it",
                                               inner.Value().View()))
                         : Found::Failure(inner.Error());
        }

        name = *outer.Value();
    }

    const uint32* const variable = variableIndices_.Find(name);
    if (variable != nullptr) {
        return Found::Success(uint32(*variable));
    }

    auto missing = names_.Acquire(name);
    return missing ? reject(ReportFormat(Code::UnknownVariable, reportAt,
                                         reportAt == node ? Name() : name,
                                         "The rig has no variable '{}'", missing.Value().View()))
                   : Found::Failure(missing.Error());
}

// --- 순환 ---

Result<void> ControlRigCompilation::CheckCycles() noexcept {
    // 노드마다 값을 주는 노드들, 그 뒤에 앞에서 도는 노드의 차례로 따라간다.
    for (const uint32 start : reached_) {
        if (nodes_[start].visit != Visit::New) {
            continue;
        }

        nodes_[start].visit = Visit::Open;
        if (auto pushed = pending_.TryPushBack(Pending{start, 0}); !pushed) {
            return pushed;
        }

        while (!pending_.IsEmpty()) {
            Pending& top = pending_.Last();
            const uint32 node = top.node;
            const uint32 step = top.next++;
            const Span<const Connection> inputs = InputsOf(node);
            if (step > inputs.Size()) {
                nodes_[node].visit = Visit::Done;
                (void)pending_.TryPopBack();
                continue;
            }

            const uint32 next = step < inputs.Size() ? inputs[step].source : nodes_[node].previous;
            if (next == None || nodes_[next].visit == Visit::Done) {
                continue;
            }

            if (nodes_[next].visit == Visit::Open) {
                if (auto reported =
                        Report(Code::Cycle, node, Name(), "The node depends on its own result");
                    !reported) {
                    return reported;
                }

                continue;
            }

            nodes_[next].visit = Visit::Open;
            if (auto pushed = pending_.TryPushBack(Pending{next, 0}); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// --- 이벤트 ---

Result<void> ControlRigCompilation::WalkEvents() noexcept {
    for (uint32 event = 0; event < events_.Size(); ++event) {
        if (auto pushed = pending_.TryPushBack(Pending{events_[event].node, 0}); !pushed) {
            return pushed;
        }

        // 실행 입력은 하나에서만 받으므로 한 노드를 두 번 만나지 않는다.
        while (!pending_.IsEmpty()) {
            const uint32 node = pending_.Last().node;
            (void)pending_.TryPopBack();
            nodes_[node].event = event;
            // 실행 함수는 부르는 자리에서 돈다. 값 함수는 실행 줄이 없다.
            if (nodes_[node].callee != None && !IsValueNode(node)) {
                if (auto pushed =
                        pending_.TryPushBack(Pending{scopes_[nodes_[node].callee].input, 0});
                    !pushed) {
                    return pushed;
                }
            }

            for (uint32 pin = 0; pin < PinsOf(node).Size(); ++pin) {
                const uint32 target = uses_[nodes_[node].firstUse + pin].target;
                if (target == None) {
                    continue;
                }

                if (auto pushed = pending_.TryPushBack(Pending{target, 0}); !pushed) {
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::AddEventCall(uint32 node) noexcept {
    auto name = ReadNodeName(node);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    if (!name.Value().HasValue()) {
        return Result<void>::Success();
    }

    if (name.Value()->IsNone()) {
        return Report(Code::EmptyEventName, node, Name(), "The node has no event to run");
    }

    const uint32* const callee = namedEvents_.Find(*name.Value());
    if (callee == nullptr && IsChecking()) {
        // 부르는 rig에만 있을 수 있다.
        nodes_[node].reference = 0;
        return Result<void>::Success();
    }

    if (callee == nullptr) {
        auto text = names_.Acquire(*name.Value());
        return text ? ReportFormat(Code::UnknownEvent, node, Name(), "The rig has no event '{}'",
                                   text.Value().View())
                    : Result<void>::Failure(text.Error());
    }

    nodes_[node].reference = *callee;
    return calls_.TryPushBack(EventCall{nodes_[node].event, *callee, node});
}

Result<void> ControlRigCompilation::CheckEventCalls() noexcept {
    for (const uint32 node : reached_) {
        if (!IsFlow(node, Kind::CallEvent) || nodes_[node].event == None) {
            continue;
        }

        if (auto added = AddEventCall(node); !added) {
            return added;
        }
    }

    return calls_.IsEmpty() ? Result<void>::Success() : CheckEventDepths();
}

Result<void> ControlRigCompilation::CheckEventDepths() noexcept {
    algo::Sort(calls_.View(), [](const EventCall& left, const EventCall& right) noexcept {
        return left.caller != right.caller ? left.caller < right.caller : left.node < right.node;
    });
    struct Depth {
        Visit visit = Visit::New;
        uint32 firstCall = 0;
        uint32 value = 1;
    };
    Array<Depth> depths(allocator_);
    if (auto resized = depths.TryResize(events_.Size()); !resized) {
        return resized;
    }

    for (usize index = calls_.Size(); index != 0; --index) {
        depths[calls_[index - 1].caller].firstCall = static_cast<uint32>(index - 1);
    }

    for (uint32 start = 0; start < events_.Size(); ++start) {
        if (depths[start].visit != Visit::New) {
            continue;
        }

        depths[start].visit = Visit::Open;
        if (auto pushed = pending_.TryPushBack(Pending{start, depths[start].firstCall}); !pushed) {
            return pushed;
        }

        while (!pending_.IsEmpty()) {
            Pending& top = pending_.Last();
            const uint32 event = top.node;
            if (top.next >= calls_.Size() || calls_[top.next].caller != event) {
                // 끝낸 이벤트의 깊이를 부른 이벤트에 알린다.
                depths[event].visit = Visit::Done;
                (void)pending_.TryPopBack();
                if (depths[event].value > RigProgramLimits::EventDepth) {
                    if (auto reported = Report(Code::ProgramTooLarge, events_[event].node, Name(),
                                               "The events call each other too deeply");
                        !reported) {
                        return reported;
                    }
                }

                continue;
            }

            const EventCall& call = calls_[top.next];
            if (depths[call.callee].visit == Visit::Done) {
                depths[event].value = math::Max(depths[event].value, depths[call.callee].value + 1);
                ++top.next;
                continue;
            }

            if (depths[call.callee].visit == Visit::Open) {
                ++top.next;
                if (auto reported = Report(Code::EventCycle, call.node, Name(),
                                           "The event runs itself through this node");
                    !reported) {
                    return reported;
                }

                continue;
            }

            // 다녀온 뒤에 같은 부르기를 다시 보고 깊이를 읽는다.
            depths[call.callee].visit = Visit::Open;
            if (auto pushed =
                    pending_.TryPushBack(Pending{call.callee, depths[call.callee].firstCall});
                !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::WarnUnexecuted() noexcept {
    // 함수의 노드는 부르는 자리마다 하나씩 있다. 어느 한 자리에서라도 돌면 문서에는 잘못이 없다.
    HashSet<usize> executed(allocator_);
    for (const Node& node : nodes_) {
        if (node.event == None) {
            continue;
        }

        if (auto added = executed.Add(reinterpret_cast<usize>(node.graph)); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (uint32 node = 0; node < nodes_.Size(); ++node) {
        if (nodes_[node].type == nullptr ||
            executed.Contains(reinterpret_cast<usize>(nodes_[node].graph))) {
            continue;
        }

        auto isExecuted = IsExecuted(node);
        if (!isExecuted) {
            return Result<void>::Failure(isExecuted.Error());
        }

        // 출력이 없는 함수의 Function Output은 돌아도 하는 일이 없다.
        if (!isExecuted.Value() ||
            (IsFlow(node, Kind::FunctionOutput) && nodes_[node].pins && PinsOf(node).Size() == 1)) {
            continue;
        }

        if (auto reported = Report(Code::NodeNotExecuted, node, Name(),
                                   "The node is not connected to an event and does not run",
                                   nodegraph::GraphDiagnosticSeverity::Warning);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
