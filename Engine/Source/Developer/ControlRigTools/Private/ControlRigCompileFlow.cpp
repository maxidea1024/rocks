#include "ControlRigCompilation.h"

#include <ControlRig/RigProgramLimits.h>
#include <ControlRigTools/ControlRigPinType.h>
#include <Core/Algorithms.h>

// 이벤트의 실행 줄을 따라가며 명령을 만든다(Docs/Design/ControlRig 8.7절).
namespace rocks {

// --- 명령 ---

Result<void> ControlRigCompilation::Emit(RigOpcode opcode, uint32 first, uint32 second,
                                         uint32 third) noexcept {
    // If가 If를 쓰는 그래프는 갈래마다 같은 노드를 다시 만들어 작은 문서도 매우 커질 수 있다.
    if (instructions_.Size() + code_.Size() >= RigProgramLimits::Instructions) {
        return Stop(Code::ProgramTooLarge, current_, "The rig needs too many instructions");
    }

    if (auto added = code_.TryPushBack(RigInstruction{opcode, first, second, third}); !added) {
        return added;
    }

    return codeNodes_.TryPushBack(uint32(current_));
}

Result<void> ControlRigCompilation::EmitCopy(const RigProgramCopy& copy) noexcept {
    const auto index = static_cast<uint32>(copies_.Size());
    auto added = copies_.TryPushBack(copy);
    return added ? Emit(RigOpcode::Copy, index) : Move(added);
}

Result<uint32> ControlRigCompilation::AddOperand(RigOperand operand) noexcept {
    const auto index = static_cast<uint32>(operands_.Size());
    auto added = operands_.TryPushBack(operand);
    return added ? Result<uint32>::Success(uint32(index)) : Result<uint32>::Failure(added.Error());
}

Result<void> ControlRigCompilation::EmitJump(uint32& pending) noexcept {
    // 목적지를 채우기 전까지 앞의 Jump의 자리를 적어 둔다.
    const uint32 jump = Here();
    if (auto emitted = Emit(RigOpcode::Jump, pending); !emitted) {
        return emitted;
    }

    pending = jump;
    return Result<void>::Success();
}

void ControlRigCompilation::LandJumps(uint32 pending) noexcept {
    while (pending != None) {
        const uint32 next = code_[pending].first;
        code_[pending].first = Here();
        pending = next;
    }
}

Result<void> ControlRigCompilation::EnterNesting() noexcept {
    if (nesting_ == MaxNesting) {
        return Stop(Code::ProgramTooLarge, current_, "The nodes are nested too deeply");
    }

    ++nesting_;
    return Result<void>::Success();
}

Result<void> ControlRigCompilation::OpenBlock(uint32 start, bool isLoopBody) noexcept {
    const auto index = static_cast<uint32>(blocks_.Size());
    if (auto added = blocks_.TryPushBack(Block{block_, start, isLoopBody, true}); !added) {
        return added;
    }

    block_ = index;
    return Result<void>::Success();
}

void ControlRigCompilation::CloseBlock() noexcept {
    blocks_[block_].isOpen = false;
    block_ = blocks_[block_].parent;
}

// --- 이벤트 ---

Result<void> ControlRigCompilation::EmitEvents() noexcept {
    // 여기까지 만든 작업 값은 지역 변수뿐이다.
    localWorks_ = static_cast<uint32>(works_.Size());
    for (uint32 event = 0; event < events_.Size(); ++event) {
        if (input_.isModular && !IsChecking()) {
            // 새 문서에는 늘 Forward가 있으므로 아무것도 잇지 않은 것은 없는 것으로 본다.
            const uint32 node = events_[event].node;
            auto reported = NextOf(node) == None
                                ? Result<void>::Success()
                                : Report(Code::ModularRigHasEvents, node, Name(),
                                         "A rig with modules cannot run its own graph; move the "
                                         "nodes to a module");
            if (!reported) {
                return reported;
            }

            continue;
        }

        if (auto emitted = EmitEvent(event); !emitted) {
            return emitted;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EmitEvent(uint32 event) noexcept {
    event_ = event;
    current_ = events_[event].node;
    code_.Clear();
    codeNodes_.Clear();
    insertions_.Clear();
    insertionKeys_.Clear();
    const auto firstJump = static_cast<uint32>(jumps_.Size());
    if (auto opened = OpenBlock(0); !opened) {
        return opened;
    }

    if (auto emitted = EmitChain(NextOf(events_[event].node)); !emitted) {
        return emitted;
    }

    if (probe_ != None && IsValueNode(probe_)) {
        if (auto ensured = EnsureValue(probe_); !ensured) {
            return ensured;
        }
    }

    CloseBlock();
    current_ = events_[event].node;
    if (auto emitted = Emit(RigOpcode::End); !emitted) {
        return emitted;
    }

    return FinishEvent(event, firstJump);
}

Result<void> ControlRigCompilation::FinishEvent(uint32 event, uint32 firstJump) noexcept {
    // 끼워 넣은 만큼 번호를 민다. shifts[i]는 i보다 앞에 들어간 수다.
    algo::Sort(insertions_.View(), [](const Insertion& left, const Insertion& right) noexcept {
        return left.position != right.position ? left.position < right.position
                                               : left.copy < right.copy;
    });
    Array<uint32> shifts(allocator_);
    if (auto resized = shifts.TryResize(code_.Size() + 1); !resized) {
        return resized;
    }

    for (uint32 index = 0, count = 0; index < shifts.Size(); ++index) {
        shifts[index] = count;
        while (count < insertions_.Size() && insertions_[count].position == index) {
            ++count;
        }
    }

    // 점프는 끼워 넣은 것부터 돌고, 반복의 짝은 원래 명령을 가리킨다.
    const auto base = static_cast<uint32>(instructions_.Size());
    const auto target = [&](uint32 index) noexcept { return base + index + shifts[index]; };
    const auto instruction = [&](uint32 index) noexcept {
        return base + index + shifts[index + 1];
    };
    if (auto added = programEvents_.TryPushBack(
            RigProgramEvent{events_[event].event, events_[event].name, base});
        !added) {
        return added;
    }

    for (usize index = firstJump; index < jumps_.Size(); ++index) {
        jumps_[index].target = target(jumps_[index].target);
    }

    const auto append = [&](const RigInstruction& value, uint32 node) noexcept {
        auto added = instructions_.TryPushBack(value);
        return added ? instructionNodes_.TryPushBack(uint32(node)) : Move(added);
    };
    usize next = 0;
    for (uint32 index = 0; index < code_.Size(); ++index) {
        for (; next < insertions_.Size() && insertions_[next].position == index; ++next) {
            if (auto added = append(RigInstruction{RigOpcode::Copy, insertions_[next].copy, 0, 0},
                                    insertions_[next].node);
                !added) {
                return added;
            }
        }

        RigInstruction moved = code_[index];
        switch (moved.opcode) {
        case RigOpcode::Jump:
        case RigOpcode::JumpIfFalse:
            moved.first = target(moved.first);
            break;
        case RigOpcode::LoopBegin:
            moved.second = instruction(moved.second);
            break;
        case RigOpcode::LoopEnd:
            moved.first = instruction(moved.first);
            break;
        default:
            break;
        }

        if (auto added = append(moved, codeNodes_[index]); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// --- 실행 줄 ---

Result<void> ControlRigCompilation::EmitChain(uint32 node) noexcept {
    while (node != None) {
        current_ = node;
        if (auto emitted = EmitStep(node); !emitted) {
            return emitted;
        }
    }

    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EmitNested(uint32 node) noexcept {
    if (node == None) {
        return Result<void>::Success();
    }

    if (auto entered = EnterNesting(); !entered) {
        return entered;
    }

    const uint32 outer = current_;
    auto emitted = EmitChain(node);
    current_ = outer;
    --nesting_;
    return emitted;
}

Result<void> ControlRigCompilation::EmitBody(uint32 target, uint32 start) noexcept {
    if (auto opened = OpenBlock(start); !opened) {
        return opened;
    }

    auto emitted = EmitNested(target);
    CloseBlock();
    return emitted;
}

Result<void> ControlRigCompilation::EmitStep(uint32& node) noexcept {
    if (IsRemoved(node)) {
        auto ensured = EnsureLiveInputs(node);
        node = NextOf(node);
        return ensured;
    }

    if (IsFlow(node, Kind::FunctionOutput)) {
        // 부르는 쪽이 읽는 핀만 계산한다.
        auto emitted = EmitFunctionOutput(node);
        node = None;
        return emitted;
    }

    if (auto ensured = EnsureInputs(node); !ensured) {
        return ensured;
    }

    if (nodes_[node].type->flow == nullptr) {
        auto emitted = EmitCall(node);
        node = NextOf(node);
        return emitted;
    }

    switch (nodes_[node].type->flow->kind) {
    case Kind::CallEvent: {
        auto emitted = Emit(RigOpcode::CallEvent, nodes_[node].reference);
        node = NextOf(node);
        return emitted;
    }
    case Kind::SetVariable: {
        auto assigned = AssignStorage(node, FindPinIndex(node, "Value"), StorageOf(node));
        node = NextOf(node);
        return assigned;
    }
    case Kind::CallFunction: {
        auto emitted = EmitCallFunction(node);
        node = NextOf(node);
        return emitted;
    }
    case Kind::Sequence:
        return EmitSequence(node);
    case Kind::Branch:
        return EmitBranch(node);
    case Kind::Switch:
        return EmitSwitch(node);
    case Kind::ForLoop:
    case Kind::ForEach:
        return EmitLoop(node);
    case Kind::Break:
    case Kind::Continue: {
        auto emitted = EmitLoopExit(node, IsFlow(node, Kind::Break) ? RigOpcode::LoopExit
                                                                    : RigOpcode::LoopContinue);
        node = None;
        return emitted;
    }
    default:
        break;
    }

    // 이벤트와 값 노드는 실행 입력이 없다.
    return Result<void>::Failure(ErrorCode::CorruptData);
}

Result<void> ControlRigCompilation::EmitLoopExit(uint32 node, RigOpcode opcode) noexcept {
    return loopDepth_ != loopBase_ ? Emit(opcode)
                                   : Report(Code::OutsideLoop, node, Name(),
                                            "The node only works inside the body of a loop");
}

Result<void> ControlRigCompilation::EmitSequence(uint32& node) noexcept {
    // 마지막 출력은 이 줄을 이어 간다. 긴 줄에서 겹치지 않는다.
    uint32 last = None;
    const uint32 sequence = node;
    for (uint32 pin = 0; pin < PinsOf(sequence).Size(); ++pin) {
        const uint32 target = uses_[nodes_[sequence].firstUse + pin].target;
        if (target == None) {
            continue;
        }

        if (auto emitted = EmitNested(last); !emitted) {
            return emitted;
        }

        last = target;
    }

    node = last;
    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EmitBranch(uint32& node) noexcept {
    const uint32 whenTrue = TargetOf(node, "True");
    const uint32 whenFalse = TargetOf(node, "False");
    const uint32 completed = TargetOf(node, "Completed");
    auto condition = ReadInput(node, FindPinIndex(node, "Condition"));
    if (!condition) {
        return Result<void>::Failure(condition.Error());
    }

    node = completed;
    if (whenTrue == None && whenFalse == None) {
        return Result<void>::Success();
    }

    auto operand = AddOperand(condition.Value());
    if (!operand) {
        return Result<void>::Failure(operand.Error());
    }

    const uint32 start = Here();
    if (auto emitted = Emit(RigOpcode::JumpIfFalse, 0, operand.Value()); !emitted) {
        return emitted;
    }

    if (auto emitted = EmitBody(whenTrue, start); !emitted) {
        return emitted;
    }

    uint32 ends = None;
    if (whenFalse != None) {
        if (auto emitted = EmitJump(ends); !emitted) {
            return emitted;
        }
    }

    code_[start].first = Here();
    if (auto emitted = EmitBody(whenFalse, start); !emitted) {
        return emitted;
    }

    LandJumps(ends);
    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EmitSwitch(uint32& node) noexcept {
    const uint32 source = node;
    const uint32 value = FindPinIndex(source, "Value");
    // 핀은 Value, 경우들, Default, Completed의 차례로 끝난다.
    const uint32 firstCase = value + 1;
    const uint32 defaultPin = static_cast<uint32>(PinsOf(source).Size()) - 2;
    const uint32 firstUse = nodes_[source].firstUse;
    auto chosen = ReadInput(source, value);
    if (!chosen) {
        return Result<void>::Failure(chosen.Error());
    }

    node = TargetOf(source, "Completed");
    bool isEmpty = true;
    for (uint32 pin = firstCase; pin <= defaultPin; ++pin) {
        isEmpty = isEmpty && uses_[firstUse + pin].target == None;
    }

    if (isEmpty) {
        return Result<void>::Success();
    }

    auto operand = AddOperand(chosen.Value());
    if (!operand) {
        return Result<void>::Failure(operand.Error());
    }

    // 이어지지 않은 경우도 표에 있어야 Default로 가지 않는다.
    const auto firstJump = static_cast<uint32>(jumps_.Size());
    const uint32 count = defaultPin - firstCase;
    const ControlRigEnum* const names = input_.catalog.PinTypes().Enum(TypeOf(source, value));
    for (uint32 index = 0; index < count; ++index) {
        const int64 number = names != nullptr ? names->entries[index].value : index;
        if (auto added = jumps_.TryPushBack(RigProgramJump{static_cast<int32>(number), None});
            !added) {
            return added;
        }
    }

    const uint32 start = Here();
    if (auto emitted = Emit(RigOpcode::JumpTable, operand.Value(), firstJump, count); !emitted) {
        return emitted;
    }

    // 표에 없으면 바로 다음 명령이다. 갈래는 핀의 차례로 만들므로 Default로 가는 점프를 둔다.
    // 그래야 뒤의 갈래가 앞의 것을 읽는 규칙이 다른 흐름 노드와 같다.
    uint32 toDefault = None;
    if (auto emitted = EmitJump(toDefault); !emitted) {
        return emitted;
    }

    uint32 ends = None;
    bool hasBody = false;
    for (uint32 pin = firstCase; pin <= defaultPin; ++pin) {
        const uint32 target = uses_[firstUse + pin].target;
        if (target == None) {
            continue;
        }

        // 앞의 갈래는 명령이 하나도 없어도 여기로 흘러들지 않아야 한다.
        if (hasBody) {
            if (auto emitted = EmitJump(ends); !emitted) {
                return emitted;
            }
        }

        hasBody = true;

        if (pin == defaultPin) {
            LandJumps(toDefault);
            toDefault = None;
        } else {
            jumps_[firstJump + pin - firstCase].target = Here();
        }

        if (auto emitted = EmitBody(target, start); !emitted) {
            return emitted;
        }
    }

    LandJumps(toDefault);
    LandJumps(ends);
    const Span<RigProgramJump> entries(jumps_.Data() + firstJump, count);
    for (RigProgramJump& jump : entries) {
        jump.target = jump.target == None ? Here() : jump.target;
    }

    algo::Sort(entries, [](const RigProgramJump& left, const RigProgramJump& right) noexcept {
        return left.value < right.value;
    });
    return Result<void>::Success();
}

Result<void> ControlRigCompilation::EmitLoop(uint32& node) noexcept {
    const uint32 source = node;
    const uint32 body = TargetOf(source, "Body");
    node = TargetOf(source, "Completed");
    if (loopDepth_ == RigProgramLimits::LoopDepth) {
        return Report(Code::LoopTooDeep, source, Name(), "Too many loops are inside each other");
    }

    auto repeated =
        ReadInput(source, FindPinIndex(source, IsFlow(source, Kind::ForEach) ? "Array" : "Count"));
    if (!repeated) {
        return Result<void>::Failure(repeated.Error());
    }

    const uint32 start = Here();
    if (auto opened = OpenBlock(start, true); !opened) {
        return opened;
    }

    // 결과는 몸통이 도는 동안의 값이므로 몸통의 블록에 있다.
    if (auto added = AddPlaces(source); !added) {
        return added;
    }

    RigProgramLoop loop;
    loop.source = repeated.Value();
    const auto addResult = [&](StringView key, RigOperand& result) noexcept {
        const uint32 pin = FindPinIndex(source, key);
        if (pin == None || !uses_[nodes_[source].firstUse + pin].isRead) {
            return Result<void>::Success();
        }

        auto work = NewWork(TypeOf(source, pin));
        if (!work) {
            return Result<void>::Failure(work.Error());
        }

        result = work.Value();
        PlaceOf(source, pin) = result;
        return Result<void>::Success();
    };
    if (auto added = addResult("Index", loop.index); !added) {
        return added;
    }

    if (auto added = addResult("Ratio", loop.ratio); !added) {
        return added;
    }

    if (auto added = addResult("Element", loop.element); !added) {
        return added;
    }

    const auto index = static_cast<uint32>(loops_.Size());
    if (auto added = loops_.TryPushBack(loop); !added) {
        return added;
    }

    if (auto emitted = Emit(RigOpcode::LoopBegin, index); !emitted) {
        return emitted;
    }

    ++loopDepth_;
    if (auto emitted = EmitNested(body); !emitted) {
        return emitted;
    }

    --loopDepth_;
    CloseBlock();
    code_[start].second = Here();
    return Emit(RigOpcode::LoopEnd, start);
}

} // namespace rocks
