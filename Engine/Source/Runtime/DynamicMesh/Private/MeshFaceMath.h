#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <DynamicMesh/DynamicMesh.h>

namespace rocks::detail {

// 삼각형의 높이가 가장 긴 변의 이 비율보다 낮으면 넓이가 없는 것으로 본다. 한 직선 위의 세 점도
// 반올림 때문에 넓이가 정확히 0이 되지 않는다.
inline constexpr double MinTriangleHeightRatio = 1.0e-6;

// 삼각형의 앞면 방향과 넓이다. 넓이가 없거나 유한하게 셀 수 없으면 normal과 area가 0이다.
struct FaceShape {
    Vec3d normal;
    double area = 0.0;

    explicit FaceShape(const Vec3d (&positions)[3]) noexcept {
        const Vec3d first = positions[1] - positions[0];
        const Vec3d second = positions[2] - positions[0];
        const double longest = math::Max(math::Max(first.Length(), second.Length()),
                                         (positions[2] - positions[1]).Length());
        if (!(longest > 0.0) || !math::IsFinite(longest)) {
            return;
        }

        // 길이를 먼저 1로 맞추어 외적이 넘치거나 0으로 사라지지 않게 한다.
        const Vec3d scaled = Cross(second / longest, first / longest);
        const double doubled = scaled.Length();
        if (doubled > MinTriangleHeightRatio) {
            normal = scaled / doubled;
            area = doubled * 0.5 * longest * longest;
        }
    }

    bool HasDirection() const noexcept {
        return normal != Vec3d();
    }
};

// UV 삼각형의 두 배 넓이다. 점이나 선으로 눌렸으면 0이다. UV는 float라 비스듬한 선으로 눌러도
// 정확히 0이 되지 않으므로 좌표의 반올림보다 큰지 본다.
inline double UvDeterminant(const Vec2 (&uvs)[3]) noexcept {
    // 두 변의 성분마다 좌표 하나의 반올림이 두 번 든다.
    constexpr double RoundingSteps = 4.0;
    const double u1 = double{uvs[1].x} - uvs[0].x;
    const double v1 = double{uvs[1].y} - uvs[0].y;
    const double u2 = double{uvs[2].x} - uvs[0].x;
    const double v2 = double{uvs[2].y} - uvs[0].y;
    double largest = 0.0;
    for (const Vec2& uv : uvs) {
        largest = math::Max(largest, math::Max(math::Abs(double{uv.x}), math::Abs(double{uv.y})));
    }

    const double longest =
        math::Max(math::Max(math::Abs(u1), math::Abs(v1)), math::Max(math::Abs(u2), math::Abs(v2)));
    const double rounding = RoundingSteps * double{math::MachineEpsilon<float>} * largest;
    const double determinant = u1 * v2 - v1 * u2;
    return math::Abs(determinant) > longest * math::Max(rounding, MinTriangleHeightRatio * longest)
               ? determinant
               : 0.0;
}

// 여러 삼각형의 방향을 섞는 합이다. 서로 지워지면 무게가 가장 큰 것을 대신 준다. 무게가 비기면
// 삼각형 번호가 작은 것이다. 그래서 대칭인 메시에서 더하는 차례가 답을 바꾸지 않는다(합의 마지막
// 자리는 다를 수 있고, 무게가 허용 비율의 끝에 걸친 셋 이상이면 고르는 것도 다를 수 있다).
struct DirectionSum {
    // 섞은 길이가 섞기 전 길이의 이 비율보다 짧으면 방향이 없는 것으로 본다.
    static constexpr double MinRatio = 1.0e-6;
    // 무게가 이 비율 안에서 같으면 비긴 것으로 본다. 같은 삼각형도 시작 정점이 다르면 넓이의 마지막
    // 자리가 다르다.
    static constexpr double TieRatio = 1.0e-9;

    Vec3d sum;
    Vec3d heaviest;
    double heaviestWeight = 0.0;
    double total = 0.0;
    uint32 heaviestTriangle = InvalidMeshId;

    // direction은 길이가 1이다. 무게가 0이면 더하지 않은 것과 같다.
    void Add(const Vec3d& direction, double weight, uint32 triangle) noexcept {
        sum += direction * weight;
        total += weight;
        const bool heavier = weight > heaviestWeight * (1.0 + TieRatio);
        const bool ties = weight > 0.0 && weight >= heaviestWeight * (1.0 - TieRatio);
        if (heavier || (ties && triangle < heaviestTriangle)) {
            heaviest = direction;
            heaviestTriangle = triangle;
        }

        heaviestWeight = math::Max(heaviestWeight, weight);
    }

    // 더한 것이 없으면 fallback이다.
    Vec3d Resolve(const Vec3d& fallback) const noexcept {
        if (heaviestWeight == 0.0) {
            return fallback;
        }

        // 무게가 넘쳐 유한하지 않은 합은 견줌이 거짓이라 가장 무거운 방향이 된다.
        const double length = sum.Length();
        return length > total * MinRatio && math::IsFinite(length) ? sum / length : heaviest;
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
