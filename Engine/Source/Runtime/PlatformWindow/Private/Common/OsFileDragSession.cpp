#include "OsFileDragSession.h"

#include <Core/Diagnostics/Log.h>

namespace rocks::platform {

namespace {

constexpr LogCategory LogOsFileDrag{"PlatformWindow.OsFileDrag"};

} // namespace

void OsFileDragSession::SetHandler(Window::OsFileDragHandler&& handler) noexcept {
    if (dispatching_) {
        pending_ = Move(handler);
        replacing_ = true;
        return;
    }

    handler_ = Move(handler);
    if (!handler_.IsBound()) {
        active_ = false;
    }
}

bool OsFileDragSession::HasHandler() const noexcept {
    return replacing_ ? pending_.IsBound() : handler_.IsBound();
}

bool OsFileDragSession::IsDispatching() const noexcept {
    return dispatching_;
}

bool OsFileDragSession::IsActive() const noexcept {
    return active_;
}

bool OsFileDragSession::Enter(bool files, bool copyAllowed, IntVec2 point,
                              Span<const String> paths) noexcept {
    // 앞 세션이 끝 신호 없이 남았으면 먼저 끝낸다(OS가 Leave를 빠뜨린 경우).
    Leave();
    files_ = files;
    paths_ = files ? paths : Span<const String>{};
    copyAllowed_ = copyAllowed;
    if (!files_ || !copyAllowed || !handler_.IsBound()) {
        return false;
    }

    active_ = true;
    return Dispatch(OsFileDragPhase::Enter, point, paths_);
}

bool OsFileDragSession::Over(bool copyAllowed, IntVec2 point) noexcept {
    if (!files_ || !handler_.IsBound()) {
        return false;
    }

    copyAllowed_ = copyAllowed;
    if (!copyAllowed) {
        // 원본이 복사를 막으면 받을 수 없다 — 활성 세션은 Leave를 한 번만 보낸다.
        if (active_) {
            active_ = false;
            (void)Dispatch(OsFileDragPhase::Leave, point, {});
        }

        return false;
    }

    if (!active_) {
        active_ = true;
        (void)Dispatch(OsFileDragPhase::Enter, point, paths_);
        if (!active_) {
            return false;
        }
    }

    return Dispatch(OsFileDragPhase::Over, point, {});
}

void OsFileDragSession::Leave() noexcept {
    files_ = false;
    paths_ = {};
    if (!active_) {
        return;
    }

    active_ = false;
    (void)Dispatch(OsFileDragPhase::Leave, {}, {});
}

bool OsFileDragSession::BeginDrop(IntVec2 point) noexcept {
    if (Over(copyAllowed_, point)) {
        return true;
    }

    Leave();
    return false;
}

bool OsFileDragSession::Drop(IntVec2 point, Span<const String> paths) noexcept {
    files_ = false;
    paths_ = {};
    if (!active_) {
        return false;
    }

    active_ = false;
    return Dispatch(OsFileDragPhase::Drop, point, paths);
}

bool OsFileDragSession::Dispatch(OsFileDragPhase phase, IntVec2 point,
                                 Span<const String> paths) noexcept {
    if (dispatching_) {
        // OS 대상은 콜백 안에서 다시 들어오지 않는다 — 들어오면 처리기가 메시지를 펌프한 것이다.
        Log::Warning(LogOsFileDrag, "An OS file drag phase arrived inside its own callback");
        return false;
    }

    if (!handler_.IsBound()) {
        return false;
    }

    dispatching_ = true;
    const bool accepted = handler_.Execute(phase, point, paths);
    dispatching_ = false;
    if (replacing_) {
        replacing_ = false;
        handler_ = Move(pending_);
        if (!handler_.IsBound()) {
            active_ = false;
        }
    }

    return accepted;
}

} // namespace rocks::platform
