#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// atlas 하나의 크기와 담은 층이다. 폭은 높이의 두 배이고 둘 다 2의 거듭제곱이다. 계수 텍스처는
// 위아래 절반에 계수 둘을 담으므로 높이가 이 두 배다.
struct LightmapAtlasSize {
    uint32 width = 0;
    uint32 height = 0;
    // 담은 할당들의 Baked…Layer bit를 합친 것이다.
    uint32 layers = 0;
    uint32 level = 0;
    // 담은 할당들의 묶음이다(LightmapAtlasRequest::group).
    uint32 group = 0;
};

} // namespace rocks::ignis
