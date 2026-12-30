#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

// 방향 표본에 쓰는 공용 계산이다(Docs/Design/Ignis 14.10.7·14.10.9절 — UE MonteCarlo.ush). 초월
// 함수는 DeterministicMath만 쓴다.
namespace rocks::ignis {

inline constexpr double BakePi = 3.14159265358979323846;

// 방향 표본 하나와 그 확률 밀도(입체각 기준)다.
struct BakeDirectionSample {
    Vec3 direction;
    float pdf = 0.0f;
};

// 단위 벡터 axisZ를 셋째 축으로 하는 직교 틀에서 local의 world 방향이다(UE TangentToWorld — Duff
// 2017).
constexpr Vec3d BakeTangentToWorld(const Vec3d& local, const Vec3d& axisZ) noexcept {
    const double sign = axisZ.z >= 0.0 ? 1.0 : -1.0;
    const double a = -1.0 / (sign + axisZ.z);
    const double b = axisZ.x * axisZ.y * a;
    const Vec3d axisX(1.0 + sign * a * axisZ.x * axisZ.x, sign * b, -sign * axisZ.x);
    const Vec3d axisY(b, sign + a * axisZ.y * axisZ.y, -axisZ.y);
    return axisX * local.x + axisY * local.y + axisZ * local.z;
}

// 1 − cos(θ)다. sin²(θ)에서 계산하고, 작은 각에서는 급수로 자릿수 손실을 피한다.
inline double BakeOneMinusCos(double sinSquared) noexcept {
    constexpr double SeriesLimit = 0.01;
    return sinSquared < SeriesLimit ? sinSquared * (0.5 + 0.125 * sinSquared)
                                    : 1.0 - math::Sqrt(math::Max(1.0 - sinSquared, 0.0));
}

// 반각의 sin²이 sinSquared인 원뿔의 입체각이다.
inline double BakeConeSolidAngle(double sinSquared) noexcept {
    return 2.0 * BakePi * BakeOneMinusCos(sinSquared);
}

// 원뿔 안의 균일한 방향이다. 축은 +Z다.
ROCKS_IGNISCORE_API Vec3d SampleBakeCone(double u, double v, double sinSquared) noexcept;

// normal 반구의 cosine 분포 방향이다(동심원 매핑 — Shirley·Chiu 1997). pdf = cos / π다.
//
// 인자: u·v는 [0, 1), normal은 단위 벡터다.
ROCKS_IGNISCORE_API BakeDirectionSample SampleBakeCosineHemisphere(float u, float v,
                                                                   const Vec3& normal) noexcept;

// 위(+z)나 아래(−z) 반구의 균일한 방향이다. pdf = 1 / 2π다. z = 0인 방향은 위 반구만 낸다.
//
// 인자: u·v는 [0, 1)이다.
ROCKS_IGNISCORE_API BakeDirectionSample SampleBakeUniformHemisphere(float u, float v,
                                                                    bool isUp) noexcept;

// 색의 밝기다(UE Luminance 계수 — 광원 고르기와 방향성 보정이 같은 값을 쓴다).
constexpr float BakeLuma(const Vec3& color) noexcept {
    return 0.3f * color.x + 0.59f * color.y + 0.11f * color.z;
}

} // namespace rocks::ignis
