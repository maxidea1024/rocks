#pragma once

#include <Core/Math/Color.h>

namespace rocks::bake_texture {

// 두 texel을 섞는다: a + (b − a) · weight(float). 두 값이 같으면 결과도 정확히 그 값이라 단색
// 영역의 표본이 흔들리지 않는다.
inline LinearColor BlendBakeTexel(const LinearColor& a, const LinearColor& b,
                                  float weight) noexcept {
    return LinearColor(a.r + (b.r - a.r) * weight, a.g + (b.g - a.g) * weight,
                       a.b + (b.b - a.b) * weight, a.a + (b.a - a.a) * weight);
}

} // namespace rocks::bake_texture
