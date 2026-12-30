#pragma once

#include <Base/Types.h>

// profile atlas(toon, specular)의 폭 규칙이다. 폭은 64·128·256이다. 곡선 표본 자리(513개)가 어느
// 폭의 texel 가운데와도 겹친다.
namespace rocks::render {

inline constexpr uint32 MinProfileAtlasResolution = 64;
inline constexpr uint32 MaxProfileAtlasResolution = 256;

// 쓸 수 있는 폭으로 올린다. 범위 밖은 가까운 끝이다.
constexpr uint32 ResolveProfileAtlasResolution(uint32 requested) noexcept {
    uint32 resolution = MinProfileAtlasResolution;
    while (resolution < requested && resolution < MaxProfileAtlasResolution) {
        resolution *= 2;
    }

    return resolution;
}

} // namespace rocks::render
