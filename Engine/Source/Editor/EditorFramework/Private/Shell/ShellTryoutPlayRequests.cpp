#include "ShellTryoutPlayRequests.h"

namespace rocks::editor {

bool ShellTryoutPlayRequests::Cancel() noexcept {
    const bool waited = waiting_;
    requested_ = false;
    waiting_ = false;
    restart_ = false;
    return waited;
}

TryoutPlayStep ShellTryoutPlayRequests::Next(bool dirty) noexcept {
    if (!requested_) {
        return TryoutPlayStep::None;
    }

    if (dirty) {
        if (waiting_) {
            return TryoutPlayStep::Waiting;
        }

        waiting_ = true;
        return TryoutPlayStep::WaitBegan;
    }

    requested_ = false;
    waiting_ = false;
    return TryoutPlayStep::Start;
}

bool ShellTryoutPlayRequests::TakeRestart() noexcept {
    const bool restart = restart_;
    restart_ = false;
    return restart;
}

} // namespace rocks::editor
