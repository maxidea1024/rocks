#pragma once

#include <Base/Types.h>

namespace sandbox {

// 편집 표시 장면에서 색을 견줄 픽셀 하나다. 픽셀 가운데의 광선이 지형과 만나는 자리를 정점 좌표로
// 갖는다.
struct TerrainDisplayProbe {
    rocks::int32 pixelX = 0;
    rocks::int32 pixelY = 0;
    // 지형 정점 단위의 좌표다(지형 전체).
    double vertexX = 0.0;
    double vertexY = 0.0;
    // 지난 component의 번호다(TerrainDisplayFacts::components).
    rocks::usize component = 0;
};

} // namespace sandbox
