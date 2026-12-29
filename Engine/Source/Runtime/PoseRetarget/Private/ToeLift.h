#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

// 바닥 step이 발가락을 굽히는 각이다(Docs/Design/PoseRetarget 4.2절).
namespace rocks::floor_math {

// 끝이 이만큼 아래여도 바닥 위로 본다(cm). 바닥에 꼭 놓인 끝이 반올림으로 조금 내려가면 0에
// 가까운 답이 음수가 되어, 발가락이 반대쪽 답으로 뒤집힌다.
inline constexpr double FloorTolerance = 1.0e-4;
// 발가락이 이보다 짧으면 굽힐 것이 없다(cm).
inline constexpr double MinimumToeLength = 1.0e-3;
// 굽혀서 끝이 올라가는 높이를 발가락의 길이로 나눈 값이다. 옆으로 누운 발에서 축이 서면 이 값이
// 작아지고, 조금 올리려고 발가락이 크게 돈다. NoToeRise까지는 굽히지 않고, FullToeRise부터 다
// 굽힌다. 사이에서는 이어진다.
inline constexpr double NoToeRise = 0.05;
inline constexpr double FullToeRise = 0.2;

// start 둘레에서 axis로 돌릴 때 end의 높이가 0이 되는 가장 작은 양의 각이다(라디안). end가 이미
// 바닥 위에 있거나 위로 돌려서는 닿지 않으면 0이다. 축이 서 있어 높이가 거의 변하지 않으면 줄인다.
//
// end는 축 둘레의 원을 돈다. r = end − start일 때 높이는 로드리게스 공식의 z 성분이다:
//   start.z + r.z cosθ + (axis × r).z sinθ + axis.z (axis · r) (1 − cosθ)
//   = a cosθ + b sinθ + c = |(a, b)| cos(θ − atan2(b, a)) + c
inline double ToeLiftAngle(const Vec3d& start, const Vec3d& end, const Vec3d& axis) noexcept {
    if (end.z >= -FloorTolerance) {
        return 0.0;
    }

    const Vec3d toe = end - start;
    const double fixed = axis.z * Dot(axis, toe);
    const double a = toe.z - fixed;
    const double b = Cross(axis, toe).z;
    const double c = start.z + fixed;
    const double radius = math::Sqrt(a * a + b * b);
    const double length = toe.Length();
    if (length < MinimumToeLength || radius <= length * NoToeRise) {
        return 0.0;
    }

    const double weight = math::Min((radius / length - NoToeRise) / (FullToeRise - NoToeRise), 1.0);

    // 바닥에 닿지 않으면 가장 높이 올라가는 각이다.
    const double phase = math::Atan2(b, a);
    const double spread = math::Acos(math::Clamp(-c / radius, -1.0, 1.0));
    const double first = math::UnwindRadians(phase + spread);
    const double second = math::UnwindRadians(phase - spread);
    if (first < 0.0 || second < 0.0) {
        return math::Max(math::Max(first, second), 0.0) * weight;
    }

    return math::Min(first, second) * weight;
}

} // namespace rocks::floor_math
