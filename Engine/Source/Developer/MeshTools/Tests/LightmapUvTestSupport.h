#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>

// 라이트맵 UV 시험 공용 판정이다(Docs/Design/Ignis 14.7.5절): 할당기 래스터와 독립된 UV 삼각형
// 겹침 판정(삼각형 쌍 분리축 검사, double).
namespace rocks::lightmap_uv_test {

// 분리축 판정에서 맞닿음을 겹침으로 보지 않는 여유다(UV 단위).
inline constexpr double TouchTolerance = 1e-9;

// UV 면적이 이보다 작은 삼각형은 겹침 판정에서 뺀다(퇴화).
inline constexpr double DegenerateUvArea = 1e-12;

struct Point2 {
    double x = 0.0;
    double y = 0.0;
};

inline double TwiceArea(const Point2 (&p)[3]) noexcept {
    return (p[1].x - p[0].x) * (p[2].y - p[0].y) - (p[1].y - p[0].y) * (p[2].x - p[0].x);
}

// a의 변마다의 법선 축에서 두 삼각형의 투영이 떨어져 있으면(맞닿음 포함) true다.
inline bool SeparatedByEdgesOf(const Point2 (&a)[3], const Point2 (&b)[3]) noexcept {
    for (uint32 edge = 0; edge < 3; ++edge) {
        const Point2& start = a[edge];
        const Point2& end = a[(edge + 1) % 3];
        const double axisX = -(end.y - start.y);
        const double axisY = end.x - start.x;
        double minA = 0.0;
        double maxA = 0.0;
        double minB = 0.0;
        double maxB = 0.0;
        for (uint32 k = 0; k < 3; ++k) {
            const double projectedA = a[k].x * axisX + a[k].y * axisY;
            const double projectedB = b[k].x * axisX + b[k].y * axisY;
            minA = k == 0 ? projectedA : math::Min(minA, projectedA);
            maxA = k == 0 ? projectedA : math::Max(maxA, projectedA);
            minB = k == 0 ? projectedB : math::Min(minB, projectedB);
            maxB = k == 0 ? projectedB : math::Max(maxB, projectedB);
        }

        const double length = math::Sqrt(axisX * axisX + axisY * axisY);
        if (maxA <= minB + TouchTolerance * length || maxB <= minA + TouchTolerance * length) {
            return true;
        }
    }

    return false;
}

// 삼각형 t의 꼭짓점 UV를 돌려주는 함수형이다(uv(t, k)).
template <typename UvOf>
void TriangleCorners(const UvOf& uv, uint32 triangle, Point2 (&out)[3]) noexcept {
    for (uint32 k = 0; k < 3; ++k) {
        const Vec2 value = uv(triangle, k);
        out[k] = Point2{value.x, value.y};
    }
}

// 다른 묶음 삼각형 쌍의 내부가 겹치는 수다(퇴화 삼각형은 뺀다). groups는 삼각형마다의 묶음
// 번호다(같은 묶음끼리는 보지 않는다).
template <typename UvOf>
uint32 CountGroupOverlaps(const UvOf& uv, Span<const uint32> groups) noexcept {
    const uint32 triangles = static_cast<uint32>(groups.Size());
    uint32 overlaps = 0;
    for (uint32 a = 0; a < triangles; ++a) {
        Point2 first[3];
        TriangleCorners(uv, a, first);
        if (math::Abs(TwiceArea(first)) < DegenerateUvArea) {
            continue;
        }

        for (uint32 b = a + 1; b < triangles; ++b) {
            if (groups[a] == groups[b]) {
                continue;
            }

            Point2 second[3];
            TriangleCorners(uv, b, second);
            if (math::Abs(TwiceArea(second)) < DegenerateUvArea) {
                continue;
            }

            if (!SeparatedByEdgesOf(first, second) && !SeparatedByEdgesOf(second, first)) {
                ++overlaps;
            }
        }
    }

    return overlaps;
}

} // namespace rocks::lightmap_uv_test
