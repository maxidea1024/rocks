#pragma once

#include <IgnisCore/Lightmap/LightmapTexelMark.h>
#include <StaticLighting/LightBakeKey.h>

namespace rocks::ignis {

// 구웠지만 atlas에 자리가 없는 할당의 texel 수다. 빛이 하나도 없거나 표본이 모두 무효인 물체다.
struct LightmapTexelMarkObject {
    LightBakeKey key;
    uint32 lod = 0;
    uint32 emptyTexels = 0;
    uint32 validTexels = 0;
    uint32 invalidTexels = 0;

    // 물체 전체를 칠할 상태다. 가장 많은 것이고, 같으면 문제를 알리는 쪽(무효, 유효, 빈 texel
    // 순서)이다.
    constexpr LightmapTexelMark Mark() const noexcept {
        if (invalidTexels >= validTexels && invalidTexels >= emptyTexels) {
            return LightmapTexelMark::Invalid;
        }

        return validTexels >= emptyTexels ? LightmapTexelMark::Valid : LightmapTexelMark::Empty;
    }
};

} // namespace rocks::ignis
