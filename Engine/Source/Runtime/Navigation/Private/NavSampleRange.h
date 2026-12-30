#pragma once

#include <Base/Types.h>
#include <Core/Math/Shapes.h>

namespace rocks {

struct NavHeightfield;

namespace navigation {

// heightfield의 샘플 범위다(양 끝 포함). 칸은 [min, max)이다.
struct NavSampleRange {
    // field에서 월드 상자가 덮는 범위를 한 샘플 여유로 구한다(UE ExportChaosHeightFieldSlice). 칸이
    // 하나도 닿지 않으면 거짓이다. transform을 되돌릴 수 없으면 모든 샘플이다.
    bool Find(const NavHeightfield& field, const Box<double>& worldBox) noexcept;

    uint32 minX = 0;
    uint32 minY = 0;
    uint32 maxX = 0;
    uint32 maxY = 0;
};

} // namespace navigation

} // namespace rocks
