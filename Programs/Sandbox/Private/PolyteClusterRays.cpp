#include "PolyteClusterRays.h"

#include <Core/Math/MathUtility.h>

#if SANDBOX_POLYTE_BUILD
#include <PolyteBuild/PolyteDag.h>
#endif

namespace sandbox {

using namespace rocks;

#if SANDBOX_POLYTE_BUILD
namespace {

namespace polyte_cluster_rays {

// 오차를 견줄 때의 상대 여유다. GPU는 오차를 16 bit 실수로 읽는다.
constexpr double ErrorTolerance = 0.01;
// 경계 구로 거를 때의 여유(cm)다.
constexpr double SphereMargin = 0.1;
constexpr double Parallel = 1.0e-12;
// brick의 상자를 지나는 구간의 양 끝에서 빼는 길이(voxel)다. 셰이더의 PolyteBrickMargin(0.04)보다
// 조금 크다. 상자의 모서리를 이보다 짧게 스치는 광선은 GPU가 그리지 않아도 된다.
constexpr double BrickMargin = 0.05;
constexpr uint32 BrickCells = PolyteBrickSide * PolyteBrickSide * PolyteBrickSide;

// 메시 공간의 광선이다. 매개 변수는 맵의 z(cm)다.
struct MeshRay {
    Vec3d origin;
    Vec3d direction;
};

// 광선이 지나는 z의 구간이다.
struct Interval {
    double enter = -NumericLimits<double>::Max();
    double leave = NumericLimits<double>::Max();

