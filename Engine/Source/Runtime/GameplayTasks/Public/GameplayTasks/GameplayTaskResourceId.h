#pragma once

#include <Base/Types.h>

namespace rocks {

// gameplay task 자원 번호다(UE UGameplayTaskResource 클래스의 자원 id —
// Docs/Design/AiRuntime 7.2절, AID34). 자원을 선언한 모듈이 이름 있는 상수로 둔다. 엔진은 0–7,
// 게임은 8–15를 쓴다. 엔진 표는 Docs/Design/AiRuntime 7.2절이 정본이다(0 AiResourceMovement, 1
// AiResourceLogic — Gameplay).
//
// 사용 예:
//   inline constexpr GameplayTaskResourceId GameResourceWeapon{8};
//   task.AddClaimedResource(GameResourceWeapon);
struct GameplayTaskResourceId {
    // 집합 하나가 담는 자원 수다(UE FGameplayResourceSet::MaxResources — uint16 flags).
    static constexpr uint8 MaxResources = 16;
    // 게임이 쓰는 첫 번호다(그 앞은 엔진 예약).
    static constexpr uint8 FirstGameResource = 8;

    constexpr bool IsValid() const noexcept {
        return value < MaxResources;
    }

    constexpr bool operator==(const GameplayTaskResourceId& other) const noexcept {
        return value == other.value;
    }

    uint8 value = MaxResources;
};

} // namespace rocks
