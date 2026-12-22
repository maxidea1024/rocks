#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 할당 하나에서 Stationary 광원 하나의 그림자를 어떻게 구웠는지다(Docs/Design/Ignis 14.11.9절).
// 값은 단위 파일에 적히므로 바꾸지 않는다.
enum class BakeShadowState : uint8 {
    // 값이 그림자 경계까지의 부호 있는 거리다(0.5가 경계).
    DistanceField = 0,
    // 값이 보이는 비율의 제곱근이다.
    AreaShadow = 1,
    // 그림자를 끈 광원이라 비추는 texel이 모두 1이다.
    Unshadowed = 2,
    // 이 할당에 영향이 없다. 값을 쓰지 않는다.
    Irrelevant = 3,
};

} // namespace rocks::ignis
