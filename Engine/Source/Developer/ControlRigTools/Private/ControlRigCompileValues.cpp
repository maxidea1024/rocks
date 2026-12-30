#include "ControlRigCompilation.h"

#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Algorithms.h>

// 값 노드를 처음 쓰이는 블록에 만들고, 입력마다 읽을 자리를 고른다(Docs/Design/ControlRig 8.7절).
namespace rocks {

Span<const ControlRigCompilation::Connection>
ControlRigCompilation::InputsOf(uint32 node) const noexcept {
    return Span<const Connection>(connections_.Data() + nodes_[node].firstConnection,
                                  nodes_[node].connectionCount);
}

Span<const ControlRigCompilation::Connection>
ControlRigCompilation::InputsOf(uint32 node, uint32 pin) const noexcept {
    const Span<const Connection> all = InputsOf(node);
    const usize first =
        algo::LowerBound(all, pin, [](const Connection& connection, uint32 key) noexcept {
            return connection.pin < key;
        });
    usize end = first;
    while (end < all.Size() && all[end].pin == pin) {
        ++end;
    }

    return all.Slice(first, end - first);
}

Result<RigOperand> ControlRigCompilation::NewWork(nodegraph::PinTypeId type) noexcept {
    const auto index = static_cast<uint32>(works_.Size());
    if (index == RigOperand::MaxIndex) {
        return Result<RigOperand>::Failure(ErrorCode::CapacityExceeded);
    }

    auto added = works_.TryPushBack(RigProgramWork{RigPinValueType(type), IsRigArrayPinType(type)});
    return added ? Result<RigOperand>::Success(RigOperand::Make(RigOperandTable::Work, index))
                 : Result<RigOperand>::Failure(added.Error());
}

Result<void> ControlRigCompilation::AddPlaces(uint32 node) noexcept {
    nodes_[node].firstPlace = static_cast<uint32>(places_.Size());
    nodes_[node].block = block_;
    return places_.TryResize(places_.Size() + PinsOf(node).Size());
}

// --- 값 노드 ---

Result<void> ControlRigCompilation::EnsureValue(uint32 node) noexcept {
    if (!IsValueNode(node) || IsVisible(node)) {
        return Result<void>::Success();
    }

    // 긴 사슬에서 스택이 모자라지 않도록 재귀하지 않는다. EmitValue의 If와 Select만 안에서 다시
    // 부르므로 자기가 넣은 것까지만 꺼낸다.
    const usize base = pending_.Size();
    if (auto pushed = pending_.TryPushBack(Pending{node, 0}); !pushed) {
        return pushed;
    }

    while (pending_.Size() > base) {
        Pending& top = pending_.Last();
        const uint32 current = top.node;
        // If와 Select는 고르는 조건만 먼저 구한다.
        const Span<const Connection> inputs = nodes_[current].type->flow == nullptr ||
                                                      IsFlow(current, Kind::Constant) ||
                                                      IsFlow(current, Kind::CallFunction)
                                                  ? InputsOf(current)
                                                  : Span<const Connection>();
        if (top.next < inputs.Size()) {
            const uint32 source = inputs[top.next++].source;
            if (!IsValueNode(source) || IsVisible(source)) {
                continue;
            }

            if (auto pushed = pending_.TryPushBack(Pending{source, 0}); !pushed) {
                return pushed;
            }

            continue;
        }

        (void)pending_.TryPopBack();
        if (IsVisible(current)) {
            continue;
        }

        if (auto emitted = EmitValue(current); !emitted) {
            return emitted;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EnsureInput(uint32 node, uint32 pin) noexcept {
    for (const Connection& connection : InputsOf(node, pin)) {
        if (auto ensured = EnsureValue(connection.source); !ensured) {
            return ensured;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EnsureInputs(uint32 node) noexcept {
    for (const Connection& connection : InputsOf(node)) {
        if (auto ensured = EnsureValue(connection.source); !ensured) {
            return ensured;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EmitValue(uint32 node) noexcept {
    // 명령마다 어느 노드의 것인지 적는다.
    const uint32 outer = current_;
    current_ = node;
    auto emitted = IsFlow(node, Kind::If)             ? EmitIf(node)
                   : IsFlow(node, Kind::Select)       ? EmitSelect(node)
                   : IsFlow(node, Kind::Constant)     ? EmitConstant(node)
                   : IsFlow(node, Kind::CallFunction) ? EmitPureCall(node)
                                                      : EmitCall(node);
    current_ = outer;
    return emitted;
}

Result<void> ControlRigCompilation::EmitConstant(uint32 node) noexcept {
    if (auto added = AddPlaces(node); !added) {
        return added;
    }

    const uint32 value = FindPinIndex(node, "Value");
    const uint32 result = FindPinIndex(node, "Result");
    if (InputsOf(node, value).IsEmpty()) {
        auto constant = PinConstant(node, value);
        if (!constant) {
            return Result<void>::Failure(constant.Error());
        }

        PlaceOf(node, result) = constant.Value();
        return Result<void>::Success();
    }

    // 이은 값은 지금의 것을 담는다. 변수가 뒤에 바뀌어도 이 노드의 결과는 그대로다.
    auto work = NewWork(TypeOf(node, result));
    if (!work) {
        return Result<void>::Failure(work.Error());
    }

    PlaceOf(node, result) = work.Value();
    return AssignInput(node, value, work.Value());
}

Result<void> ControlRigCompilation::EmitCall(uint32 node) noexcept {
    if (auto added = AddPlaces(node); !added) {
        return added;
    }

    if (auto placed = PlaceCallInputs(node); !placed) {
        return placed;
    }

    const auto firstOperand = static_cast<uint32>(operands_.Size());
    for (uint32 pin = 0; pin < PinsOf(node).Size(); ++pin) {
        const RigNodePin& source = PinsOf(node)[pin].pin;
        if (source.kind == RigPinKind::Execution) {
            continue;
        }

        if (source.direction == RigPinDirection::Output) {
            auto work = NewWork(TypeOf(node, pin));
            if (!work) {
                return Result<void>::Failure(work.Error());
            }

            PlaceOf(node, pin) = work.Value();
        }

        if (auto added = operands_.TryPushBack(PlaceOf(node, pin)); !added) {
            return added;
        }
    }

    const auto index = static_cast<uint32>(programNodes_.Size());
    RigProgramNode called;
    called.key = nodes_[node].type->Key();
    called.version = nodes_[node].type->Version();
    called.properties = nodes_[node].graph->properties.bytes.View();
    if (HasAnyPin(node)) {
        called.anyType = RigPinValueType(nodes_[node].element);
    }

    if (auto added = programNodes_.TryPushBack(called); !added) {
        return added;
    }

    if (auto added = programNodeSources_.TryPushBack(uint32(node)); !added) {
        return added;
    }

    return Emit(RigOpcode::Call, index, firstOperand);
}

Result<void> ControlRigCompilation::PlaceCallInputs(uint32 node) noexcept {
    const auto pinCount = static_cast<uint32>(PinsOf(node).Size());
    const auto isWritten = [&](RigOperand operand, uint32 end) noexcept {
        for (uint32 pin = 0; pin < end; ++pin) {
            if (PinsOf(node)[pin].pin.direction == RigPinDirection::InOut &&
                PlaceOf(node, pin) == operand) {
                return true;
            }
        }

        return false;
    };
    // 제자리에서 고칠 자리를 먼저 정한다. 한 자리를 두 핀이 고칠 수는 없으므로 뒤의 핀은 복사한다.
    for (uint32 pin = 0; pin < pinCount; ++pin) {
        const RigOperand storage = InPlaceStorage(node, pin);
        if (!storage.IsNone() && !isWritten(storage, pin)) {
            PlaceOf(node, pin) = storage;
        }
    }

    for (uint32 pin = 0; pin < pinCount; ++pin) {
        const RigNodePin& source = PinsOf(node)[pin].pin;
        if (source.kind == RigPinKind::Execution || source.direction == RigPinDirection::Output ||
            !PlaceOf(node, pin).IsNone()) {
            continue;
        }

        if (source.direction == RigPinDirection::Input) {
            auto operand = ReadInput(node, pin);
            if (!operand) {
                return Result<void>::Failure(operand.Error());
            }

            // 고치는 동안 읽는 값이 바뀌지 않게 한다.
            if (!isWritten(operand.Value(), pinCount)) {
                PlaceOf(node, pin) = operand.Value();
                continue;
            }
        }

        auto work = NewWork(TypeOf(node, pin));
        if (!work) {
            return Result<void>::Failure(work.Error());
        }

        if (auto assigned = AssignInput(node, pin, work.Value()); !assigned) {
            return assigned;
        }

        PlaceOf(node, pin) = work.Value();
    }

    // 성분을 함께 이은 변수는 다른 입력이 모두 읽은 뒤에 고친다. 서로의 성분을 읽어도 되도록 값을
    // 모두 만든 뒤에 옮긴다.
    const auto isPatched = [&](uint32 pin) noexcept {
        return PinsOf(node)[pin].pin.direction == RigPinDirection::InOut &&
               IsStorage(PlaceOf(node, pin)) && InputsOf(node, pin).Size() > 1;
    };
    const auto firstWork = static_cast<uint32>(works_.Size());
    for (uint32 pin = 0; pin < pinCount; ++pin) {
        if (!isPatched(pin)) {
            continue;
        }

        auto work = NewWork(TypeOf(node, pin));
        if (!work) {
            return Result<void>::Failure(work.Error());
        }

        if (auto assigned = AssignInput(node, pin, work.Value()); !assigned) {
            return assigned;
        }
    }

    uint32 next = firstWork;
    for (uint32 pin = 0; pin < pinCount; ++pin) {
        if (!isPatched(pin)) {
            continue;
        }

        RigProgramCopy copy;
        copy.source = RigOperand::Make(RigOperandTable::Work, next++);
        copy.target = PlaceOf(node, pin);
        if (auto copied = EmitCopy(copy); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

RigOperand ControlRigCompilation::InPlaceStorage(uint32 node, uint32 pin) const noexcept {
    if (PinsOf(node)[pin].pin.direction != RigPinDirection::InOut) {
        return RigOperand();
    }

    const Span<const Connection> inputs = InputsOf(node, pin);
    if (inputs.IsEmpty() || inputs[0].component != RigValueComponent::Whole ||
        inputs[0].sourceComponent != RigValueComponent::Whole ||
        !IsFlow(inputs[0].source, Kind::GetVariable) ||
        TypeOf(inputs[0].source, inputs[0].sourcePin) != TypeOf(node, pin)) {
        return RigOperand();
    }

    return StorageOf(inputs[0].source);
}

Result<void> ControlRigCompilation::EmitChoice(uint32 node, uint32 pin, uint32 start,
                                               RigOperand target) noexcept {
    if (auto opened = OpenBlock(start); !opened) {
        return opened;
    }

    if (auto ensured = EnsureInput(node, pin); !ensured) {
        return ensured;
    }

    if (auto assigned = AssignInput(node, pin, target); !assigned) {
        return assigned;
    }

    CloseBlock();
    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EmitIf(uint32 node) noexcept {
    if (auto entered = EnterNesting(); !entered) {
        return entered;
    }

    const uint32 result = FindPinIndex(node, "Result");
    const uint32 condition = FindPinIndex(node, "Condition");
    if (auto ensured = EnsureInput(node, condition); !ensured) {
        return ensured;
    }

    auto chosen = ReadInput(node, condition);
    auto target = NewWork(TypeOf(node, result));
    if (!chosen || !target) {
        return Result<void>::Failure(!chosen ? chosen.Error() : target.Error());
    }

    if (auto added = AddPlaces(node); !added) {
        return added;
    }

    PlaceOf(node, result) = target.Value();
    auto operand = AddOperand(chosen.Value());
    if (!operand) {
        return Result<void>::Failure(operand.Error());
    }

    const uint32 start = Here();
    if (auto emitted = Emit(RigOpcode::JumpIfFalse, 0, operand.Value()); !emitted) {
        return emitted;
    }

    if (auto emitted = EmitChoice(node, FindPinIndex(node, "True"), start, target.Value());
        !emitted) {
        return emitted;
    }

    uint32 jumps = None;
    if (auto emitted = EmitJump(jumps); !emitted) {
        return emitted;
    }

    code_[start].first = Here();
    if (auto emitted = EmitChoice(node, FindPinIndex(node, "False"), start, target.Value());
        !emitted) {
        return emitted;
    }

    LandJumps(jumps);
    --nesting_;
    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EmitSelect(uint32 node) noexcept {
    if (auto entered = EnterNesting(); !entered) {
        return entered;
    }

    // 핀은 Index, Result, Value0, Value1, …의 차례다.
    const uint32 index = FindPinIndex(node, "Index");
    const uint32 result = FindPinIndex(node, "Result");
    const uint32 firstValue = FindPinIndex(node, "Value0");
    const uint32 count = static_cast<uint32>(PinsOf(node).Size()) - firstValue;
    if (auto ensured = EnsureInput(node, index); !ensured) {
        return ensured;
    }

    auto chosen = ReadInput(node, index);
    auto target = NewWork(TypeOf(node, result));
    if (!chosen || !target) {
        return Result<void>::Failure(!chosen ? chosen.Error() : target.Error());
    }

    if (auto added = AddPlaces(node); !added) {
        return added;
    }

    PlaceOf(node, result) = target.Value();
    auto operand = AddOperand(chosen.Value());
    if (!operand) {
        return Result<void>::Failure(operand.Error());
    }

    const auto firstJump = static_cast<uint32>(jumps_.Size());
    for (uint32 value = 1; value < count; ++value) {
        if (auto added = jumps_.TryPushBack(RigProgramJump{static_cast<int32>(value), 0}); !added) {
            return added;
        }
    }

    const uint32 start = Here();
    if (auto emitted = Emit(RigOpcode::JumpTable, operand.Value(), firstJump, count - 1);
        !emitted) {
        return emitted;
    }

    uint32 ends = None;
    for (uint32 value = 0; value < count; ++value) {
        if (value != 0) {
            if (auto emitted = EmitJump(ends); !emitted) {
                return emitted;
            }

            jumps_[firstJump + value - 1].target = Here();
        }

        if (auto emitted = EmitChoice(node, firstValue + value, start, target.Value()); !emitted) {
            return emitted;
        }
    }

    LandJumps(ends);
    --nesting_;
    return Result<void>::Success();
}

// --- 입력 ---

Result<void> ControlRigCompilation::AssignInput(uint32 node, uint32 pin,
                                                RigOperand target) noexcept {
    const Span<const Connection> inputs = InputsOf(node, pin);
    if (inputs.IsEmpty() || inputs[0].component != RigValueComponent::Whole) {
        auto constant = PinConstant(node, pin);
        if (!constant) {
            return Result<void>::Failure(constant.Error());
        }

        RigProgramCopy copy;
        copy.source = constant.Value();
        copy.target = target;
        if (auto copied = EmitCopy(copy); !copied) {
            return copied;
        }
    }

    for (const Connection& connection : inputs) {
        auto source = ReadSource(node, connection);
        if (!source) {
            return Result<void>::Failure(source.Error());
        }

        const RigProgramCopy copy{source.Value(), target, connection.sourceComponent,
                                  connection.component};
        // 변수를 자기 자신에 넣는 것이다.
        if (copy.source == copy.target && copy.sourceComponent == copy.targetComponent) {
            continue;
        }

        if (auto copied = EmitCopy(copy); !copied) {
            return copied;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::AssignStorage(uint32 node, uint32 pin,
                                                  RigOperand storage) noexcept {
    // 변수의 성분을 읽어 같은 변수의 다른 성분에 넣으면 앞의 복사가 뒤의 것이 읽을 값을 바꾼다.
    bool readsItself = false;
    for (const Connection& connection : InputsOf(node, pin)) {
        const bool isWhole = connection.component == RigValueComponent::Whole;
        readsItself = readsItself || (!isWhole && IsFlow(connection.source, Kind::GetVariable) &&
                                      StorageOf(connection.source) == storage);
    }

    // 다른 노드가 제자리에서 고친 변수를 그 노드의 출력으로 읽을 수도 있다.
    for (const Connection& connection : InputsOf(node, pin)) {
        readsItself = readsItself || (connection.component != RigValueComponent::Whole &&
                                      !IsValueNode(connection.source) &&
                                      nodes_[connection.source].firstPlace != None &&
                                      PlaceOf(connection.source, connection.sourcePin) == storage);
    }

    if (!readsItself) {
        return AssignInput(node, pin, storage);
    }

    auto work = NewWork(TypeOf(node, pin));
    if (!work) {
        return Result<void>::Failure(work.Error());
    }

    if (auto assigned = AssignInput(node, pin, work.Value()); !assigned) {
        return assigned;
    }

    RigProgramCopy copy;
    copy.source = work.Value();
    copy.target = storage;
    return EmitCopy(copy);
}

Result<RigOperand> ControlRigCompilation::ReadInput(uint32 node, uint32 pin) noexcept {
    const Span<const Connection> inputs = InputsOf(node, pin);
    if (inputs.IsEmpty()) {
        return PinConstant(node, pin);
    }

    const Connection& first = inputs[0];
    if (inputs.Size() == 1 && first.component == RigValueComponent::Whole &&
        first.sourceComponent == RigValueComponent::Whole &&
        TypeOf(first.source, first.sourcePin) == TypeOf(node, pin)) {
        return ReadSource(node, first);
    }

    auto work = NewWork(TypeOf(node, pin));
    if (!work) {
        return work;
    }

    auto assigned = AssignInput(node, pin, work.Value());
    return assigned ? Move(work) : Result<RigOperand>::Failure(assigned.Error());
}

Result<RigOperand> ControlRigCompilation::ReadSource(uint32 node,
                                                     const Connection& connection) noexcept {
    if (IsFlow(connection.source, Kind::GetVariable)) {
        return Result<RigOperand>::Success(StorageOf(connection.source));
    }

    if (IsValueNode(connection.source) || IsFlow(connection.source, Kind::FunctionInput)) {
        return Result<RigOperand>::Success(
            RigOperand(PlaceOf(connection.source, connection.sourcePin)));
    }

    return ReadExecuted(node, connection);
}

Result<RigOperand> ControlRigCompilation::ReadExecuted(uint32 node,
                                                       const Connection& connection) noexcept {
    const Node& source = nodes_[connection.source];
    if (source.event != event_ || source.block == None) {
        const StringView message =
            source.event == None
                ? StringView("The value comes from a node that is not connected to an event")
            : source.event != event_
                ? StringView("The value comes from a node of another event. Use a variable")
                : StringView("The value comes from a node that runs later");
        auto reported = Report(Code::ValueNotReady, node, connection.name, message);
        return reported ? DefaultConstant(TypeOf(connection.source, connection.sourcePin))
                        : Result<RigOperand>::Failure(reported.Error());
    }

    const RigOperand place = PlaceOf(connection.source, connection.sourcePin);
    // 변수를 제자리에서 고친 출력은 언제나 그 변수의 값이다.
    if (IsVisible(connection.source) || IsStorage(place)) {
        return Result<RigOperand>::Success(RigOperand(place));
    }

    if (auto added = ResetOutput(connection, place); !added) {
        return Result<RigOperand>::Failure(added.Error());
    }

    // 반복의 결과를 밖에서 읽는 것은 흔한 일이다.
    if (!IsLoop(connection.source)) {
        if (auto reported = Report(Code::ValueMaybeMissing, node, connection.name,
                                   "The node that makes the value may not have run. The value is "
                                   "then the default of its type",
                                   nodegraph::GraphDiagnosticSeverity::Warning);
            !reported) {
            return Result<RigOperand>::Failure(reported.Error());
        }
    }

    return Result<RigOperand>::Success(RigOperand(place));
}

Result<void> ControlRigCompilation::ResetOutput(const Connection& connection,
                                                RigOperand place) noexcept {
    // 읽는 곳이 돌 때마다 한 번씩 되돌린다: 닫힌 블록 가운데 가장 바깥 것을 고르는 명령의 바로
    // 앞이다. 사이에 있는 반복의 몸통은 첫 명령 앞에서 차례마다 되돌린다. 더 뒤에 두면 앞에서 나간
    // Continue나 Break가 되돌리는 것까지 건너뛰어, 마지막 차례에 돌지 않은 값이 앞 차례의 것으로
    // 보인다.
    const uint32 first = nodes_[connection.source].block;
    const nodegraph::PinTypeId type = TypeOf(connection.source, connection.sourcePin);
    for (uint32 block = first;; block = blocks_[block].parent) {
        const Block& closed = blocks_[block];
        // 반복의 번호와 원소는 자기 몸통의 차례마다 LoopBegin이 새로 쓴다.
        const bool isOwnBody = block == first && IsLoop(connection.source);
        if (closed.isLoopBody && !isOwnBody) {
            // 몸통의 첫 명령은 LoopBegin의 다음이다.
            if (auto added = InsertReset(type, connection.source, place, closed.start + 1);
                !added) {
                return added;
            }
        }

        if (blocks_[closed.parent].isOpen) {
            return InsertReset(type, connection.source, place, closed.start);
        }
    }
}

Result<void> ControlRigCompilation::InsertReset(nodegraph::PinTypeId type, uint32 node,
                                                RigOperand place, uint32 position) noexcept {
    auto added =
        insertionKeys_.FindOrAdd((static_cast<uint64>(position) << 32) | place.bits, uint32(node));
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value().outcome == InsertOutcome::AlreadyPresent) {
        return Result<void>::Success();
    }

    auto constant = DefaultConstant(type);
    if (!constant) {
        return Result<void>::Failure(constant.Error());
    }

    RigProgramCopy copy;
    copy.source = constant.Value();
    copy.target = place;
    const auto index = static_cast<uint32>(copies_.Size());
    if (auto pushed = copies_.TryPushBack(copy); !pushed) {
        return pushed;
    }

    return insertions_.TryPushBack(Insertion{position, index, node});
}

} // namespace rocks
