#pragma once

#include <Base/Types.h>
#include <Core/Math/Shapes.h>

namespace rocks {

// 인스턴스 표면의 칸 하나다(Docs/Design/Navigation 13.2절). 가까운 인스턴스를 묶어 tile에 나누기와
// 다시 지을 영역을 칸 수만큼만 본다.
struct NavInstanceCell {
    // NavInstancedSurface::cellInstances에서 이 칸 번호들의 자리다.
    uint32 first = 0;
    uint32 count = 0;
    // 이 칸 인스턴스의 월드 상자 합이다.
    Box<double> bounds;
};

} // namespace rocks
