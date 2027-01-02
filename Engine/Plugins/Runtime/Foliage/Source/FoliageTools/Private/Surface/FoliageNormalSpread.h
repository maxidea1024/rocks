#pragma once

#include <Base/Types.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 법선을 섞을 둘레의 자리다(Docs/Design/Foliage 9.5절). 가운데를 1 cm로 반올림한 값이 seed라, 같은
// 자리를 다시 맞춰도 법선이 떨리지 않는다. 물리로 찾든 지형에 묻든 같은 자리를 본다.
//
// 사용 예:
//   FoliageNormalSpread spread(position, radius);
//   for (int32 index = 0; index < count; ++index) { Look(position + spread.Next()); }
class FoliageNormalSpread {
public:
    // center는 월드의 자리, radius는 월드 XY의 반지름(cm)이다.
    FoliageNormalSpread(const Vec3d& center, double radius) noexcept
        : random_(HashCombine(SeedPart(center.x), SeedPart(center.y))), radius_(radius) {
    }

    // 다음 자리의 center에서의 차이다. z는 0이다.
    Vec3d Next() noexcept {
        const double angle = random_.NextDouble01() * math::TwoPi<double>;
        const double distance = math::Sqrt(random_.NextDouble01()) * radius_;
        return Vec3d(distance * math::Cos(angle), distance * math::Sin(angle), 0.0);
    }

private:
    // 이보다 큰 좌표는 반올림하지 않고 자른다(cm).
    static constexpr double SeedLimit = 9.0e15;

    static uint64 SeedPart(double value) noexcept {
        const double rounded = math::Floor(value + 0.5);
        return static_cast<uint64>(static_cast<int64>(math::Clamp(rounded, -SeedLimit, SeedLimit)));
    }

    RandomStream random_;
    double radius_ = 0.0;
};

} // namespace rocks
