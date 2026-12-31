#pragma once

#include <World/WorldTypes.h>

namespace rocks::navigation {

// 편집 중 되풀이되는 바뀜(경계 끌기, 맵 설정 고치기) 뒤 전체 다시 짓기를 미루는 시간(초)이다.
// 마지막 바뀜부터 센다(Docs/Design/Navigation 4.10절 NV4a3b, 12.5절).
inline constexpr double NavBoundsRebuildDelay = 0.5;

// BeginPlay에서 navmesh를 짓는 World 종류다. 편집 World는 Rebuild를 부를 때 짓고 바뀜을 따라간다.
constexpr bool BuildsOnBeginPlay(WorldKind kind) noexcept {
    return kind == WorldKind::Game || kind == WorldKind::Tryout;
}

} // namespace rocks::navigation
