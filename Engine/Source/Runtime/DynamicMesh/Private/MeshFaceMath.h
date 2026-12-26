#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks::detail {

// 여러 삼각형의 방향을 섞는 합이다. 서로 지워지면 무게가 가장 큰 것을 대신 준다.
struct DirectionSum {
    // 섞은 길이가 섞기 전 길이의 이 비율보다 짧으면 방향이 없는 것으로 본다.
    static constexpr double MinRatio = 1.0e-6;

    Vec3d sum;
    Vec3d heaviest;
    double heaviestWeight = 0.0;
    double total = 0.0;

    // direction은 길이가 1이다. 무게가 0이면 더하지 않은 것과 같다.
    void Add(const Vec3d& direction, double weight) noexcept {
        sum += direction * weight;
        total += weight;
        if (weight > heaviestWeight) {
            heaviest = direction;
            heaviestWeight = weight;
        }
    }

    // 더한 것이 없으면 fallback이다.
    Vec3d Resolve(const Vec3d& fallback) const noexcept {
        if (heaviestWeight == 0.0) {
            return fallback;
        }

        const double length = sum.Length();
        return length > total * MinRatio ? sum / length : heaviest;
    }
};

// 삼각형의 corner번 정점에서 벌어진 각(라디안)이다. 두 변 가운데 하나라도 길이가 없으면 0이다.
inline double CornerAngle(const Vec3d (&positions)[3], uint32 corner) noexcept {
    const Vec3d& at = positions[corner];
    const Vec3d first = positions[(corner + 1) % 3] - at;
    const Vec3d second = positions[(corner + 2) % 3] - at;
    // 아주 좁은 각에서도 Acos보다 정확하고, 길이를 맞추지 않아도 된다.
    return math::Atan2(Cross(first, second).Length(), Dot(first, second));
}

} // namespace rocks::detail
