#pragma once

#include <Core/Math/Shapes.h>

namespace rocks {

// Actor가 아니지만 자리가 있어 셀에 나눠 실을 자료 하나다(Docs/Design/WorldStreaming 3.11절 —
// navigation tile 묶음 등). 셀 나누기는 내용을 모르고 자리만 정한다.
struct StreamingRegion {
    // 셀을 고르는 상자(cm, 레벨 좌표)다.
    Box<double> placement;
    // 자료가 실제로 덮는 상자(cm)다. 스트리밍 소스가 여기에 닿으면 셀이 켜진다.
    Box<double> content;
};

} // namespace rocks
