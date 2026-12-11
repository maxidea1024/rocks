#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 적응 표본을 쓴다는 customPatternIndex 값이다(Detour DT_ADAPTIVE_SAMPLING_PATTERN).
inline constexpr uint8 NavCrowdAdaptiveSampling = 0xff;
// 적응 표본 한 고리의 방향 수 상한이다(Detour DT_MAX_PATTERN_DIVS — 넘으면 Detour가 조용히 자른다).
inline constexpr uint8 NavCrowdMaxAdaptiveDivisions = 32;
// 적응 표본 고리 수 상한이다(Detour DT_MAX_PATTERN_RINGS — 넘으면 Detour가 조용히 자른다).
inline constexpr uint8 NavCrowdMaxAdaptiveRings = 4;
// sideBiasThreshold 범위다(UE FCrowdAvoidanceConfig ClampMin·ClampMax).
inline constexpr float NavCrowdMinSideBiasThreshold = 0.001f;
inline constexpr float NavCrowdMaxSideBiasThreshold = 1.0f;

// crowd 회피 설정 하나다(Docs/Design/Navigation 7.3절 — UE FCrowdAvoidanceConfig, Detour
// dtObstacleAvoidanceParams). 설정 번호는 NavCrowdAvoidanceQuality 값이다. 기본값은 UE 칸 기본
// (Detour 기본)이고, 설정하지 않은 번호의 값은 NavCrowdDefaultAvoidanceConfig다(0–3은 품질마다
// NavCrowdAvoidanceLow…High). 값 범위는 NavCrowdSettings::IsValidAvoidanceConfig가 검사한다.
//
// 사용 예:
//   NavCrowdAvoidanceConfig config = NavCrowdAvoidanceGood;
//   config.sideBiasWeight = 1.0f;
//   (void)crowd->SetAvoidanceConfig(static_cast<uint32>(NavCrowdAvoidanceQuality::Good), config);
ROCKS_STRUCT()
struct NavCrowdAvoidanceConfig {
    ROCKS_GENERATED_BODY()

    // 표본 중심을 현재 속도 쪽으로 옮기는 비율이다(0이면 원하는 속도가 중심).
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    float velocityBias = 0.4f;
    // 원하는 속도와의 차이 가중치다.
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    float desiredVelocityWeight = 2.0f;
    // 현재 속도와의 차이 가중치다.
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    float currentVelocityWeight = 0.75f;
    // 같은 쪽으로 비키는 가중치다.
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    float sideBiasWeight = 0.75f;
    // 부딪힐 때까지 시간 가중치다.
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    float impactTimeWeight = 2.5f;
    // 부딪힘을 보는 시간 범위(초, 양수)다.
    ROCKS_PROPERTY(Edit, Category = "Avoidance", Help = "Seconds ahead to look for impacts.")
    float impactTimeRange = 2.5f;
    // 비키는 쪽을 정하는 넓이 임계값이다(0.001–1, UE 기본 0.01).
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    float sideBiasThreshold = 0.01f;
    // 오른쪽으로 지나가는 표본의 벌점 가중치다(0 이상 — 0이면 끔).
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    float rightSideBias = 0.0f;
    // 사용자 표본 패턴 번호다(NavCrowdSettings::samplingPatterns — NavCrowdAdaptiveSampling이면
    // 적응 표본).
    ROCKS_PROPERTY(Edit, Category = "Avoidance",
                   Help = "Sampling pattern index; 255 uses adaptive sampling.")
    uint8 customPatternIndex = NavCrowdAdaptiveSampling;
    // 적응 표본 한 고리의 방향 수다(1–NavCrowdMaxAdaptiveDivisions).
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    uint8 adaptiveDivisions = 7;
    // 적응 표본 고리 수다(1–NavCrowdMaxAdaptiveRings).
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    uint8 adaptiveRings = 2;
    // 적응 표본을 좁혀 가는 깊이다(1 이상 — 0이면 표본이 없다).
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    uint8 adaptiveDepth = 5;
};

// UE 품질별 기본 회피 설정이다(UE UCrowdManager 생성자 — 표본 11·22·45·66개).
inline constexpr NavCrowdAvoidanceConfig MakeNavCrowdAvoidance(uint8 divisions, uint8 rings,
                                                               uint8 depth) noexcept {
    NavCrowdAvoidanceConfig config;
    config.velocityBias = 0.5f;
    config.adaptiveDivisions = divisions;
    config.adaptiveRings = rings;
    config.adaptiveDepth = depth;
    return config;
}

inline constexpr NavCrowdAvoidanceConfig NavCrowdAvoidanceLow = MakeNavCrowdAvoidance(5, 2, 1);
inline constexpr NavCrowdAvoidanceConfig NavCrowdAvoidanceMedium = MakeNavCrowdAvoidance(5, 2, 2);
inline constexpr NavCrowdAvoidanceConfig NavCrowdAvoidanceGood = MakeNavCrowdAvoidance(7, 2, 3);
inline constexpr NavCrowdAvoidanceConfig NavCrowdAvoidanceHigh = MakeNavCrowdAvoidance(7, 3, 3);

// 설정하지 않은 회피 설정 번호의 값이다(UE UCrowdManager 생성자가 채우는 0–3은 품질 기본, 나머지는
// 칸 기본 — UE는 설정 배열 밖 번호를 dtCrowd 기본으로 둔다).
inline constexpr NavCrowdAvoidanceConfig NavCrowdDefaultAvoidanceConfig(uint32 index) noexcept {
    switch (index) {
    case 0:
        return NavCrowdAvoidanceLow;
    case 1:
        return NavCrowdAvoidanceMedium;
    case 2:
        return NavCrowdAvoidanceGood;
    case 3:
        return NavCrowdAvoidanceHigh;
    default:
        return NavCrowdAvoidanceConfig{};
    }
}

} // namespace rocks
