#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

namespace rocks::rig_test {

// 회전과 변환의 무작위 값이다.
struct SpatialRandom {
    explicit SpatialRandom(uint32 seed) noexcept : stream(seed) {
    }

    double Between(double low, double high) noexcept {
        return low + (high - low) * stream.NextDouble01();
    }

    uint32 Index(uint32 count) noexcept {
        return static_cast<uint32>(stream.NextInt32InRange(0, static_cast<int32>(count) - 1));
    }

    Vec3d Vector(double size = 10.0) noexcept {
        return Vec3d(Between(-size, size), Between(-size, size), Between(-size, size));
    }

    Quatd Rotation() noexcept {
        for (;;) {
            const Quatd value(Between(-1.0, 1.0), Between(-1.0, 1.0), Between(-1.0, 1.0),
                              Between(-1.0, 1.0));
            const auto unit = value.TryNormalize();
            if (value.Length() > 0.1 && unit) {
                return unit.Value();
            }
        }
    }

    // 크기는 0.25와 4 사이이고 음수도 있다.
    double Scale() noexcept {
        return Between(0.25, 4.0) * (Index(4) == 0 ? -1.0 : 1.0);
    }

    // 크기의 부호까지 세 축이 같아 기운 것이 생기지 않는다.
    Transform3d Uniform() noexcept {
        const double scale = Between(0.25, 4.0);
        return Transform3d(Rotation(), Vector(), Vec3d(scale, scale, scale));
    }

    Transform3d Any() noexcept {
        return Transform3d(Rotation(), Vector(), Vec3d(Scale(), Scale(), Scale()));
    }

    RandomStream stream;
};

// 성분의 차이 가운데 가장 큰 것이다.
inline double GapOf(const Vec3d& a, const Vec3d& b) noexcept {
    return (a - b).GetAbs().MaxComponent();
}

// 부호만 다른 사원수는 같은 회전이다.
inline double GapOf(const Quatd& a, const Quatd& b) noexcept {
    const double sign = Dot(a, b) < 0.0 ? -1.0 : 1.0;
    return math::Max(math::Max(math::Abs(a.x - b.x * sign), math::Abs(a.y - b.y * sign)),
                     math::Max(math::Abs(a.z - b.z * sign), math::Abs(a.w - b.w * sign)));
}

inline double GapOf(const Transform3d& a, const Transform3d& b) noexcept {
    return math::Max(GapOf(a.translation, b.translation),
                     math::Max(GapOf(a.scale, b.scale), GapOf(a.rotation, b.rotation)));
}

} // namespace rocks::rig_test
