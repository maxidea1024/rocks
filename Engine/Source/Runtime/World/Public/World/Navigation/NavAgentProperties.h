#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 질의하는 agent의 크기다(Docs/Design/Navigation 4.6절 NV2a — UE FNavAgentProperties). navigation
// system이 이 값으로 지원 agent의 navmesh 하나를 고른다(UE GetNavDataForProps). 반경·높이 −1은
// 모른다는 뜻이다(UE 기본값 — 고르기가 Warning을 남기고 가장 작은 agent 쪽을 고른다).
//
// 사용 예:
//   NavAgentProperties agent;
//   agent.radius = 42.0f;
//   agent.height = 192.0f;
//   NavPathResult path = world.GetNavigationSystem()->FindPath(query, agent);
ROCKS_STRUCT()
struct NavAgentProperties {
    ROCKS_GENERATED_BODY()

    // 모르는 크기 값이다(UE FNavAgentProperties 기본 −1).
    static constexpr float UnknownSize = -1.0f;

    // agent 반경(cm)이다.
    ROCKS_PROPERTY(Edit, Category = "Navigation", Help = "Agent radius in cm (-1 = unknown).")
    float radius = UnknownSize;
    // agent 높이(cm)다.
    ROCKS_PROPERTY(Edit, Category = "Navigation", Help = "Agent height in cm (-1 = unknown).")
    float height = UnknownSize;
    // 쓸 지원 agent 이름이다(NavigationSettings supportedAgents의 이름 — 비면 크기로 고른다. UE
    // PreferredNavData는 navigation data 클래스다).
    ROCKS_PROPERTY(Edit, Category = "Navigation",
                   Help = "Supported agent name to use; empty picks by size.")
    Name preferredAgent;

    // 반경·높이를 모두 아는지다(UE FNavAgentProperties::IsValid).
    bool IsKnownSize() const noexcept {
        return radius >= 0.0f && height >= 0.0f;
    }
};

} // namespace rocks
