#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Navigation/NavCrowdSamplingPattern.h>
#include <World/Navigation/NavCrowdAvoidanceConfig.h>

namespace rocks {

// crowd agent 수 상한이다(Detour proximity grid 자리 maxAgents × 4가 unsigned short 번호 — 0xffff는
// 빈 표지).
inline constexpr int32 NavCrowdMaxAgents = 16383;
// 회피 설정 수 상한이다(Detour DT_CROWD_MAX_OBSTAVOIDANCE_PARAMS).
inline constexpr usize NavCrowdMaxAvoidanceConfigs = 8;
// 사용자 표본 패턴 수 상한이다(번호 0xff는 적응 표본 표지).
inline constexpr usize NavCrowdMaxSamplingPatterns = 255;
// 패턴 하나의 표본 수 상한이다(Detour DT_MAX_CUSTOM_SAMPLES — UE와 같다).
inline constexpr usize NavCrowdMaxPatternSamples = 16;

// crowd 설정이다(Docs/Design/Navigation 7.4절 ND41 — UE UCrowdManager config,
// NavigationSettings::crowd). 기본값은 UE 생성자 값이다. 회피 설정 번호 i(0–7 —
// NavCrowdAvoidanceQuality)의 값은 avoidanceConfigs 칸 i이고, 칸이 없으면 번호의 기본
// (NavCrowdDefaultAvoidanceConfig — 0–3은 UE 품질 기본, 4–7은 NavCrowdAvoidanceConfig 기본)이다
// (AvoidanceConfigAt). 배열은 기본이 비었다(엔진 설정 파일에 두면 Navigation을 링크하지 않는
// 프로그램이 그 섹션을 읽지 못한다). 칸 번호가 곧 설정 번호라 배열 연산($remove 등)은 뒤 칸 번호를
// 옮기고, 뒤 번호만 바꿀 때도 앞 칸을 적는다. 원소의 빠진 멤버는 NavCrowdAvoidanceConfig 기본이다
// (품질 기본이 아니다).
//
// 구조 값(maxAgents·maxAgentRadius·maxAvoidedAgents·maxAvoidedWalls·samplingPatterns)이 바뀌면
// crowd를 다시 만들고, 나머지는 통로를 유지한 채 바로 반영한다(NV7b2).
//
// 사용 예(<Project>/Config/Engine.json5):
//   "Navigation": { "crowd": { "maxAgents": 200, "resolveCollisions": true } }
ROCKS_STRUCT()
struct NavCrowdSettings {
    ROCKS_GENERATED_BODY()

    explicit NavCrowdSettings(Allocator& allocator) noexcept
        : avoidanceConfigs(allocator), samplingPatterns(allocator) {
    }

