#pragma once

#include <Core/Memory/SharedPtr.h>

namespace rocks {

class ActorExtensionSubsystem;

namespace detail {
class ActorInitStates;
struct InitStateWatch;
} // namespace detail

// 초기화 상태 감시 하나다. 이동만 되고, 사라지거나 Reset하면 감시가 풀린다. 처리기 안에서 자기
// handle을 놓아도 된다. ActorExtensionSubsystem보다 오래 살아도 된다.
//
// 스레드: 게임 스레드에서만 놓는다.
class ROCKS_MODULARGAMEPLAY_API InitStateWatchHandle {
public:
    InitStateWatchHandle() noexcept = default;
    ~InitStateWatchHandle();
    InitStateWatchHandle(InitStateWatchHandle&& other) noexcept;
    InitStateWatchHandle& operator=(InitStateWatchHandle&& other) noexcept;
    InitStateWatchHandle(const InitStateWatchHandle&) = delete;
    InitStateWatchHandle& operator=(const InitStateWatchHandle&) = delete;

    // 아직 감시하는지다. 감시하던 Actor나 그 기록이 사라졌거나, 관리자가 사라졌으면 거짓이다.
    bool IsValid() const noexcept;

    // 감시를 지금 푼다. 비어 있으면 아무것도 하지 않는다.
    void Reset() noexcept;

private:
    friend class ActorExtensionSubsystem;

    WeakPtr<detail::ActorInitStates> states_;
    WeakPtr<detail::InitStateWatch> watch_;
};

} // namespace rocks