    bool IsEmpty() const noexcept {
        return leave <= enter;
    }
};

Vec3d ToMesh(const PolyteClusterView& view, const Vec3d& direction) noexcept {
    const double inverse = 1.0 / (view.scale * view.scale);
    return Vec3d(Dot(direction, view.axes[0]), Dot(direction, view.axes[1]),
                 Dot(direction, view.axes[2])) *
           inverse;
}

MeshRay RayInMesh(const PolyteClusterView& view, const PolyteClusterRay& ray) noexcept {
    const Vec3d origin = view.orthographic ? Vec3d(ray.x, ray.y, 0.0) : Vec3d();
    const Vec3d direction = view.orthographic ? Vec3d(0.0, 0.0, 1.0) : Vec3d(ray.x, ray.y, 1.0);
    return MeshRay{ToMesh(view, origin - view.center), ToMesh(view, direction)};
}

void Narrow(Interval& out, double origin, double direction, double low, double high) noexcept {
    if (math::Abs(direction) < Parallel) {
        if (origin <= low || origin >= high) {
            out.leave = out.enter;
        }

        return;
    }

    const double first = (low - origin) / direction;
    const double second = (high - origin) / direction;
    out.enter = math::Max(out.enter, math::Min(first, second));
    out.leave = math::Min(out.leave, math::Max(first, second));
}

Interval CrossBox(const MeshRay& ray, const Vec3d& low, const Vec3d& size) noexcept {
    Interval out;
    Narrow(out, ray.origin.x, ray.direction.x, low.x, low.x + size.x);
    Narrow(out, ray.origin.y, ray.direction.y, low.y, low.y + size.y);
    Narrow(out, ray.origin.z, ray.direction.z, low.z, low.z + size.z);
    return out;
}

bool MayHitSphere(const MeshRay& ray, const PolyteSphere& sphere) noexcept {
    const Vec3d offset = Vec3d(sphere.center) - ray.origin;
    const double along = Dot(offset, ray.direction);
    const double squared = Dot(ray.direction, ray.direction);
    const double radius = double{sphere.radius} + SphereMargin;
    return Dot(offset, offset) - along * along / squared <= radius * radius;
}

bool IsHidden(const PolyteClusterView& view, uint32 section) noexcept {
    return ((view.hiddenSections >> section) & 1u) != 0;
}

Vec3d PlaceOfCell(uint32 cell) noexcept {
    return Vec3d(double(cell % PolyteBrickSide), double(cell / PolyteBrickSide % PolyteBrickSide),
                 double(cell / (PolyteBrickSide * PolyteBrickSide)));
}

bool IsCellFilled(const PolyteBrick& brick, uint32 cell) noexcept {
    return ((brick.mask >> cell) & 1u) != 0;
}

// brick이 덮는 칸의 수다. page에도 첫 칸부터 마지막 채운 칸까지를 적는다.
Vec3d FilledSize(const PolyteBrick& brick) noexcept {
    Vec3d last;
    for (uint32 cell = 0; cell < BrickCells; ++cell) {
        if (IsCellFilled(brick, cell)) {
            const Vec3d place = PlaceOfCell(cell);
            last = Vec3d(math::Max(last.x, place.x), math::Max(last.y, place.y),
                         math::Max(last.z, place.z));
        }
    }

    return last + Vec3d::Splat(1.0);
}

bool HitsBricks(const PolyteDag& dag, const PolyteCluster& cluster, const PolyteClusterView& view,
                const MeshRay& ray, double farthest) noexcept {
    const double size = cluster.voxelSize;
    const double margin = BrickMargin * size / ray.direction.Length();
    for (const PolyteBrick& brick : dag.set.Bricks(cluster)) {
        const Vec3d first = Vec3d(double(brick.x), double(brick.y), double(brick.z)) * size;
        if (IsHidden(view, brick.section)) {
            continue;
        }

        Interval box = CrossBox(ray, first, FilledSize(brick) * size);
        box.enter += margin;
        box.leave -= margin;
        if (box.IsEmpty()) {
            continue;
        }

        for (uint32 cell = 0; cell < BrickCells; ++cell) {
            if (!IsCellFilled(brick, cell)) {
                continue;
            }

            // 칸 안의 어느 깊이를 적어도 farthest보다 앞이도록 나가는 자리를 본다.
            Interval inside = CrossBox(ray, first + PlaceOfCell(cell) * size, Vec3d::Splat(size));
            inside.enter = math::Max(inside.enter, box.enter);
            inside.leave = math::Min(inside.leave, box.leave);
            if (!inside.IsEmpty() && inside.leave <= farthest) {
                return true;
            }
        }
    }

    return false;
}

bool HitsTriangle(const MeshRay& ray, const Vec3d& a, const Vec3d& b, const Vec3d& c,
                  double farthest) noexcept {
    const Vec3d toB = b - a;
    const Vec3d toC = c - a;
    const Vec3d side = Cross(ray.direction, toC);
    const double determinant = Dot(toB, side);
    if (determinant == 0.0) {
        return false;
    }

    const Vec3d offset = ray.origin - a;
    const Vec3d turned = Cross(offset, toB);
    const double weightB = Dot(offset, side) / determinant;
    const double weightC = Dot(ray.direction, turned) / determinant;
    return weightB >= 0.0 && weightC >= 0.0 && weightB + weightC <= 1.0 &&
           Dot(toC, turned) / determinant <= farthest;
}

bool HitsTriangles(const PolyteDag& dag, const PolyteCluster& cluster,
                   const PolyteClusterView& view, const MeshRay& ray, double farthest) noexcept {
    const Span<const Vec3> positions = dag.set.Positions(cluster);
    const Span<const uint8> corners = dag.set.Triangles(cluster);
    const Span<const uint16> sections = dag.set.TriangleSections(cluster);
    for (usize triangle = 0; triangle < sections.Size(); ++triangle) {
        const uint8* const corner = &corners[triangle * 3];
        if (!IsHidden(view, sections[triangle]) &&
            HitsTriangle(ray, Vec3d(positions[corner[0]]), Vec3d(positions[corner[1]]),
                         Vec3d(positions[corner[2]]), farthest)) {
            return true;
        }
    }

    return false;
}

// 이 구의 거리에서 충분히 작다고 보는 가장 큰 오차(메시 공간 cm)다. GPU의 PolyteProjectedScale과
// 같은 식이다. 구가 가까운 면에 걸치면 답을 정하지 않고 음수를 준다.
double ErrorLimit(const PolyteClusterView& view, const PolyteSphere& sphere) noexcept {
    if (view.orthographic) {
        return view.error / view.scale;
    }

    const Vec3d center = view.center + view.axes[0] * double{sphere.center.x} +
                         view.axes[1] * double{sphere.center.y} +
                         view.axes[2] * double{sphere.center.z};
    const double radius = double{sphere.radius} * view.scale;
    const double squared = Dot(center, center);
    const double tangentSquared = squared - radius * radius;
    if (tangentSquared <= 0.0 || center.z - radius <= view.nearZ) {
        return -1.0;
    }

    const double side = math::Sqrt(math::Max(squared - center.z * center.z, 0.0));
    const double tangent = math::Sqrt(tangentSquared);
    const double cosine = (tangent * center.z - radius * side) / squared;
    return cosine * tangent <= view.nearZ ? -1.0
                                          : (center.z - radius) * cosine * view.error / view.scale;
}

// 반올림과 상관없이 그려지는 단계인가다.
bool IsSurelyChosen(const PolyteDag& dag, const PolyteCluster& cluster,
                    const PolyteClusterView& view) noexcept {
    if (cluster.level != 0 &&
        ErrorLimit(view, cluster.lodSphere) <= double{cluster.lodError} * (1.0 + ErrorTolerance)) {
        return false;
    }

    if (cluster.group == PolyteNoGroup || dag.groups[cluster.group].root) {
        return true;
    }

    const PolyteClusterGroup& group = dag.groups[cluster.group];
    const double limit = ErrorLimit(view, group.lodSphere);
    return limit >= 0.0 && limit < double{group.parentLodError} * (1.0 - ErrorTolerance);
}

} // namespace polyte_cluster_rays

} // namespace

bool IsPolyteRayBlocked(const PolyteDag& dag, const PolyteClusterView& view,
                        const PolyteClusterRay& ray, double farthest) noexcept {
    using namespace polyte_cluster_rays;
    const MeshRay local = RayInMesh(view, ray);
    for (const PolyteCluster& cluster : dag.set.clusters) {
        if (!MayHitSphere(local, cluster.sphere) || !IsSurelyChosen(dag, cluster, view)) {
            continue;
        }

        if (cluster.IsVoxels() ? HitsBricks(dag, cluster, view, local, farthest)
                               : HitsTriangles(dag, cluster, view, local, farthest)) {
            return true;
        }
    }

    return false;
}
#else
bool IsPolyteRayBlocked(const PolyteDag&, const PolyteClusterView&, const PolyteClusterRay&,
                        double) noexcept {
    return false;
}
#endif

} // namespace sandbox
