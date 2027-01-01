#include "BakeEdits.h"

#include <Core/Math/MathUtility.h>

namespace rocks::bake_session {

void BakeEdits::Note(uint64 now) noexcept {
    hasEdit_ = true;
    dueAt_ = now + delay_;
}

void BakeEdits::SetEditing(bool isEditing, uint64 now) noexcept {
    if (isEditing == isEditing_) {
        return;
    }

    isEditing_ = isEditing;
    if (!isEditing) {
        Note(now);
    }
}

void BakeEdits::MakeDue() noexcept {
    hasEdit_ = true;
    dueAt_ = 0;
}

void BakeEdits::Take() noexcept {
    hasEdit_ = false;
    hasRetry_ = false;
}

void BakeEdits::Retry(uint64 now) noexcept {
    hasRetry_ = true;
    retryAt_ = now + retryDelay_;
    retryDelay_ = math::Min(retryDelay_ * 2, LongestRetryNanoseconds);
}

void BakeEdits::NoteRead() noexcept {
    hasRetry_ = false;
    retryDelay_ = FirstRetryNanoseconds;
}

BakeEditState BakeEdits::State(uint64 now) const noexcept {
    if (isEditing_) {
        return BakeEditState::Waiting;
    }

    if (hasEdit_) {
        return now >= dueAt_ ? BakeEditState::Due : BakeEditState::Waiting;
    }

    return hasRetry_ && now >= retryAt_ ? BakeEditState::Due : BakeEditState::None;
}

} // namespace rocks::bake_session
