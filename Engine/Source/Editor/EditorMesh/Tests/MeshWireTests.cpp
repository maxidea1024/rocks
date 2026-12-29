#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Viewport/CollisionWire.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <SkeletonView/MeshWire.h>
#include <TestSupport/Test.h>

// 정적 메시 viewport가 그리는 도형의 선 시험이다(Docs/Design/MeshEditor 16.6절 3): 종류마다 선의
// 수와, 모든 끝점이 형상의 표면에 있는지.
namespace mesh_wire_tests_file {

using namespace rocks;
using editor::AppendBoxWire;
using editor::AppendCircleWire;
using editor::AppendCollisionShapeWire;
using editor::AppendSocketWire;
using editor::MeshWireCircleSides;
using editor::MeshWireLine;
using editor::MeshWireSocketLines;
using editor::MeshWireSocketSize;

namespace {

constexpr double Tolerance = 1.0e-4;
const Rotator<double> Tilt{30.0, 50.0, -20.0};
const Vec3d Place{10.0, -20.0, 30.0};

bool Near(double left, double right) noexcept {
    return math::Abs(left - right) <= Tolerance;
}

bool SamePlace(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() <= Tolerance;
}

// 모든 끝점이 check(점)을 만족하는지다.
template <class Fn>
bool AllEnds(const Array<MeshWireLine>& lines, Fn&& check) noexcept {
    for (const MeshWireLine& line : lines) {
        if (!check(line.start) || !check(line.end)) {
            return false;
        }
    }

    return !lines.IsEmpty();
}

// point에서 선분 a–b까지의 거리다.
double DistanceToSegment(const Vec3d& point, const Vec3d& a, const Vec3d& b) noexcept {
    const Vec3d along = b - a;
    const double length = Dot(along, along);
    const double t = length > 0.0 ? math::Clamp(Dot(point - a, along) / length, 0.0, 1.0) : 0.0;
    return (point - (a + along * t)).Length();
}

struct WireBench {
    WireBench() noexcept : collision(allocator), lines(allocator) {
    }

    bool Draw(SimpleCollisionShapeKind kind, uint32 index = 0,
              const ConvexGeometry* hull = nullptr) noexcept {
        lines.Clear();
        return AppendCollisionShapeWire(collision, {.kind = kind, .index = index}, hull, lines)
            .IsOk();
    }

