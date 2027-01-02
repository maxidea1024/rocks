#pragma once

#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 숲을 퍼뜨리는 난수다. 사인과 코사인과 로그의 끝자리가 플랫폼마다 달라, 원 안의 점을 뽑아 방향과
// 정규 분포를 얻는다. 곱과 합은 문장을 나눠, 한 번에 계산하는 CPU에서도 같은 값이 나오게 한다.

// x² + y²이다.
inline double FoliageSquaredLength(double x, double y) noexcept {
    const double xx = x * x;
    const double yy = y * y;
    return xx + yy;
}

// [least, most)에서 고른 수다. 폭이 0이어도 난수를 똑같이 쓴다.
double FoliageRandomIn(double least, double most, RandomStream& random) noexcept;

// 고른 방향의 단위 벡터다.
Vec2d FoliageRandomDirection(RandomStream& random) noexcept;

// 평균 0, 분산 1인 정규 분포의 수다.
double FoliageRandomNormal(RandomStream& random) noexcept;

} // namespace rocks
