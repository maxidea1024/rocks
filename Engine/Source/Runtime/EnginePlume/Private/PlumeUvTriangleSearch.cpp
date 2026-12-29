#include "PlumeUvTriangleSearch.h"

// UV 삼각형·box 겹침이다(UE NormalizedAabbTriangleOverlap — Docs/Design/Plume/09-DataPorts/
// 09.20.9-Pu8g3UvMapping.ko.md "찾기").
namespace rocks {

namespace {

double Min3(double a, double b, double c) noexcept {
    const double ab = a < b ? a : b;
    return ab < c ? ab : c;
}

double Max3(double a, double b, double c) noexcept {
    const double ab = a > b ? a : b;
    return ab > c ? ab : c;
}

double UvDot(const Vec2d& a, const Vec2d& b) noexcept {
    return a.x * b.x + a.y * b.y;
}

// 삼각형 a·b·c가 low–high 사각형과 겹치는가다. normalized면 사각형은 [0, 1]²이고 UE 식(모서리
// (0, 0)·(1, 0)·(0, 1)·(1, 1)의 투영 = 0·x·y·x + y)을 그대로 쓴다.
bool Overlaps(const Vec2d& a, const Vec2d& b, const Vec2d& c, const Vec2d& low, const Vec2d& high,
              bool normalized) noexcept {
    const Vec2d triMin(Min3(a.x, b.x, c.x), Min3(a.y, b.y, c.y));
    const Vec2d triMax(Max3(a.x, b.x, c.x), Max3(a.y, b.y, c.y));
    if (triMin.x > high.x || triMin.y > high.y || triMax.x < low.x || triMax.y < low.y) {
        return false;
    }

    const Vec2d edges[3] = {c - b, a - c, b - a};
    for (const Vec2d& edge : edges) {
        const Vec2d axis(-edge.y, edge.x);
        double boxMin = 0.0;
        double boxMax = 0.0;
        if (normalized) {
            const double sum = axis.x + axis.y;
            boxMin = Min3(axis.x, axis.y, sum);
            boxMin = boxMin < 0.0 ? boxMin : 0.0;
            boxMax = Max3(axis.x, axis.y, sum);
            boxMax = boxMax > 0.0 ? boxMax : 0.0;
        } else {
            const double corners[4] = {UvDot(low, axis), UvDot(Vec2d(high.x, low.y), axis),
                                       UvDot(Vec2d(low.x, high.y), axis), UvDot(high, axis)};
            boxMin = corners[0];
            boxMax = corners[0];
            for (const double corner : corners) {
                boxMin = corner < boxMin ? corner : boxMin;
                boxMax = corner > boxMax ? corner : boxMax;
            }
        }

        const double triLow = Min3(UvDot(a, axis), UvDot(b, axis), UvDot(c, axis));
        const double triHigh = Max3(UvDot(a, axis), UvDot(b, axis), UvDot(c, axis));
        if (boxMin > triHigh || boxMax < triLow) {
            return false;
        }
    }

    return true;
}

} // namespace

bool PlumeUvTriangleOverlapsBox(const Vec2d& a, const Vec2d& b, const Vec2d& c,
                                const Box2<double>& box) noexcept {
    const Vec2d size = box.max - box.min;
    if (size.x == 0.0 || size.y == 0.0) {
        return Overlaps(a, b, c, box.min, box.max, false);
    }

    // UE FindFirstTriangle(box): scale = 1 / (max − min), bias = 1 − max · scale.
    const Vec2d scale(1.0 / size.x, 1.0 / size.y);
    const Vec2d bias(1.0 - box.max.x * scale.x, 1.0 - box.max.y * scale.y);
    auto normalize = [&](const Vec2d& point) noexcept {
        return Vec2d(scale.x * point.x + bias.x, scale.y * point.y + bias.y);
    };
    return Overlaps(normalize(a), normalize(b), normalize(c), Vec2d(0.0, 0.0), Vec2d(1.0, 1.0),
                    true);
}

} // namespace rocks
