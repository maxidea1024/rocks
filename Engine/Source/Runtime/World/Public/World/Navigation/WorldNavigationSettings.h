#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 한 맵의 내비게이션 설정이다(Docs/Design/Navigation 12장 — UE UNavigationSystemConfig).
// WorldSettings::navigation이 담고, Navigation 모듈의 NavigationWorldSubsystem이 읽는다. 가능한
// agent는 프로젝트 설정(NavigationSettings::supportedAgents)이 정하고, 맵은 그 안에서 고르기만
// 한다.
//
// 게임 World에는 플레이를 시작하기 전의 값이 들어간다. 편집 World는 값이 바뀌면 잠시 뒤 navmesh를
// 다시 짓는다. 이름은 World registry pool의 Name이다.
//
// 사용 예(작은 agent만 쓰는 맵):
//   auto small = world.Objects().Names()->TryIntern("Small");
//   auto pushed = settings.navigation.supportedAgents.TryPushBack(small.Value());
ROCKS_STRUCT()
struct WorldNavigationSettings {
    ROCKS_GENERATED_BODY()

    explicit WorldNavigationSettings(Allocator& allocator) noexcept : supportedAgents(allocator) {
    }

    // 끄면 이 맵은 navmesh를 짓지도 붙이지도 않는다(NavigationSystem::HasNavigation이 거짓).
    ROCKS_PROPERTY(Edit, Category = "Navigation", DisplayName = "Enable Navigation",
                   Help = "Builds or loads a navmesh for this map.")
    bool enabled = true;
    // 이 맵이 쓰는 agent 이름이다(UE SupportedAgentsMask). 비면 프로젝트의 모든 agent다. 빈 이름은
    // 무시한다. 프로젝트에 없는 이름은 Warning 뒤 무시하고, 맞는 이름이 하나도 없으면 이 맵은
    // navigation이 없다.
    ROCKS_PROPERTY(Edit, Category = "Navigation", DisplayName = "Supported Agents",
                   EnableIf = "enabled",
                   Help = "Names of the project navigation agents this map uses. Empty uses all "
                          "of them.")
    Array<Name> supportedAgents;
    // 크기도 이름도 모르는 질의와 crowd가 쓰는 agent다(UE DefaultAgentName). 비면 질의는 크기
    // 비교로 고르고 crowd는 켜진 첫 agent를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Navigation", DisplayName = "Default Agent",
                   EnableIf = "enabled",
                   Help = "Agent used by queries that give neither a size nor an agent name, and "
                          "by crowds.")
    Name defaultAgent;
    // 켜면 게임 중 물체가 바뀌어도 navmesh를 다시 짓지 않는다(UE bStrictlyStatic). 편집 중에는
    // 그대로 따라간다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Navigation", DisplayName = "Strictly Static",
                   EnableIf = "enabled",
                   Help = "Keeps the navmesh unchanged while the game runs, whatever the project "
                          "runtime generation is.")
    bool strictlyStatic = false;
    // 끄면 네트워크 클라이언트의 World는 navigation이 없다(UE bCreateOnClient). 켜도 프로젝트 설정
    // NavigationSettings::allowClientSideNavigation이 켜져 있어야 만든다.
    ROCKS_PROPERTY(Edit, Advanced, Category = "Navigation", DisplayName = "Create On Client",
                   EnableIf = "enabled",
                   Help = "Lets network clients have navigation in this map when the project "
                          "allows client side navigation.")
    bool createOnClient = true;
};

} // namespace rocks
