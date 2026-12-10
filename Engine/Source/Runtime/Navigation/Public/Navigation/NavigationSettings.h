#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Navigation/NavAgentConfig.h>
#include <World/Navigation/NavAgentProperties.h>

namespace rocks {

// 내비게이션 설정이다(설정 branch Engine, 섹션 Navigation — UE UNavigationSystemV1 config,
// Docs/Design/Navigation 4.6절 NV2e). supportedAgents가 비면 기본 agent 하나(이름 없음, 기본
// NavAgentSettings·NavMeshGenerationSettings)로 짓는다(UE와 같다).
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "Navigation"))
struct NavigationSettings {
    ROCKS_GENERATED_BODY()

    explicit NavigationSettings(Allocator& allocator) noexcept : supportedAgents(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Agents", ElementTitle = "name")
    Array<NavAgentConfig> supportedAgents;
    // 참이면 agent를 고를 때 높이를 보지 않는다(UE bSkipAgentHeightCheckWhenPickingNavData).
    ROCKS_PROPERTY(Edit, Category = "Agents")
    bool skipAgentHeightCheckWhenPickingNavData = false;

    // 설정 문맥이 층을 게시할 때 부른다(Validate 훅 — 어긴 층은 얹을 때 거부한다).
    // 오류(InvalidArgument — Warning을 남긴다): agent가 둘 이상인데 이름이 빔, 이름 겹침,
    // agent·생성 설정 칸 검사 실패(NavAgentSettings·NavMeshGenerationSettings::Validate).
    ROCKS_NAVIGATION_API static Result<void> Validate(const NavigationSettings& settings) noexcept;
};

// agent 설정 가운데 properties에 맞는 것의 번호를 고른다(UE GetNavDataForProps —
// NavigationSystem.cpp:2341–2420). available[i]는 agent i의 navmesh가 있는지다(UE는 등록된
// navigation data만 본다 — 크기가 agents와 같아야 한다).
// - agent가 하나 이하면 0(UE MainNavData — 지어진 수가 아니라 설정 수).
// - preferredAgent 이름이 맞으면 그것(navmesh가 없으면 0). 모르는 이름이면 Warning 뒤 크기로
// 고른다.
// - 반경·높이를 모르면(−1) Warning이고 같은 식으로 고른다(초과분이 크게 나와 가장 작은 agent).
// - 크기 맞춤은 UE 비교식 그대로다(반경·높이 초과분이 0 → 양수 가장 작음 → 음수 가장 큼, 반경
//   먼저). skipHeightCheck면 높이 초과분은 0이다.
// - 맞는 것이 없으면 0이다.
ROCKS_NAVIGATION_API usize SelectNavAgent(Span<const NavAgentConfig> agents,
                                          Span<const bool> available,
                                          const NavAgentProperties& properties,
                                          bool skipHeightCheck) noexcept;

} // namespace rocks
