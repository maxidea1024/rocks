#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::editor {

// 소켓 하나의 사본이다.
struct SocketEntry {
    Name name{};
    // 임포트가 만든 소켓이다.
    bool imported = false;
};

// 번호와 차례가 모두 같은지다.
bool SameSockets(Span<const uint32> a, Span<const uint32> b) noexcept;

// 정적 메시 창의 소켓 목록 사본과 고른 소켓이다(Docs/Design/MeshEditor 16.5절 1). Socket Manager
// 탭의 목록과 Details, viewport가 함께 본다. 고르기는 실행 취소 대상이 아니다. 소유 스레드
// 전용이다.
//
// 소켓은 정체성이 없는 값이라 목록이 바뀌면 번호와 이름으로 고른 소켓을 다시 찾는다.
//
// 사용 예:
//   Array<uint32> picked(allocator);
//   ... // 번호를 모은다
//   state.Select(Move(picked));
class SocketViewState final {
public:
    explicit SocketViewState(Allocator& allocator) noexcept
        : entries_(allocator), selected_(allocator), changed_(allocator) {
    }

    SocketViewState(const SocketViewState&) = delete;
    SocketViewState& operator=(const SocketViewState&) = delete;

    // 메시의 소켓 차례다. 다음 Replace까지 유효하다.
    Span<const SocketEntry> Entries() const noexcept {
        return entries_.View();
    }

    // 고른 번호들이고 끝이 마지막에 고른 것이다. 다음 바뀜까지 유효하다.
    Span<const uint32> Selected() const noexcept {
        return selected_.View();
    }

    bool IsSelected(uint32 socket) const noexcept;

    // Select에 넘길 목록을 만들 할당기다.
    Allocator& GetAllocator() const noexcept {
        return selected_.GetAllocator();
    }

    // 고른 것을 sockets로 바꾼다. 없는 번호와 겹친 번호는 뺀다.
    void Select(Array<uint32>&& sockets) noexcept;
    void Clear() noexcept;

    // 문서가 바뀐 뒤의 목록이다. 고른 소켓을 새 목록에서 찾고, 찾지 못한 것은 뺀다.
    void Replace(Array<SocketEntry>&& entries) noexcept;

    // 목록이나 고른 것이 바뀔 때마다 부른다(탭 내용, viewport).
    MulticastDelegate<void()>& OnChanged() noexcept {
        return changed_;
    }

    // Select가 하나 이상을 새로 고를 때마다 부른다(하나만 — 창).
    void SetOnSelected(Delegate<void()>&& selected) noexcept {
        picked_ = Move(selected);
    }

private:
    // 옛 번호 socket이 next에서 가진 번호다(없으면 next의 수).
    uint32 FindMoved(uint32 socket, Span<const SocketEntry> next) const noexcept;

    Array<SocketEntry> entries_;
    Array<uint32> selected_;
    MulticastDelegate<void()> changed_;
    Delegate<void()> picked_;
};

} // namespace rocks::editor
