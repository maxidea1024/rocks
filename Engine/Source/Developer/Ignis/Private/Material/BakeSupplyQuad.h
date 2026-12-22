#pragma once

#include <Base/Types.h>

// 격자 묶음의 (quad, 삼각형) 평가 하나의 자리다(Docs/Design/Ignis 14.9.3절 "지금 자리").
namespace rocks::bake_material {

struct BakeSupplyQuad {
    // quad 왼쪽 위 texel이다(짝수 좌표).
    uint32 texelX = 0;
    uint32 texelY = 0;
    // 네 칸이 평가하는 삼각형이다(재질 공간은 캔버스 삼각형 0·1, 인스턴스 공간은 메시 삼각형 번호).
    uint32 triangle = 0;
};

} // namespace rocks::bake_material
