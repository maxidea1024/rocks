#include <Base/NumericLimits.h>
#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeTasksCompletionStatus.h>

namespace rocks {

namespace {

// 완료 칸 버퍼 한 칸의 bit 수다(uint32).
constexpr uint32 StateTreeStatusWordBits = 32;

// task status 값의 첫 버퍼 bit·둘째 버퍼 bit다(00 Running, 01 Stopped, 10 Succeeded, 11 Failed).
constexpr uint8 StateTreeStatusFirstBit = 0x1;
constexpr uint8 StateTreeStatusSecondBit = 0x2;

static_assert(static_cast<uint8>(StateTreeTaskStatus::Stopped) == StateTreeStatusFirstBit);
static_assert(static_cast<uint8>(StateTreeTaskStatus::Succeeded) == StateTreeStatusSecondBit);
static_assert(static_cast<uint8>(StateTreeTaskStatus::Failed) ==
              (StateTreeStatusFirstBit | StateTreeStatusSecondBit));

} // namespace

StateTreeTasksCompletionStatus::StateTreeTasksCompletionStatus(
    uint32* first, uint32* second, uint32 mask, uint32 bitIndex, uint32 taskCount,
    StateTreeTaskCompletionType control) noexcept
    : first_(first), second_(second), mask_(mask), bitIndex_(bitIndex), taskCount_(taskCount),
      control_(control) {
    if (first_ == nullptr || second_ == nullptr ||
        bitIndex_ + taskCount_ > StateTreeStatusWordBits) {
        platform::Fatal("StateTreeTasksCompletionStatus range is out of its status word");
    }
}

uint32 StateTreeTasksCompletionStatus::TaskBit(uint32 taskIndex) const noexcept {
    const uint32 bit = bitIndex_ + taskIndex;
    if (bit >= StateTreeStatusWordBits) {
        platform::Fatal("StateTreeTasksCompletionStatus task index is out of its status word");
    }

    return 1u << bit;
}

StateTreeTaskStatus StateTreeTasksCompletionStatus::Status(uint32 taskIndex) const noexcept {
    const uint32 bit = TaskBit(taskIndex);
    uint8 value = 0;
    if ((*first_ & bit) != 0) {
        value |= StateTreeStatusFirstBit;
    }

    if ((*second_ & bit) != 0) {
        value |= StateTreeStatusSecondBit;
    }

    return static_cast<StateTreeTaskStatus>(value);
}

StateTreeTaskStatus StateTreeTasksCompletionStatus::CompletionStatus() const noexcept {
    const uint32 first = *first_ & mask_;
    const uint32 second = *second_ & mask_;
    if ((first & second) != 0) {
        return StateTreeTaskStatus::Failed;
    }

    if (control_ == StateTreeTaskCompletionType::All) {
        if (second == mask_) {
            return StateTreeTaskStatus::Succeeded;
        }

        if (first == mask_) {
            return StateTreeTaskStatus::Stopped;
        }

        // Succeeded와 Stopped가 섞여 모두 끝났으면 Succeeded다(UE).
        return (first | second) == mask_ ? StateTreeTaskStatus::Succeeded
                                         : StateTreeTaskStatus::Running;
    }

    if (second != 0) {
        return StateTreeTaskStatus::Succeeded;
    }

    return first != 0 ? StateTreeTaskStatus::Stopped : StateTreeTaskStatus::Running;
}

bool StateTreeTasksCompletionStatus::IsConsideredForCompletion(uint32 taskIndex) const noexcept {
    return (TaskBit(taskIndex) & mask_) != 0;
}

bool StateTreeTasksCompletionStatus::IsRunning(uint32 taskIndex) const noexcept {
    return ((*first_ | *second_) & TaskBit(taskIndex)) == 0;
}

bool StateTreeTasksCompletionStatus::HasAnyFailed() const noexcept {
    return (*first_ & *second_ & mask_) != 0;
}

bool StateTreeTasksCompletionStatus::IsCompleted() const noexcept {
    const uint32 completed = (*first_ | *second_) & mask_;
    if (control_ == StateTreeTaskCompletionType::All) {
        return HasAnyFailed() || completed == mask_;
    }

    return completed != 0;
}

StateTreeTaskStatus
StateTreeTasksCompletionStatus::SetStatusWithPriority(uint32 taskIndex,
                                                      StateTreeTaskStatus status) noexcept {
    const StateTreeTaskStatus current = Status(taskIndex);
    if (static_cast<uint8>(status) <= static_cast<uint8>(current)) {
        return current;
    }

    const uint32 bit = TaskBit(taskIndex);
    *first_ &= ~bit;
    *second_ &= ~bit;
    const uint8 value = static_cast<uint8>(status);
    if ((value & StateTreeStatusFirstBit) != 0) {
        *first_ |= bit;
    }

    if ((value & StateTreeStatusSecondBit) != 0) {
        *second_ |= bit;
    }

    return status;
}

void StateTreeTasksCompletionStatus::SetCompletionStatus(StateTreeTaskStatus status) noexcept {
    *first_ &= ~mask_;
    *second_ &= ~mask_;
    const uint8 value = static_cast<uint8>(status);
    if ((value & StateTreeStatusFirstBit) != 0) {
        *first_ |= mask_;
    }

    if ((value & StateTreeStatusSecondBit) != 0) {
        *second_ |= mask_;
    }
}

void StateTreeTasksCompletionStatus::ResetStatus() noexcept {
    uint32 taskBits = 0;
    if (taskCount_ == StateTreeStatusWordBits) {
        taskBits = NumericLimits<uint32>::Max();
    } else if (taskCount_ != 0) {
        taskBits = ((1u << taskCount_) - 1u) << bitIndex_;
    }

    const uint32 clear = ~(taskBits | mask_);
    *first_ &= clear;
    *second_ &= clear;
}

} // namespace rocks
