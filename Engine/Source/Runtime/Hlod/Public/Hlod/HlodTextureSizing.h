#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 구운 텍스처의 크기를 정하는 방법이다(UE ETextureSizingType — Docs/Design/Hlod 4.5절).
ROCKS_ENUM()
enum class HlodTextureSizing : uint8 {
    // 층이 보이기 시작하는 거리에서 화소 하나에 texel이 texelsPerPixel개다.
    ByDistance = 0,
    // fixedSize다.
    Fixed = 1,
    // 표면 1 m에 texel이 texelsPerMeter개다.
    TexelDensity = 2
};

} // namespace rocks
