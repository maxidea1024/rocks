#include "RigProgramLinker.h"

#include <Core/Math/MathUtility.h>

// 이벤트의 구간, 반복의 짝, 점프를 검사한다(Docs/Design/ControlRig 7.3절).
namespace rocks {

namespace {

Result<void> Corrupt() noexcept {
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace

Result<void> RigProgramLinker::LinkEvents() noexcept {
    const uint32 count = static_cast<uint32>(tables_.instructions.Size());
    if (tables_.events.IsEmpty()) {
        return count == 0 ? Result<void>::Success() : Corrupt();
    }

    if (tables_.events[0].firstInstruction != 0) {
        return Corrupt();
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
            return Corrupt();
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
        return Corrupt();
    }

    const RigValueType type = place.location.type;
    if (isSwitch ? type != RigValueType::Int && type != RigValueType::Enum
                 : type != RigValueType::Bool) {
        return Corrupt();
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
        return Corrupt();
    }

    const RigInstruction& closing = program_.instructions_[end];
    if (closing.opcode != RigOpcode::LoopEnd || closing.first != index) {
        return Corrupt();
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
        return instruction.first < program_.copies_.Size() ? Result<void>::Success() : Corrupt();
    case RigOpcode::JumpIfFalse:
        return AddCondition(instruction.second, false);
    case RigOpcode::JumpTable:
        return AddCondition(instruction.first, true);
    case RigOpcode::LoopBegin:
        return OpenLoopAt(index, program_.events_[event]);
    case RigOpcode::LoopEnd:
        if (openLoopCount_ == 0 || openLoops_[openLoopCount_ - 1].end != index) {
            return Corrupt();
        }

        --openLoopCount_;
        return Result<void>::Success();
    case RigOpcode::LoopExit:
    case RigOpcode::LoopContinue:
        return openLoopCount_ != 0 ? Result<void>::Success() : Corrupt();
    case RigOpcode::CallEvent:
        return instruction.first < program_.events_.Size() ? Result<void>::Success() : Corrupt();
    }

    return Corrupt();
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
                return Corrupt();
            }
        }
    }

    return AreEventCallsValid() ? Result<void>::Success() : Corrupt();
}

} // namespace rocks
