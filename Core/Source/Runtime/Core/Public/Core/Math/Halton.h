#pragma once

#include <Base/Types.h>

namespace rocks::math {

// base진법 Halton 수열의 index번째 값이다([0, 1) — UE Halton, Math/Halton.h). index의 자릿수를
// 소수점 뒤에 거꾸로 놓은 수라서, 앞에서부터 몇 개를 쓰든 구간을 고르게 채운다. 평면에는 서로소인
// 밑 둘(보통 2와 3)을 쓴다. 0번째 값은 0이므로 보통 1부터 쓴다. base는 2 이상이어야 한다(아니면 0).
//
// 사용 예(칸에 점을 고르게 뿌린다):
//   for (uint32 index = 1; index <= count; ++index) {
//       const Vec2d point(math::Halton(index, 2), math::Halton(index, 3));
//   }
constexpr double Halton(uint32 index, uint32 base) noexcept {
    if (base < 2) {
        return 0.0;
    }

    const double inverse = 1.0 / static_cast<double>(base);
    double fraction = inverse;
    double result = 0.0;
    while (index > 0) {
        result += static_cast<double>(index % base) * fraction;
        index /= base;
        fraction *= inverse;
    }

    return result;
}

} // namespace rocks::math
