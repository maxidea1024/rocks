#pragma once

#include <Core/Math/MathUtility.h>

namespace rocks::ignis {

// 폭이 p인 광원의 그림자 값을 더 넓은 폭 P로 읽어도 같은 결과가 나오게 경계(0.5)에서의 기울기를
// gain = P / p(1 이상)배로 키운다(Docs/Design/Ignis 14.15.7절). gain이 1이면 값이 그대로다.
inline float SteepenBakeShadow(float value, float gain) noexcept {
    constexpr float Border = 0.5f;
    return gain == 1.0f ? value : math::Clamp((value - Border) * gain + Border, 0.0f, 1.0f);
}

} // namespace rocks::ignis
