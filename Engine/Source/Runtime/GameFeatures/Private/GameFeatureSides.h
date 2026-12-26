#pragma once

#include <Gameplay/GameplayTypes.h>

namespace rocks::detail {

// onClient·onServer를 고른 항목이 이 모드의 게임에 쓰이는지다. Standalone과 ListenServer는
// 양쪽이다(Docs/Design/ModularGameplay 5.6절).
constexpr bool AppliesToNetMode(bool onClient, bool onServer, NetMode mode) noexcept {
    return (onClient && mode != NetMode::DedicatedServer) || (onServer && mode != NetMode::Client);
}

} // namespace rocks::detail
