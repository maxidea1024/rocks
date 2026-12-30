#include "SolidShapeChecks.h"

#include "MeshInputChecks.h"

#include <Core/Math/MathUtility.h>

namespace rocks::detail {
namespace {

// 넓이의 두 배가 이보다 큰 삼각형만 충돌한다(cm²). 물리 엔진은 0.01 cm²까지 버린다.
constexpr double MinDoubleArea = 0.02;
constexpr double MinDoubleAreaSquared = MinDoubleArea * MinDoubleArea;
// 볼록체의 최소 두께다(cm). 원점에서 멀거나 큰 껍질은 float 자리의 반올림만큼 더 두꺼워야 한다.
constexpr double MinThickness = 0.01;
constexpr double MinThicknessPerReach = 1.0e-5;

// from에서 가장 먼 점이다.
Vec3d FarthestFrom(Span<const Vec3> points, const Vec3d& from) noexcept {
    Vec3d farthest = from;
    double best = 0.0;
    for (const Vec3& point : points) {
        const Vec3d candidate(point);
        const double distance = (candidate - from).LengthSquared();
        if (distance > best) {
            best = distance;
            farthest = candidate;
        }
    }

    return farthest;
}

} // namespace

bool HasArea(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept {
    const double squared = Cross(b - a, c - a).LengthSquared();
    return math::IsFinite(squared) && squared > MinDoubleAreaSquared;
}

bool HasSurface(const ProceduralMeshSection& section) noexcept {
    for (usize first = 0; first + 2 < section.indices.Size(); first += 3) {
        const Vec3d a(section.vertices[section.indices[first]].position);
        const Vec3d b(section.vertices[section.indices[first + 1]].position);
        const Vec3d c(section.vertices[section.indices[first + 2]].position);
        if (HasArea(a, b, c)) {
            return true;
        }
    }

    return false;
}

bool IsSolidConvex(Span<const Vec3> points) noexcept {
    if (points.Size() < MinConvexPoints || points.Size() > MaxConvexPoints || !AreFinite(points)) {
        return false;
    }

    // 가장 먼 두 점, 그 선에서 가장 먼 점, 그 평면에서 가장 먼 점을 차례로 찾는다.
    const Vec3d first = FarthestFrom(points, Vec3d(points[0]));
    const Vec3d second = FarthestFrom(points, first);
    Vec3d normal;
    double widest = 0.0;
    double reach = 0.0;
    for (const Vec3& point : points) {
        const Vec3d candidate(point);
        const Vec3d across = Cross(second - first, candidate - first);
        if (across.LengthSquared() > widest) {
            widest = across.LengthSquared();
            normal = across;
        }
        reach = math::Max(reach,
                          math::Abs(candidate.x) + math::Abs(candidate.y) + math::Abs(candidate.z));
    }
    if (widest <= MinDoubleAreaSquared) {
        return false;
    }

    double thickness = 0.0;
    for (const Vec3& point : points) {
        thickness = math::Max(thickness, math::Abs(Dot(Vec3d(point) - first, normal)));
    }

    return thickness / math::Sqrt(widest) > math::Max(MinThickness, reach * MinThicknessPerReach);
}

} // namespace rocks::detail
