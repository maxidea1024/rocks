#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class ActorExtensionSubsystem;

namespace detail {
class ActorExtensionState;
} // namespace detail

// 컴포넌트 요청 하나다(UE FComponentRequestHandle). 이동만 되고, 사라지거나 Reset하면 요청을 하나
// 놓는다. 같은 (수신 클래스, 컴포넌트 클래스)의 마지막 요청을 놓으면 그 요청이 만든 컴포넌트를
// 파괴한다(파괴는 프레임 끝이다). ActorExtensionSubsystem보다 오래 살아도 된다 — 그때는 아무것도
// 하지 않는다.
//
// 사용 예:
//   ComponentRequestHandle inventory_;
//   ...
//   inventory_.Reset(); // 모든 HeroPawn에서 뗀다
//
// 스레드: 게임 스레드에서만 놓는다.
class ROCKS_MODULARGAMEPLAY_API ComponentRequestHandle {
public:
    ComponentRequestHandle() noexcept = default;
    ~ComponentRequestHandle();
    ComponentRequestHandle(ComponentRequestHandle&& other) noexcept;
    ComponentRequestHandle& operator=(ComponentRequestHandle&& other) noexcept;
    ComponentRequestHandle(const ComponentRequestHandle&) = delete;
    ComponentRequestHandle& operator=(const ComponentRequestHandle&) = delete;

    // 요청을 쥐고 있는지다. 관리자가 사라졌으면 거짓이다.
    bool IsValid() const noexcept;

    // 요청을 지금 놓는다. 비어 있으면 아무것도 하지 않는다.
    void Reset() noexcept;

private:
    friend class ActorExtensionSubsystem;

    WeakPtr<detail::ActorExtensionState> state_;
    TypeId receiverClass_;
    TypeId componentClass_;
};

} // namespace rocks
