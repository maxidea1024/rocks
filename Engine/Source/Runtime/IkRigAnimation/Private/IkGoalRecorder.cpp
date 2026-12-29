#include "IkGoalRecorder.h"

namespace rocks::detail {

IkGoalRecorder::IkGoalRecorder(Allocator& allocator) noexcept : records_(allocator) {
}

void IkGoalRecorder::SetTime(double seconds) noexcept {
    seconds_ = seconds;
}

void IkGoalRecorder::Begin(const void* node) noexcept {
    node_ = node;
    for (usize index = records_.Size(); index > 0; --index) {
        const IkGoalRecord& record = records_[index - 1];
        if (record.node == node || !IsKept(record, seconds_)) {
            (void)records_.TryRemoveAtSwap(index - 1);
        }
    }
}

void IkGoalRecorder::Add(const IkGoalRecord& record) noexcept {
    IkGoalRecord added = record;
    added.node = node_;
    added.seconds = seconds_;
    (void)records_.TryPushBack(added);
}

void IkGoalRecorder::Clear() noexcept {
    records_.Clear();
}

} // namespace rocks::detail
