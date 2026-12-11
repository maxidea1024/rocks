#pragma once

#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks {

// 이동 컴포넌트가 경로 추종에게 알리는 hook을 받는 Component다(UE IPathFollowingAgentInterface,
// Docs/Design/EngineRuntime 39.2절 CR39a). World는 Gameplay를 모르므로 경로 추종
// 컴포넌트(Gameplay PathFollowingComponent)가 이 클래스를 잇고, NavMovementComponent는 이
// 컴포넌트를 handle로 기억했다가 hook을 부른다. 그 자체로는 아무것도 하지 않는다.
//
// 사용 예(파생):
//   void OnUnableToMove(ObjectHandle) noexcept override {
//       AbortMove(...);   // 이동이 멈췄으니 경로 추종도 끝낸다
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API PathFollowingAgentComponent : public Component {
    ROCKS_GENERATED_BODY()

public:
    explicit PathFollowingAgentComponent(Allocator& allocator) noexcept : Component(allocator) {
    }

    // 이동이 경로를 더 따라갈 수 없다(UE OnUnableToMove — StopMovementImmediately가 부른다).
    // instigator는 멈춘 이동 컴포넌트다.
    virtual void OnUnableToMove(ObjectHandle instigator) noexcept {
        (void)instigator;
    }

    // 떨어지기 시작했다(UE OnStartedFalling — 캐릭터 이동이 Falling으로 바뀔 때).
    virtual void OnStartedFalling() noexcept {
    }

    // 착지했다(UE OnLanded — 캐릭터 이동의 착지 처리 끝).
    virtual void OnLanded() noexcept {
    }

    // 지금 off-mesh link 구간을 걷는 중인지다(UE IsFollowingNavLink — 기본 거짓).
    virtual bool IsFollowingNavLink() const noexcept {
        return false;
    }
};

} // namespace rocks
