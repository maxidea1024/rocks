#include "SocketViewState.h"

namespace rocks::editor {

namespace socket_view_state_file {

namespace {

bool Has(Span<const uint32> values, uint32 value) noexcept {
    for (const uint32 known : values) {
        if (known == value) {
            return true;
        }
    }

    return false;
}

// limit 이상이거나 앞에 나온 번호를 뺀다.
void KeepDistinct(Array<uint32>& sockets, usize limit) noexcept {
    for (usize index = sockets.Size(); index > 0; --index) {
        const uint32 socket = sockets[index - 1];
        if (socket >= limit || Has(Span<const uint32>(sockets.Data(), index - 1), socket)) {
            (void)sockets.TryRemoveAt(index - 1);
        }
    }
}

} // namespace

} // namespace socket_view_state_file

using namespace socket_view_state_file;

bool SameSockets(Span<const uint32> a, Span<const uint32> b) noexcept {
    if (a.Size() != b.Size()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (a[index] != b[index]) {
            return false;
        }
    }

    return true;
}

bool SocketViewState::IsSelected(uint32 socket) const noexcept {
    return Has(selected_.View(), socket);
}

void SocketViewState::Select(Array<uint32>&& sockets) noexcept {
    KeepDistinct(sockets, entries_.Size());
    const Array<uint32>& next = sockets;
    if (SameSockets(selected_.View(), next.View())) {
        return;
    }

    selected_ = Move(sockets);
    changed_.ExecuteIfBound();
    if (!selected_.IsEmpty()) {
        picked_.ExecuteIfBound();
    }
}

void SocketViewState::Clear() noexcept {
    if (!selected_.IsEmpty()) {
        selected_.Clear();
        changed_.ExecuteIfBound();
    }
}

void SocketViewState::Replace(Array<SocketEntry>&& entries) noexcept {
    const Array<SocketEntry>& next = entries;
    for (uint32& socket : selected_) {
        socket = FindMoved(socket, next.View());
    }

    KeepDistinct(selected_, next.Size());
    entries_ = Move(entries);
    changed_.ExecuteIfBound();
}

uint32 SocketViewState::FindMoved(uint32 socket, Span<const SocketEntry> next) const noexcept {
    const Name name = entries_[socket].name;
    if (socket < next.Size() && next[socket].name == name) {
        return socket;
    }

    for (uint32 index = 0; index < next.Size(); ++index) {
        if (next[index].name == name) {
            return index;
        }
    }

    // 수가 그대로면 이름을 바꾼 것이다.
    return next.Size() == entries_.Size() ? socket : static_cast<uint32>(next.Size());
}

} // namespace rocks::editor
