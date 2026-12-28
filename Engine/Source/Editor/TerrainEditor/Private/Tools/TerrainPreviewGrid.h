#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 미리보기에 그리는 사각형과 그 안의 격자다(quad 좌표). 격자는 min에서 시작하고, 사각형의 크기가
// component 크기의 배수가 아니면 마지막 칸이 작다.
struct TerrainPreviewGrid {
    Vec2d min;
    Vec2d max;
    // section 한 변의 quad 수다.
    int32 sectionQuads = 0;
    // component 한 변의 section 수다.
    int32 sections = 0;
    // region 한 변의 component 수다. 0이면 region의 선이 따로 없다.
    int32 regionComponents = 0;
};

} // namespace rocks
