#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// shake 원천의 거리 감쇠 모양이다(UE ECameraShakeAttenuation — 37.12.1절). 감쇠 비율에 거듭제곱할
// 지수가 Linear 1, Quadratic 2다.
ROCKS_ENUM()
enum class CameraShakeAttenuation : uint8 {
    Linear,
    Quadratic
};

} // namespace rocks
