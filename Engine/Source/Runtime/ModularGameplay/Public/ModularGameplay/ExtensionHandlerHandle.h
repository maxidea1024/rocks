#pragma once

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class ActorExtensionSubsystem;

namespace detail {
class ActorExtensionState;
} // namespace detail

// 확장 event 처리기 등록 하나다. 이동만 되고, 사라지거나 Reset하면 남은 수신 Actor마다
// ExtensionHandlerRemoved를 받은 뒤 등록이 풀린다. 처리기 안에서 자기 handle을 놓아도 된다.
// ActorExtensionSubsystem보다 오래 살아도 된다 — 그때는 아무것도 하지 않는다.
//
// 스레드: 게임 스레드에서만 놓는다.
class ROCKS_MODULARGAMEPLAY_API ExtensionHandlerHandle {
public:
    ExtensionHandlerHandle() noexcept = default;
    ~ExtensionHandlerHandle();
    ExtensionHandlerHandle(ExtensionHandlerHandle&& other) noexcept;
    ExtensionHandlerHandle& operator=(ExtensionHandlerHandle&& other) noexcept;
    ExtensionHandlerHandle(const ExtensionHandlerHandle&) = delete;
    ExtensionHandlerHandle& operator=(const ExtensionHandlerHandle&) = delete;

    // 등록을 쥐고 있는지다. 관리자가 사라졌으면 거짓이다.
    bool IsValid() const noexcept;

    // 등록을 지금 푼다. 비어 있으면 아무것도 하지 않는다.
    void Reset() noexcept;

private:
    friend class ActorExtensionSubsystem;

    WeakPtr<detail::ActorExtensionState> state_;
    TypeId receiverClass_;
    uint64 serial_ = 0;
};

} // namespace rocks
