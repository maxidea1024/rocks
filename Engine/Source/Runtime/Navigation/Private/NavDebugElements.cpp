#include "NavDebugElements.h"

#include "NavDebugCollection.h"
#include "NavDynamicState.h"
#include "NavElementCollection.h"
#include "NavSampleRange.h"

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Navigation/NavCollectWarnings.h>
#include <Navigation/NavigationAllocator.h>
#include <World/Debug/LineBatcher.h>

// 입력 형상과 nav element 색인 그리기다(Docs/Design/Navigation 9.6절).
namespace rocks::navigation {

namespace {

constexpr Color CollectedGeometryColor(255, 255, 255, 40);
constexpr Color ElementColor(255, 255, 255);

constexpr float ElementLineThickness = 0.0f;
constexpr float InputLifeTime = 0.0f;
// 모을 때 면 거리에 더하는 여유의 비율이다. view가 이만큼 움직일 때까지 다시 모으지 않는다.
constexpr double CollectionMarginRatio = 0.25;
// 거리 제한이 없을 때 색인을 찾는 반 폭(cm)이다. World가 다룰 수 있는 좌표보다 크다.
constexpr double UnlimitedReach = 1.0e10;

// point 둘레의 상자다. 거리는 수평으로만 보므로 높이는 제한하지 않는다. reach 0은 모두다.
Box<double> BoxAround(const Vec3d& point, double reach) noexcept {
    const double half = reach == 0.0 ? UnlimitedReach : reach;
    return Box<double>(Vec3d(point.x - half, point.y - half, -UnlimitedReach),
                       Vec3d(point.x + half, point.y + half, UnlimitedReach));
}

double HorizontalDistanceSquared(const Vec3d& a, const Vec3d& b) noexcept {
    return math::Square(a.x - b.x) + math::Square(a.y - b.y);
}

// point에서 상자까지 수평 거리의 제곱이다. 상자 위나 아래면 0이다.
double HorizontalDistanceSquared(const Box<double>& box, const Vec3d& point) noexcept {
    const double dx = math::Max(math::Max(box.min.x - point.x, point.x - box.max.x), 0.0);
    const double dy = math::Max(math::Max(box.min.y - point.y, point.y - box.max.y), 0.0);
    return math::Square(dx) + math::Square(dy);
}

Box<double> TriangleBounds(const Vec3d& a, const Vec3d& b, const Vec3d& c) noexcept {
    return Box<double>(
        Vec3d(math::Min(math::Min(a.x, b.x), c.x), math::Min(math::Min(a.y, b.y), c.y),
              math::Min(math::Min(a.z, b.z), c.z)),
        Vec3d(math::Max(math::Max(a.x, b.x), c.x), math::Max(math::Max(a.y, b.y), c.y),
              math::Max(math::Max(a.z, b.z), c.z)));
}

bool IsCurrent(const NavDebugCollection& collection, const NavDynamicState& state,
               double fillDistance, const Vec3d& viewer) noexcept {
    return collection.valid && collection.fillDistance == fillDistance &&
           collection.indexRevision == state.index.Revision() &&
           (fillDistance == 0.0 || HorizontalDistanceSquared(collection.center, viewer) <=
                                       math::Square(fillDistance * CollectionMarginRatio));
}

// viewer의 면 거리(제곱) 안에 드는 삼각형을 그린다. 0이면 모두다. batcher가 가득 차 넣지 못했으면
// 거짓이다.
bool DrawInputTriangle(const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& viewer,
                       double limitSquared, LineBatcher& out) noexcept {
    if (limitSquared != 0.0 &&
        HorizontalDistanceSquared(TriangleBounds(a, b, c), viewer) > limitSquared) {
        return true;
    }

    const usize count = out.Triangles().Size();
    out.DrawTriangle(a, b, c, CollectedGeometryColor, DebugDepthGroup::World, InputLifeTime,
                     LineBatcherNoBatchId);
    return out.Triangles().Size() != count;
}

// heightfield에서 viewer 둘레의 칸을 그린다. 구멍 칸은 뺀다. 반환은 DrawInputTriangle과 같다.
bool DrawInputHeightfield(const NavHeightfield& field, const Vec3d& viewer, double fillDistance,
                          LineBatcher& out) noexcept {
    NavSampleRange range;
    if (!range.Find(field, BoxAround(viewer, fillDistance))) {
        return true;
    }

    const double limitSquared = math::Square(fillDistance);
    for (uint32 y = range.minY; y < range.maxY; ++y) {
        for (uint32 x = range.minX; x < range.maxX; ++x) {
            if (field.IsHole(x, y)) {
                continue;
            }

            // 대각선은 tile을 짓는 삼각형과 같다(SliceHeightfield).
            const Vec3d p0 = field.WorldSample(x, y);
            const Vec3d p1 = field.WorldSample(x + 1, y);
            const Vec3d p2 = field.WorldSample(x, y + 1);
            const Vec3d p3 = field.WorldSample(x + 1, y + 1);
            if (!DrawInputTriangle(p0, p1, p3, viewer, limitSquared, out) ||
                !DrawInputTriangle(p0, p3, p2, viewer, limitSquared, out)) {
                return false;
            }
        }
    }

    return true;
}

// 인스턴스 표면에서 상자가 면 거리(제곱) 안에 드는 인스턴스를 그린다. 반환은 DrawInputTriangle과
// 같다.
bool DrawInputInstances(const NavInstancedSurface& surface, const Vec3d& viewer,
                        double limitSquared, LineBatcher& out) noexcept {
    for (usize i = 0; i < surface.transforms.Size(); ++i) {
        if (limitSquared != 0.0 &&
            HorizontalDistanceSquared(surface.boxes[i], viewer) > limitSquared) {
            continue;
        }

        const Transform& toWorld = surface.transforms[i];
        for (usize at = 0; at + 2 < surface.indices.Size(); at += 3) {
            if (!DrawInputTriangle(
                    toWorld.TransformPoint(surface.vertices[surface.indices[at]]),
                    toWorld.TransformPoint(surface.vertices[surface.indices[at + 1]]),
                    toWorld.TransformPoint(surface.vertices[surface.indices[at + 2]]), viewer,
                    limitSquared, out)) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

double DebugCollectionReach(double fillDistance) noexcept {
    return fillDistance * (1.0 + CollectionMarginRatio);
}

Result<bool> UpdateDebugCollection(World& world, const PhysicsSettings& physics,
                                   const NavAreaTable& areas, const NavDynamicState& state,
                                   double fillDistance, const Vec3d& viewer,
                                   NavCollectWarnings& warnings,
                                   NavDebugCollection& collection) noexcept {
    if (!state.index.IsActive()) {
        collection = NavDebugCollection();
        return Result<bool>::Success(false);
    }

    if (IsCurrent(collection, state, fillDistance, viewer)) {
        return Result<bool>::Success(false);
    }

    collection = NavDebugCollection();
    NavGeometry geometry;
    Array<ObjectHandle> handles(NavigationAllocator());
    const Box<double> box = BoxAround(viewer, DebugCollectionReach(fillDistance));
    if (Result<void> collected = CollectElementsInBox(world, physics, areas, state, box, true,
                                                      handles, warnings, geometry);
        !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    collection.geometry = Move(geometry);
    collection.center = viewer;
    collection.fillDistance = fillDistance;
    collection.indexRevision = state.index.Revision();
    collection.valid = true;
    return Result<bool>::Success(true);
}

void DrawDebugCollection(const NavDebugCollection& collection, const Vec3d& viewer,
                         LineBatcher& out) noexcept {
    const Array<Vec3d>& vertices = collection.geometry.vertices;
    const Array<uint32>& indices = collection.geometry.indices;
    for (usize i = 0; i + 2 < indices.Size(); i += 3) {
        if (!DrawInputTriangle(vertices[indices[i]], vertices[indices[i + 1]],
                               vertices[indices[i + 2]], viewer,
                               math::Square(collection.fillDistance), out)) {
            return;
        }
    }

    for (const SharedPtr<const NavInstancedSurface>& surface :
         collection.geometry.instancedSurfaces) {
        if (!DrawInputInstances(*surface, viewer, math::Square(collection.fillDistance), out)) {
            return;
        }
    }

    // 큰 지형은 칸이 수천만이다. batcher가 차면 남은 칸을 보지 않는다.
    for (const NavHeightfield& field : collection.geometry.heightfields) {
        if (!DrawInputHeightfield(field, viewer, collection.fillDistance, out)) {
            return;
        }
    }
}

Result<void> DrawNavElements(const NavElementIndex& index, const NavDebugDrawOptions& options,
                             const Vec3d& viewer, LineBatcher& out) noexcept {
    if (!index.IsActive() || options.distance == 0.0) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> handles(NavigationAllocator());
    if (Result<void> found = index.Query(BoxAround(viewer, options.distance), handles); !found) {
        return found;
    }

    for (const ObjectHandle handle : handles) {
        const Box<double>& bounds = index.Find(handle)->bounds;
        // 색인은 네모난 범위로 찾으므로 모서리의 먼 요소를 거른다.
        if (HorizontalDistanceSquared(bounds, viewer) <= math::Square(options.distance)) {
            const Vec3d center = (bounds.min + bounds.max) * 0.5;
            out.DrawBox(center, bounds.max - center, ElementColor, InputLifeTime,
                        DebugDepthGroup::World, ElementLineThickness, LineBatcherNoBatchId);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::navigation
