#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

#include <Base/Types.h>

namespace sandbox {

// 비행 경로의 조절점(m)이다. 배열의 i번이 (i - 1) × SkyCarrierKnotSeconds 시각의 자리를
// 끌어당긴다.
struct SkyCarrierKnot {
    double x;
    double y;
    double z;
};

inline constexpr double SkyCarrierKnotSeconds = 2.0;
inline constexpr double SkyCarrierCentimeters = 100.0;
inline constexpr double SkyCarrierGravity = 980.0;

// 경로 한 점의 위치(cm)·속도(cm/s)·가속(cm/s²)이다.
struct SkyCarrierSample {
    rocks::Vec3d location;
    rocks::Vec3d velocity;
    rocks::Vec3d acceleration;
};

// 경로의 한 시점 자세다(월드 cm).
struct SkyCarrierPose {
    rocks::Vec3d location;
    rocks::Quatd rotation;
};

// 단위 방향이다. 길이가 0이면 +X다.
inline rocks::Vec3d SkyCarrierDirection(const rocks::Vec3d& value) noexcept {
    const auto direction = value.TryNormalize();
    return direction ? direction.Value() : rocks::Vec3d(1.0, 0.0, 0.0);
}

// forward(단위)를 보고 up 쪽이 위인 회전이다. up은 forward와 나란하지 않아야 한다.
inline rocks::Quatd SkyCarrierFacing(const rocks::Vec3d& forward, const rocks::Vec3d& up) noexcept {
    const rocks::Vec3d side = SkyCarrierDirection(rocks::Cross(up, forward));
    const rocks::Vec3d top = rocks::Cross(forward, side);
    const auto rotation = rocks::Quatd::TryFromRotationMatrix(
        rocks::Mat4d::FromRows(rocks::Vec4d(forward, 0.0), rocks::Vec4d(side, 0.0),
                               rocks::Vec4d(top, 0.0), rocks::Vec4d(0.0, 0.0, 0.0, 1.0)));
    return rotation ? rotation.Value() : rocks::Quatd::Identity();
}

// 기울기를 정할 때 섞는 표본의 수(한쪽)와 step번째 표본의 무게다. 가운데가 무겁고 양 끝에서 0에
// 가까워, 표본이 가속이 바뀌는 자리를 지나도 기울기가 꺾이지 않는다.
inline constexpr rocks::int32 SkyCarrierBankSamples = 12;

inline double SkyCarrierBankWeight(rocks::int32 step) noexcept {
    constexpr double QuarterTurn = 1.5707963267948966;
    const double fall = rocks::math::Cos(QuarterTurn * step / (SkyCarrierBankSamples + 1));
    return fall * fall;
}

// 조절점의 3차 B-spline이다: 위치·속도·가속이 이어진다. 구간 밖의 시각은 끝으로 자른다.
// knotAt(i)는 i번째 조절점(const SkyCarrierKnot&)을 주고, count는 그 수로 4 이상이다. knotSeconds는
// 조절점 사이의 시간이다.
template <typename KnotAt>
SkyCarrierSample SkyCarrierAlongKnots(rocks::usize count, const KnotAt& knotAt, double seconds,
                                      double knotSeconds = SkyCarrierKnotSeconds) noexcept {
    const double scaled =
        rocks::math::Clamp(seconds / knotSeconds, 0.0, static_cast<double>(count - 3));
    const rocks::usize index =
        rocks::math::Min(static_cast<rocks::usize>(scaled), count - rocks::usize{4});
    const double u = scaled - static_cast<double>(index);
    const double v = 1.0 - u;
    const double weight[4] = {v * v * v / 6.0, (3.0 * u * u * u - 6.0 * u * u + 4.0) / 6.0,
                              (3.0 * v * v * v - 6.0 * v * v + 4.0) / 6.0, u * u * u / 6.0};
    const double rate[4] = {-0.5 * v * v, 1.5 * u * u - 2.0 * u, 2.0 * v - 1.5 * v * v,
                            0.5 * u * u};
    const double bend[4] = {v, 3.0 * u - 2.0, 3.0 * v - 2.0, u};
    SkyCarrierSample sample;
    for (rocks::usize i = 0; i < 4; ++i) {
        const SkyCarrierKnot& knot = knotAt(index + i);
        const rocks::Vec3d at = rocks::Vec3d(knot.x, knot.y, knot.z) * SkyCarrierCentimeters;
        sample.location = sample.location + at * weight[i];
        sample.velocity = sample.velocity + at * (rate[i] / knotSeconds);
        sample.acceleration = sample.acceleration + at * (bend[i] / (knotSeconds * knotSeconds));
    }

    return sample;
}

// 배열에 적은 조절점의 곡선이다.
template <rocks::usize Count>
SkyCarrierSample SkyCarrierAlong(const SkyCarrierKnot (&knots)[Count], double seconds,
                                 double knotSeconds = SkyCarrierKnotSeconds) noexcept {
    static_assert(Count >= 4);
    return SkyCarrierAlongKnots(
        Count,
        [&knots](rocks::usize index) noexcept -> const SkyCarrierKnot& { return knots[index]; },
        seconds, knotSeconds);
}

} // namespace sandbox
