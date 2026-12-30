#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 목표에서 멀어질 때 영향이 줄어드는 모양이다. x는 거리를 Radius로 나눈 것이다(Docs/Design/
// ControlRig 14.4절). 저장하는 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigRbfKernel : uint8 {
    // exp(-x²)이다. 목표에서 둥글게 줄어든다.
    Gaussian = 0,
    // exp(-2x)이다. 목표에서 뾰족하고, 목표가 촘촘해도 풀린다.
    Exponential = 1,
    // 1 - x다. 아래 셋은 Radius 밖에서 0이다.
    Linear = 2,
    // 1 - x³이다.
    Cubic = 3,
    // 1 - x⁵이다.
    Quintic = 4
};

} // namespace rocks
