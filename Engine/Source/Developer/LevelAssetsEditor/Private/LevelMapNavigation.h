#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::level_detail {

// 레벨의 WorldSettings::navigation에서 쿠킹이 보는 값이다(Docs/Design/Navigation 12.8절).
struct LevelMapNavigation {
    explicit LevelMapNavigation(Allocator& allocator) noexcept : agents(allocator) {
    }

    bool enabled = true;
    // 실행 중 바뀜을 따르지 않는 맵이다(표면이 없어도 된다 — 14.5절).
    bool strictlyStatic = false;
    // 맵이 쓰는 agent의 이름 글자다. 비면 프로젝트의 모든 agent다.
    Array<String> agents;
};

} // namespace rocks::level_detail
