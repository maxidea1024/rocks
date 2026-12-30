#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

// 한 메시의 모든 천이 같이 쓰는 solver 설정이다(Docs/Design/ClothSimulation 2.5절, UE
// UChaosClothSharedSimConfig — CC/Public/ChaosCloth/ChaosClothConfig.h:545–628). 기본값은 UE와
// 같다.
namespace rocks {

// 메시의 천마다 같은 값이어야 한다(UE PropagateSharedConfigs — 검증 ClothSharedConfig 규칙).
// useLocalSpaceSimulation·useXpbdConstraints는 UE 5.8이 읽지 않는다(늘 지역 공간·PBD — 2.5절,
// FindUnsupportedClothSettings가 기본값이 아니면 알린다). 그 둘은 UE처럼 편집 칸이 아니다(15.2절).
// 편집 범위는 UE UPROPERTY meta와 같다(15.2절 CX9a). 한 천의 값을 편집하면 SkeletalMesh 편집
// hook이 같은 메시의 모든 천에 퍼뜨린다(15.3절 CX9b).
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct ClothSharedConfig {
    ROCKS_GENERATED_BODY()

    // 60 fps 기준 반복 수다(시간 의존 반복 — 3.3절).
    ROCKS_PROPERTY(Edit, Category = "Simulation", Min = 1, Max = 100, SliderMin = 1, SliderMax = 10)
    int32 iterationCount = 1;
    ROCKS_PROPERTY(Edit, Category = "Simulation", Min = 1, Max = 100, SliderMin = 1, SliderMax = 10)
    int32 maxIterationCount = 10;
    // substep 수다.
    ROCKS_PROPERTY(Edit, Category = "Simulation", Min = 1, Max = 100, SliderMin = 1, SliderMax = 10)
    int32 subdivisionCount = 1;
    // 편집 칸이 아니다(UE UPROPERTY() — ChaosClothConfig.h:621–627).
    ROCKS_PROPERTY() bool useLocalSpaceSimulation = true;
    ROCKS_PROPERTY() bool useXpbdConstraints = false;

    friend constexpr bool operator==(const ClothSharedConfig&,
                                     const ClothSharedConfig&) noexcept = default;
};

} // namespace rocks