    SystemAllocator allocator;
    SimpleCollision collision;
    Array<MeshWireLine> lines;
};

} // namespace

// 구는 원 셋이고 모든 점이 반지름만큼 떨어져 있다.
TEST(EditorMesh_WireSphere) {
    WireBench bench;
    CollisionSphere sphere;
    sphere.center = Place;
    sphere.radius = 7.0f;
    REQUIRE(bench.collision.spheres.TryPushBack(sphere) &&
            bench.Draw(SimpleCollisionShapeKind::Sphere));
    CHECK(bench.lines.Size() == 3u * MeshWireCircleSides);
    CHECK(AllEnds(bench.lines,
                  [](const Vec3d& point) noexcept { return Near((point - Place).Length(), 7.0); }));
    // 원은 닫혀 있다.
    CHECK(SamePlace(bench.lines[0].start, bench.lines[MeshWireCircleSides - 1].end));
}

// 돌린 상자는 모서리 열둘이고, 끝점은 되돌리면 모두 꼭짓점이다.
TEST(EditorMesh_WireBox) {
    WireBench bench;
    CollisionBox box;
    box.center = Place;
    box.rotation = Tilt;
    box.size = Vec3d(10.0, 20.0, 30.0);
    REQUIRE(bench.collision.boxes.TryPushBack(box) && bench.Draw(SimpleCollisionShapeKind::Box));
    CHECK(bench.lines.Size() == 12u);
    const Quatd turn = Tilt.ToQuaternion();
    CHECK(AllEnds(bench.lines, [&](const Vec3d& point) noexcept {
        const Vec3d from = point - Place;
        return Near(math::Abs(Dot(from, turn.RotateVector(Vec3d::UnitX()))), 5.0) &&
               Near(math::Abs(Dot(from, turn.RotateVector(Vec3d::UnitY()))), 10.0) &&
               Near(math::Abs(Dot(from, turn.RotateVector(Vec3d::UnitZ()))), 15.0);
    }));
    double total = 0.0;
    for (const MeshWireLine& line : bench.lines) {
        total += (line.end - line.start).Length();
    }

    CHECK(Near(total, 4.0 * 60.0));
}

// 돌린 캡슐의 끝점은 모두 축 선분에서 반지름만큼 떨어져 있다. 길이 0도 그려진다.
TEST(EditorMesh_WireCapsule) {
    for (const float length : {40.0f, 0.0f}) {
        WireBench bench;
        CollisionCapsule capsule;
        capsule.center = Place;
        capsule.rotation = Tilt;
        capsule.radius = 5.0f;
        capsule.length = length;
        REQUIRE(bench.collision.capsules.TryPushBack(capsule) &&
                bench.Draw(SimpleCollisionShapeKind::Capsule));
        // 원 둘, 옆선 넷, 반원 넷이다.
        CHECK(bench.lines.Size() == 4u * MeshWireCircleSides + 4u);
        const Vec3d half =
            Tilt.ToQuaternion().RotateVector(Vec3d::UnitZ()) * (static_cast<double>(length) * 0.5);
        double farthest = 0.0;
        CHECK(AllEnds(bench.lines, [&](const Vec3d& point) noexcept {
            farthest = math::Max(farthest, (point - Place).Length());
            return Near(DistanceToSegment(point, Place - half, Place + half), 5.0);
        }));
        // 반원이 양 끝까지 간다.
        CHECK(Near(farthest, static_cast<double>(length) * 0.5 + 5.0));
    }
}

// 반지름이 다른 테이퍼드 캡슐: 끝점은 한 구의 표면에 있고 다른 구 안에 들지 않으며, 옆선은 두 구에
// 닿는다.
TEST(EditorMesh_WireTaperedCapsule) {
    for (const bool widerTop : {true, false}) {
        WireBench bench;
        CollisionTaperedCapsule capsule;
        capsule.center = Place;
        capsule.rotation = Tilt;
        capsule.radius0 = widerTop ? 12.0f : 4.0f;
        capsule.radius1 = widerTop ? 4.0f : 12.0f;
        capsule.length = 40.0f;
        REQUIRE(bench.collision.taperedCapsules.TryPushBack(capsule) &&
                bench.Draw(SimpleCollisionShapeKind::TaperedCapsule));
        CHECK(bench.lines.Size() == 7u * MeshWireCircleSides + 4u);
        const Vec3d half = Tilt.ToQuaternion().RotateVector(Vec3d::UnitZ()) * 20.0;
        const Vec3d top = Place + half;
        const Vec3d bottom = Place - half;
        CHECK(AllEnds(bench.lines, [&](const Vec3d& point) noexcept {
            const double fromTop = (point - top).Length() - capsule.radius0;
            const double fromBottom = (point - bottom).Length() - capsule.radius1;
            return Near(math::Min(math::Abs(fromTop), math::Abs(fromBottom)), 0.0) &&
                   fromTop >= -Tolerance && fromBottom >= -Tolerance;
        }));
        for (usize side = bench.lines.Size() - 4; side < bench.lines.Size(); ++side) {
            const MeshWireLine& line = bench.lines[side];
            const Vec3d along = line.end - line.start;
            CHECK(Near((line.start - top).Length(), capsule.radius0) &&
                  Near((line.end - bottom).Length(), capsule.radius1));
            CHECK(Near(Dot(along, line.start - top), 0.0) &&
                  Near(Dot(along, line.end - bottom), 0.0));
        }
    }
}

// 한쪽 구가 다른 쪽을 삼킨 테이퍼드 캡슐은 큰 구다.
TEST(EditorMesh_WireSwallowedTaperedCapsule) {
    for (const bool widerTop : {true, false}) {
        WireBench bench;
        CollisionTaperedCapsule capsule;
        capsule.radius0 = widerTop ? 12.0f : 2.0f;
        capsule.radius1 = widerTop ? 2.0f : 12.0f;
        capsule.length = 10.0f;
        REQUIRE(bench.collision.taperedCapsules.TryPushBack(capsule) &&
                bench.Draw(SimpleCollisionShapeKind::TaperedCapsule));
        CHECK(bench.lines.Size() == 3u * MeshWireCircleSides);
        const Vec3d larger(0.0, 0.0, widerTop ? 5.0 : -5.0);
        CHECK(AllEnds(bench.lines, [&](const Vec3d& point) noexcept {
            return Near((point - larger).Length(), 12.0);
        }));
    }
}

// 원기둥은 위아래 원과 옆선 넷이다.
TEST(EditorMesh_WireCylinder) {
    WireBench bench;
    CollisionCylinder cylinder;
    cylinder.center = Place;
    cylinder.rotation = Tilt;
    cylinder.radius = 6.0f;
    cylinder.length = 30.0f;
    REQUIRE(bench.collision.cylinders.TryPushBack(cylinder) &&
            bench.Draw(SimpleCollisionShapeKind::Cylinder));
    CHECK(bench.lines.Size() == 2u * MeshWireCircleSides + 4u);
    const Vec3d axis = Tilt.ToQuaternion().RotateVector(Vec3d::UnitZ());
    CHECK(AllEnds(bench.lines, [&](const Vec3d& point) noexcept {
        const double along = Dot(point - Place, axis);
        return Near(math::Abs(along), 15.0) && Near((point - Place - axis * along).Length(), 6.0);
    }));
}

// convex는 삼각형의 변을 한 번씩, 자체 자리와 크기로 옮겨 그린다. 점이 없으면 그리지 않는다.
TEST(EditorMesh_WireConvex) {
    WireBench bench;
    CollisionConvex convex;
    convex.transform = Transform(Quatd::Identity(), Place, Vec3d(2.0, 3.0, 4.0));
    REQUIRE(bench.collision.convexes.TryPushBack(convex));
    ConvexGeometry hull(bench.allocator);
    const Vec3d points[] = {{0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
    const uint32 faces[] = {0, 1, 2, 0, 1, 3, 0, 2, 3, 1, 2, 3};
    REQUIRE(hull.vertices.TryAppend(points) && hull.indices.TryAppend(faces) &&
            bench.Draw(SimpleCollisionShapeKind::Convex, 0, &hull));
    CHECK(bench.lines.Size() == 6u);
    CHECK(AllEnds(bench.lines, [](const Vec3d& point) noexcept {
        const Vec3d local = point - Place;
        return SamePlace(local, {}) || SamePlace(local, {2.0, 0.0, 0.0}) ||
               SamePlace(local, {0.0, 3.0, 0.0}) || SamePlace(local, {0.0, 0.0, 4.0});
    }));
    REQUIRE(bench.Draw(SimpleCollisionShapeKind::Convex));
    CHECK(bench.lines.IsEmpty());
}

// 없는 형상은 아무것도 더하지 않는다.
TEST(EditorMesh_WireMissingShape) {
    WireBench bench;
    CHECK(bench.Draw(SimpleCollisionShapeKind::Sphere) && bench.lines.IsEmpty());
    CHECK(bench.Draw(SimpleCollisionShapeKind::None) && bench.lines.IsEmpty());
}

// 소켓은 꼭짓점 여섯인 마름모 뼈대이고 소켓의 자리·회전·크기를 따른다.
TEST(EditorMesh_WireSocket) {
    SystemAllocator allocator;
    Array<MeshWireLine> lines(allocator);
    const Transform socket(Tilt.ToQuaternion(), Place, Vec3d(2.0, 2.0, 2.0));
    REQUIRE(AppendSocketWire(socket, lines));
    CHECK(lines.Size() == MeshWireSocketLines);
    CHECK(AllEnds(lines, [](const Vec3d& point) noexcept {
        return Near((point - Place).Length(), MeshWireSocketSize * 2.0);
    }));
    const Vec3d tip = Place + socket.rotation.RotateVector(Vec3d::UnitZ()) * 10.0;
    usize touching = 0;
    for (const MeshWireLine& line : lines) {
        touching += SamePlace(line.start, tip) || SamePlace(line.end, tip) ? 1u : 0u;
    }

    CHECK(touching == 4u);
}

// 앞에 든 선 뒤에 더한다.
TEST(EditorMesh_WireAppends) {
    SystemAllocator allocator;
    Array<MeshWireLine> lines(allocator);
    REQUIRE(AppendCircleWire({}, Vec3d::UnitX(), Vec3d::UnitY(), 3.0, lines) &&
            AppendBoxWire({Vec3d(-1.0, -1.0, -1.0), Vec3d(1.0, 1.0, 1.0)}, Transform(), lines));
    CHECK(lines.Size() == usize{MeshWireCircleSides} + 12u);
    CHECK(SamePlace(lines[0].start, {3.0, 0.0, 0.0}));
}

} // namespace mesh_wire_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
