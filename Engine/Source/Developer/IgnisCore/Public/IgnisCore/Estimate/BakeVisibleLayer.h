#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 화면에 보이는 반투명 층 하나의 합성 값이다(Docs/Design/Ignis 14.12.5절 블렌드 테이블 — 화면의
// TranslucentPass.rsf와 같은 식). 매질이 (산란 S, 투과 V)이면 층은 coverage × S + V × emission을
// 더하고 뒤의 빛에 background를 곱한다.
struct BakeVisibleLayer {
    float coverage = 0.0f;
    // 블렌드 모드의 몫(opacity 또는 1)을 이미 곱한 발광이다.
    Vec3 emission;
    Vec3 background{1.0f, 1.0f, 1.0f};
};

} // namespace rocks::ignis