    // 거짓이면 crowd를 만들지 않는다(NavigationSystem::Crowd()가 null).
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    bool enabled = true;
    // crowd agent 자리 수다(1–NavCrowdMaxAgents).
    ROCKS_PROPERTY(Edit, Category = "Crowd", Help = "Maximum number of agents in the crowd.")
    int32 maxAgents = 50;
    // agent 반경 상한(cm, 유한 양수 — 이웃 격자 칸 크기)이다.
    ROCKS_PROPERTY(Edit, Category = "Crowd", Help = "Largest agent radius in cm.")
    float maxAgentRadius = 100.0f;
    // 회피가 보는 이웃 agent 수다(0 이상 — Detour agent는 이웃을 6개까지 모은다).
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    int32 maxAvoidedAgents = 6;
    // 회피가 보는 벽 선분 수다(0 이상 — 경계는 선분을 8개까지 둔다).
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    int32 maxAvoidedWalls = 8;
    // navmesh 밖·경로 다시 찾기 확인 간격(초, 유한 0 이상 — 0이면 매 Tick)이다.
    ROCKS_PROPERTY(Edit, Category = "Crowd", Help = "Seconds between navmesh checks of an agent.")
    float navmeshCheckInterval = 1.0f;
    // 가시 최적화 간격(초, 유한 0 이상 — 0이면 매 Tick)이다.
    ROCKS_PROPERTY(Edit, Category = "Crowd",
                   Help = "Seconds between path visibility optimizations of an agent.")
    float pathOptimizationInterval = 0.5f;
    // 분리 방향 거름 값이다(유한 — 정규화하지 않은 내적과 비교, −1이어도 앞 이웃은 꺾인다).
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    float separationDirClamp = -1.0f;
    // 모퉁이 띄우기 = agent 반경 × 이 배수(유한 0 이상 — 0이면 띄우지 않는다)다.
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    float pathOffsetRadiusMultiplier = 1.0f;
    // 가시 최적화가 첫 다각형과 같은 area만 지나게 한다.
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    bool singleAreaVisibilityOptimization = true;
    // 시작한 off-mesh 연결을 통로에서 자른다.
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    bool pruneStartedOffmeshConnections = false;
    // 곧은 모퉁이를 일찍 지나간 것으로 본다(밖에서 찾은 경로만).
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    bool earlyReachTestOptimization = false;
    // 대기열 경로가 잘렸거나 막히면 다시 찾는다.
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    bool allowPathReplan = true;
    // crowd가 agent끼리 겹침을 풀어 위치를 돌려준다(INavCrowdAgent::ApplyCrowdPosition).
    ROCKS_PROPERTY(Edit, Category = "Crowd")
    bool resolveCollisions = false;
    // 회피 설정이다(칸 i = 설정 번호 i, 8개 이하 — 없는 번호는 번호의 기본).
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    Array<NavCrowdAvoidanceConfig> avoidanceConfigs;
    // 사용자 표본 패턴이다(255개 이하).
    ROCKS_PROPERTY(Edit, Category = "Avoidance")
    Array<NavCrowdSamplingPattern> samplingPatterns;

    // 값 검사다(NavigationSettings::Validate가 부른다). 오류(InvalidArgument — Warning을 남긴다):
    // maxAgents 1–NavCrowdMaxAgents 밖, maxAgentRadius가 유한 양수가 아님, 두 간격·
    // pathOffsetRadiusMultiplier가 유한 0 이상이 아님, maxAvoidedAgents·maxAvoidedWalls 음수,
    // separationDirClamp 비유한, 회피 설정 8개 초과·IsValidAvoidanceConfig에 맞지 않음, 패턴 255개
    // 초과, 패턴 표본 0개·16개 초과·두 배열 길이 다름·비유한·반경 0–1 밖.
    ROCKS_NAVIGATION_API static Result<void> Validate(const NavCrowdSettings& settings) noexcept;
    // 회피 설정 하나의 검사다(NavCrowd::SetAvoidanceConfig도 쓴다 — 로그 없음). patternCount는
    // 사용자 패턴 수다. 거짓: 가중치·비율 비유한, impactTimeRange가 유한 양수가 아님,
    // sideBiasThreshold가 0.001–1 밖·rightSideBias 음수(UE ClampMin·ClampMax), 없는 패턴 번호,
    // adaptiveDivisions 1–32 밖·adaptiveRings 1–4 밖·adaptiveDepth 0(Detour가 조용히 자르거나
    // 표본이 없다 — 적응 표본을 쓰지 않아도 검사한다).
    ROCKS_NAVIGATION_API static bool IsValidAvoidanceConfig(const NavCrowdAvoidanceConfig& config,
                                                            usize patternCount) noexcept;

    // 회피 설정 번호 index(0–7)의 값이다: avoidanceConfigs 칸이 있으면 그 칸, 없으면
    // NavCrowdDefaultAvoidanceConfig(index). 전제: index < NavCrowdMaxAvoidanceConfigs(아니면
    // Fatal).
    ROCKS_NAVIGATION_API NavCrowdAvoidanceConfig AvoidanceConfigAt(uint32 index) const noexcept;
};

} // namespace rocks
