#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

namespace rocks {

// agent 기본값이다(UE BaseEngine.ini [/Script/NavigationSystem.RecastNavMesh] — Docs/Design/
// Navigation 2.1절). 거리는 cm, 각도는 도다.
inline constexpr float DefaultNavAgentRadius = 34.0f;
inline constexpr float DefaultNavAgentHeight = 144.0f;
inline constexpr float DefaultNavAgentMaxStepHeight = 35.0f;
inline constexpr float DefaultNavAgentMaxSlope = 44.0f;
// 질의 범위 기본값이다(반 크기 상자 — UE FNavDataConfig::DefaultQueryExtent,
// NavigationTypes.cpp:96).
inline constexpr double DefaultNavQueryExtentHorizontal = 50.0;
inline constexpr double DefaultNavQueryExtentVertical = 250.0;
// 값 범위다(UE meta — 2.1절). 경사 상한 89°는 수직 벽을 걷지 않게 한다.
inline constexpr float MaxNavAgentSize = 100000.0f;
inline constexpr float MaxNavAgentSlope = 89.0f;

// navmesh 하나를 짓는 agent 설정이다(Docs/Design/Navigation 2.1절 — UE FNavAgentProperties·
// FNavDataConfig). navmesh 하나는 agent 설정 하나로 짓는다. 프로젝트 설정의 지원 agent 목록과
// 이름은 NV2에서 더한다.
//
// 사용 예:
//   NavAgentSettings agent;          // UE 기본 agent(반경 34, 높이 144)
//   agent.radius = 50.0f;
//   if (!NavAgentSettings::Validate(agent)) { ... }
ROCKS_STRUCT()
struct NavAgentSettings {
    ROCKS_GENERATED_BODY()

    // agent 반경(cm)이다. 벽에서 이만큼 떨어진 곳까지만 걸을 수 있다(침식). [0, 100000].
    ROCKS_PROPERTY(Edit, Category = "Agent", Min = 0, Max = 100000, Units = "Centimeters")
    float radius = DefaultNavAgentRadius;
    // agent 높이(cm)다. 천장이 이보다 낮은 곳은 막힌다. [0, 100000].
    ROCKS_PROPERTY(Edit, Category = "Agent", Min = 0, Max = 100000, Units = "Centimeters")
    float height = DefaultNavAgentHeight;
    // 오를 수 있는 단 높이(cm)다. 0 이상.
    ROCKS_PROPERTY(Edit, Category = "Agent", Min = 0, Units = "Centimeters")
    float maxStepHeight = DefaultNavAgentMaxStepHeight;
    // 걸을 수 있는 최대 경사(도)다. [0, 89].
    ROCKS_PROPERTY(Edit, Category = "Agent", Min = 0, Max = 89, Units = "Degrees")
    float maxSlope = DefaultNavAgentMaxSlope;
    // 질의가 범위를 받지 않을 때 쓰는 반 크기 상자(cm)다. X·Y 수평, Z 높이. 성분 0 이상.
    ROCKS_PROPERTY(Edit, Category = "Query", Units = "Centimeters")
    Vec3d defaultQueryExtent{DefaultNavQueryExtentHorizontal, DefaultNavQueryExtentHorizontal,
                             DefaultNavQueryExtentVertical};

    // 값이 범위 안이고 유한한지 본다. 실패(InvalidArgument): 범위 밖·비유한 값(조용히 고치지
    // 않는다 — 결정 ND5).
    ROCKS_NAVIGATION_API static Result<void> Validate(const NavAgentSettings& settings) noexcept;

    friend constexpr bool operator==(const NavAgentSettings&,
                                     const NavAgentSettings&) noexcept = default;
};

} // namespace rocks
