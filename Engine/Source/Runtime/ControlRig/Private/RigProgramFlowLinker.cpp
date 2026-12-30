#include "RigProgramLinker.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

// 이벤트의 구간, 반복의 짝, 점프를 검사한다(Docs/Design/ControlRig 7.3절).
namespace rocks {

namespace {

Result<void> CorruptFlow() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace

Result<void> RigProgramLinker::LinkEvents() noexcept {
    const uint32 count = static_cast<uint32>(tables_.instructions.Size());
    if (tables_.events.IsEmpty()) {
        return count == 0 ? Result<void>::Success() : CorruptFlow();
    }

    if (tables_.events[0].firstInstruction != 0) {
        return CorruptFlow();
    }

    for (usize index = 0; index < tables_.events.Size(); ++index) {
        const RigProgramEvent& source = tables_.events[index];
        const uint32 end =
            index + 1 < tables_.events.Size() ? tables_.events[index + 1].firstInstruction : count;
        const bool isNamed = source.event == RigEvent::Named;
        if (static_cast<uint32>(source.event) >= RigEventCount || !source.name.IsValid() ||
            source.name.IsNone() == isNamed ||
            program_.FindEvent(source.event, source.name) != RigProgram::NoIndex ||
            source.firstInstruction >= end || end > count ||
            tables_.instructions[end - 1].opcode != RigOpcode::End) {
            return CorruptFlow();
        }

        const RigProgram::Event linked{source.event, source.name, source.firstInstruction, end};
        if (auto added = program_.events_.TryPushBack(linked); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RigProgramLinker::AddCondition(uint32& operand, bool isSwitch) noexcept {
    Place place;
    if (operand >= tables_.operands.Size() || !FindPlace(tables_.operands[operand], false, place) ||
        place.isArray) {
        return CorruptFlow();
    }

    const RigValueType type = place.location.type;
    if (isSwitch ? type != RigValueType::Int && type != RigValueType::Enum
                 : type != RigValueType::Bool) {
        return CorruptFlow();
    }

    operand = static_cast<uint32>(program_.conditions_.Size());
    return program_.conditions_.TryPushBack(place.location);
}

Result<void> RigProgramLinker::OpenLoopAt(uint32 index, const RigProgram::Event& event) noexcept {
    const RigInstruction& instruction = program_.instructions_[index];
    const uint32 loop = instruction.first;
    const uint32 end = instruction.second;
    const uint32 outerEnd =
        openLoopCount_ == 0 ? event.endInstruction : openLoops_[openLoopCount_ - 1].end;
    if (loop >= usedLoops_.Size() || usedLoops_[loop] || end <= index || end >= outerEnd ||
        openLoopCount_ == RigProgramLimits::LoopDepth) {
        return CorruptFlow();
    }

    const RigInstruction& closing = program_.instructions_[end];
    if (closing.opcode != RigOpcode::LoopEnd || closing.first != index) {
        return CorruptFlow();
    }

    usedLoops_[loop] = true;
    program_.loops_[loop].isNested = openLoopCount_ != 0;
    openLoops_[openLoopCount_++] = OpenLoop{index, end, loop};
    return Result<void>::Success();
}

Result<void> RigProgramLinker::LinkInstruction(uint32 index, uint32 event) noexcept {
    RigInstruction& instruction = program_.instructions_[index];
    owners_[index] =
        openLoopCount_ == 0 ? RigProgram::NoIndex : openLoops_[openLoopCount_ - 1].begin;
    switch (instruction.opcode) {
    case RigOpcode::End:
    case RigOpcode::Jump:
        return Result<void>::Success();
    case RigOpcode::Call:
        return LinkCall(instruction);
    case RigOpcode::Copy:
        return instruction.first < program_.copies_.Size() ? Result<void>::Success()
                                                           : CorruptFlow();
    case RigOpcode::JumpIfFalse:
        return AddCondition(instruction.second, false);
    case RigOpcode::JumpTable:
        return AddCondition(instruction.first, true);
    case RigOpcode::LoopBegin:
        return OpenLoopAt(index, program_.events_[event]);
    case RigOpcode::LoopEnd:
        if (openLoopCount_ == 0 || openLoops_[openLoopCount_ - 1].end != index) {
            return CorruptFlow();
        }

        --openLoopCount_;
        return Result<void>::Success();
    case RigOpcode::LoopExit:
    case RigOpcode::LoopContinue:
        return openLoopCount_ != 0 ? Result<void>::Success() : CorruptFlow();
    case RigOpcode::CallEvent:
        return instruction.first < program_.events_.Size() ? Result<void>::Success()
                                                           : CorruptFlow();
    }

    return CorruptFlow();
}

bool RigProgramLinker::AreJumpsValid(uint32 index, const RigProgram::Event& event) noexcept {
    const RigInstruction& instruction = program_.instructions_[index];
    const auto isTarget = [&](uint32 target) noexcept {
        return target > index && target < event.endInstruction && owners_[target] == owners_[index];
    };
    switch (instruction.opcode) {
    case RigOpcode::Jump:
    case RigOpcode::JumpIfFalse:
        return isTarget(instruction.first);
    case RigOpcode::JumpTable: {
        const uint64 end = static_cast<uint64>(instruction.second) + instruction.third;
        // 여러 명령이 같은 항목을 가리킬 수 있어, 확인하는 시간이 표의 크기로 묶이도록 합을 본다.
        jumpEntries_ += instruction.third;
        if (end > program_.jumps_.Size() || jumpEntries_ > RigProgramLimits::Jumps) {
            return false;
        }

        for (uint32 entry = instruction.second; entry < end; ++entry) {
            const RigProgramJump& jump = program_.jumps_[entry];
            if (!isTarget(jump.target) ||
                (entry != instruction.second && jump.value <= program_.jumps_[entry - 1].value)) {
                return false;
            }
        }

        return true;
    }
    default:
        return true;
    }
}

bool RigProgramLinker::AreEventCallsValid() noexcept {
    for (uint32& depth : eventDepths_) {
        depth = 1;
    }

    // 부르는 쪽의 깊이를 바뀌지 않을 때까지 늘린다. 순환이면 한도를 넘는다.
    bool isChanged = true;
    while (isChanged) {
        isChanged = false;
        for (uint32 caller = 0; caller < program_.events_.Size(); ++caller) {
            const RigProgram::Event& event = program_.events_[caller];
            for (uint32 index = event.firstInstruction; index < event.endInstruction; ++index) {
                const RigInstruction& instruction = program_.instructions_[index];
                if (instruction.opcode != RigOpcode::CallEvent) {
                    continue;
                }

                const uint32 depth = eventDepths_[instruction.first] + 1;
                if (depth > RigProgramLimits::EventDepth) {
                    return false;
                }

                if (depth > eventDepths_[caller]) {
                    eventDepths_[caller] = depth;
                    isChanged = true;
                }
            }
        }
    }

    return true;
}

bool RigProgramLinker::IsVariable(const Location& location) const noexcept {
    // 쓸 수 있는 자리는 작업과 변수뿐이다.
    return location.home == RigProgram::Home::InstanceArrays
               ? location.offset >= firstVariableArray_
               : location.home == RigProgram::Home::Instance &&
                     location.offset >= firstVariableByte_;
}

bool RigProgramLinker::ChangesByItself(const RigInstruction& instruction) const noexcept {
    switch (instruction.opcode) {
    case RigOpcode::Call: {
        const RigProgram::Node& node = program_.nodes_[instruction.first];
        const RigNodeType& type = node.registered.type;
        if (type.changesOverTime || (type.stateSize != 0 && type.stateUse != RigStateUse::Cache)) {
            return true;
        }

        for (uint32 index = 0; index < node.outputCount; ++index) {
            if (IsVariable(program_.outputs_[node.firstOutput + index].location)) {
                return true;
            }
        }

        return false;
    }
    case RigOpcode::Copy:
        return IsVariable(program_.copies_[instruction.first].target);
    case RigOpcode::LoopBegin: {
        const RigProgram::Loop& loop = program_.loops_[instruction.first];
        return (loop.hasIndex && IsVariable(loop.index)) ||
               (loop.hasRatio && IsVariable(loop.ratio)) ||
               (loop.hasElement && IsVariable(loop.element));
    }
    default:
        return false;
    }
}

Result<void> RigProgramLinker::FindChanges() noexcept {
    // 매 프레임 도는 이벤트와 그것이 부르는 이벤트다. 저마다 한 번만 본다.
    Array<uint32> found(allocator_);
    Array<bool> isFound(allocator_);
    if (auto resized = isFound.TryResize(program_.events_.Size()); !resized) {
        return resized;
    }

    if (auto reserved = found.TryReserve(program_.events_.Size()); !reserved) {
        return reserved;
    }

    for (const RigEvent event : {RigEvent::PreForward, RigEvent::Forward, RigEvent::PostForward}) {
        if (const uint32 index = program_.FindEvent(event); index != RigProgram::NoIndex) {
            isFound[index] = true;
            (void)found.TryPushBack(index);
        }
    }

    for (usize next = 0; next < found.Size(); ++next) {
        const RigProgram::Event& event = program_.events_[found[next]];
        for (uint32 index = event.firstInstruction; index < event.endInstruction; ++index) {
            const RigInstruction& instruction = program_.instructions_[index];
            if (ChangesByItself(instruction)) {
                program_.changesWithoutInput_ = true;
                return Result<void>::Success();
            }

            if (instruction.opcode == RigOpcode::CallEvent && !isFound[instruction.first]) {
                isFound[instruction.first] = true;
                (void)found.TryPushBack(instruction.first);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> RigProgramLinker::LinkInstructions() noexcept {
    if (auto added = program_.instructions_.TryAppend(tables_.instructions); !added) {
        return added;
    }

    if (auto added = program_.jumps_.TryAppend(tables_.jumps); !added) {
        return added;
    }

    if (auto resized = owners_.TryResize(tables_.instructions.Size()); !resized) {
        return resized;
    }

    if (auto resized = eventDepths_.TryResize(tables_.events.Size()); !resized) {
        return resized;
    }

    for (uint32 event = 0; event < program_.events_.Size(); ++event) {
        const RigProgram::Event range = program_.events_[event];
        for (uint32 index = range.firstInstruction; index < range.endInstruction; ++index) {
            if (auto linked = LinkInstruction(index, event); !linked) {
                return linked;
            }
        }

        // 반복은 구간 안에서 닫힌다. OpenLoopAt이 LoopEnd의 자리를 확인했다.
        ROCKS_ASSERT(openLoopCount_ == 0);
        for (uint32 index = range.firstInstruction; index < range.endInstruction; ++index) {
            if (!AreJumpsValid(index, range)) {
                return CorruptFlow();
            }
        }
    }

    return AreEventCallsValid() ? Result<void>::Success() : CorruptFlow();
}

} // namespace rocks
