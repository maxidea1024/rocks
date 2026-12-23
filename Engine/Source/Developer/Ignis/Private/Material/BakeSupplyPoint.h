#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

// 점 묶음의 칸 하나의 자리다(Docs/Design/Ignis 14.14.3절). 무게중심은 묶음이 갖는다.
namespace rocks::bake_material {

struct BakeSupplyPoint {
    // 메시 삼각형 번호다.
    uint32 triangle = 0;
    // 삼각형의 앞면이 보이면 참이다(인스턴스 행렬식의 부호까지 본 것).
    bool isFront = true;
    // 화면 자리다(texel 단위 — cube 면의 왼쪽 위가 (0, 0)이다).
    Vec2d position;
};

} // namespace rocks::bake_material
