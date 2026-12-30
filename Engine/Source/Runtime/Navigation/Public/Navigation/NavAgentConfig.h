#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavMeshGenerationSettings.h>

namespace rocks {

// 지원 agent 하나다(UE FNavDataConfig — NavigationSettings supportedAgents의 원소, Docs/Design/
// Navigation 4.6절 NV2e). agent마다 navmesh를 하나 짓는다. 이름은 NavAgentProperties
// preferredAgent가 고를 때 쓴다(비지 않고 겹치지 않아야 한다 — NavigationSettings::Validate).
//
// 사용 예:
//   NavAgentConfig large;
//   large.name = names.TryIntern("Large").Value();
//   large.agent.radius = 90.0f;
ROCKS_STRUCT()
struct NavAgentConfig {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Agent", Help = "Agent name used by preferredAgent.")
    Name name;
    ROCKS_PROPERTY(Edit, Category = "Agent")
    NavAgentSettings agent;
    ROCKS_PROPERTY(Edit, Category = "Generation")
    NavMeshGenerationSettings generation;
};

} // namespace rocks
