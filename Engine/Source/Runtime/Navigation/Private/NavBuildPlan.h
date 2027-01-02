#pragma once

#include <Core/Containers/Array.h>
#include <Navigation/NavigationAllocator.h>

#include <Recast.h>

namespace rocks::navigation {

// 넓힌 경계 상자 하나의 float 수다(min x·y·z, max x·y·z).
inline constexpr usize NavFilterBoxFloats = 6;

// tile 빌드 공통 값(빌드 문맥 — Docs/Design/Navigation 4.10절 NV4a2)이다. 처음 빌드가 만들고
// navmesh가 쥐어 tile 다시 짓기가 같은 값을 쓴다. filterBounds는 빌드 경계마다 agent 반경만큼 넓힌
// Recast 상자(min x·y·z, max x·y·z — NavFilterBoxFloats개씩)다(경계 밖 span 거르기 — UE
// ApplyVoxelFilter).
struct NavBuildPlan {
    NavBuildPlan() noexcept : filterBounds(NavigationAllocator()) {
    }

    rcConfig config{};
    float tileWidth = 0.0f;
    float minHeight = 0.0f;
    float maxHeight = 0.0f;
    Array<float> filterBounds;
    // 형상에서 지을 때 tile 표면도 만들어 쥔다(14.4절 ND117).
    bool keepSurfaces = false;
};

} // namespace rocks::navigation
