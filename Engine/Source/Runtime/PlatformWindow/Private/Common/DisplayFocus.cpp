#include "DisplayFocus.h"

namespace rocks::platform {

void DisplayFocus::NoteChanged(uint64 now) noexcept {
    changedAt_ = now;
    mayReclaim_ = true;
}

void DisplayFocus::NoteLeft() noexcept {
    left_ = true;
}

DisplayFocus::Action DisplayFocus::Settle(Front front, uint64 now) noexcept {
    if (!left_ || front == Front::Nobody) {
        return Action::None;
    }

    if (front == Front::Hidden) {
        if (!hidden_) {
            hidden_ = true;
            hiddenAt_ = now;
        }

        if (now - hiddenAt_ < HiddenNanoseconds || hiddenReclaims_ == MaxHiddenReclaims) {
            return Action::None;
        }

        hiddenAt_ = now;
        ++hiddenReclaims_;
        return Action::Reclaim;
    }

    hidden_ = false;
    hiddenReclaims_ = 0;
    if (front == Front::Ours) {
        left_ = false;
        return Action::None;
    }

    if (mayReclaim_ && now - changedAt_ <= ChangeNanoseconds) {
        mayReclaim_ = false;
        return Action::Reclaim;
    }

    left_ = false;
    mayReclaim_ = false;
    return Action::Leave;
}

} // namespace rocks::platform
