#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 한 메시의 모든 천이 같이 쓰는 solver 설정이다(Docs/Design/ClothSimulation 2.5절, UE
// UChaosClothSharedSimConfig — CC/Public/ChaosCloth/ChaosClothConfig.h:545–628). 기본값은 UE와
// 같다.
namespace rocks {

// 메시의 천마다 같은 값이어야 한다(UE PropagateSharedConfigs — 검증 ClothSharedConfig 규칙).
// useLocalSpaceSimulation·useXpbdConstraints는 UE 5.8이 읽지 않는다(늘 지역 공간·PBD — 2.5절,
// FindUnsupportedClothSettings가 기본값이 아니면 알린다).
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothSharedConfig {
    ROCKS_GENERATED_BODY()

    // 60 fps 기준 반복 수다(시간 의존 반복 — 3.3절).
    ROCKS_PROPERTY(Edit, Category = "Simulation") int32 iterationCount = 1;
    ROCKS_PROPERTY(Edit, Category = "Simulation") int32 maxIterationCount = 10;
    // substep 수다.
    ROCKS_PROPERTY(Edit, Category = "Simulation") int32 subdivisionCount = 1;
    ROCKS_PROPERTY(Edit, Category = "Simulation") bool useLocalSpaceSimulation = true;
    ROCKS_PROPERTY(Edit, Category = "Simulation", DisplayName = "Use XPBD Constraints")
    bool useXpbdConstraints = false;

    friend constexpr bool operator==(const ClothSharedConfig&,
                                     const ClothSharedConfig&) noexcept = default;
};

} // namespace rocks
