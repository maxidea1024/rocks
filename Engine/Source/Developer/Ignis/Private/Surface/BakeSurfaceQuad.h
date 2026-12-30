#pragma once

#include <Base/Types.h>

namespace rocks::bake_surface {

// (quad, 삼각형) 평가 하나다(Docs/Design/Ignis 14.9.5절 "quad"·14.9.9절 "격자 덮기"). quad 네 칸을
// 그 삼각형으로 평가하고 소유한 칸의 값만 담는다.
struct BakeSurfaceQuad {
    // quad 왼쪽 위 texel이다(짝수).
    uint16 texelX = 0;
    uint16 texelY = 0;
    // 메시 전체(재질 공간은 캔버스) 삼각형 번호다.
    uint32 triangle = 0;
    // 이 평가가 값을 담는 칸의 bit다(칸 = y × 2 + x).
    uint8 lanes = 0;
    // 보수적으로 덮은 texel 하나의 평가다: 표본점이 texel 중심에서 가장 가까운 삼각형 위의 점이고
    // 네 칸을 그 이동만큼 함께 옮긴다(결정 IGD61). lanes는 한 bit다.
    bool conservative = false;

    friend constexpr bool operator==(const BakeSurfaceQuad&,
                                     const BakeSurfaceQuad&) noexcept = default;
};

} // namespace rocks::bake_surface
