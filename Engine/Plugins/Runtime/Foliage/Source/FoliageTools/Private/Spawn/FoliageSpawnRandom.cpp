// 숲을 퍼뜨리는 난수(Docs/Design/Foliage 13.3절).
#include "FoliageSpawnRandom.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks {

namespace {

// 원 안의 점이 이보다 가운데에 가까우면 다시 뽑는다.
constexpr double FoliageSmallestSquare = 1.0e-12;

// 반지름 1인 원 안의 고른 점과 그 길이의 제곱이다.
Vec2d FoliageRandomInDisk(RandomStream& random, double& square) noexcept {
    for (;;) {
        const double x = random.NextDouble01() * 2.0 - 1.0;
        const double y = random.NextDouble01() * 2.0 - 1.0;
        square = FoliageSquaredLength(x, y);
        if (square < 1.0 && square > FoliageSmallestSquare) {
            return Vec2d(x, y);
        }
    }
}

} // namespace

double FoliageRandomIn(double least, double most, RandomStream& random) noexcept {
    const double inside = (most - least) * random.NextDouble01();
    return least + inside;
}

Vec2d FoliageRandomDirection(RandomStream& random) noexcept {
    double square = 0.0;
    const Vec2d point = FoliageRandomInDisk(random, square);
    const double length = math::Sqrt(square);
    return Vec2d(point.x / length, point.y / length);
}

double FoliageRandomNormal(RandomStream& random) noexcept {
    double square = 0.0;
    const Vec2d point = FoliageRandomInDisk(random, square);
    return point.x * math::Sqrt(-2.0 * deterministic::Log(square) / square);
}

} // namespace rocks
