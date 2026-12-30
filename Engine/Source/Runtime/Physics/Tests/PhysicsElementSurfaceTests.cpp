// 충돌 원소 표면 꺼내기 시험이다(Docs/Design/Navigation 4.6절 NV2b·4.7절): 원점에서 벗어난 convex
// 점의 hull(질량 중심 보정 — 정점이 입력 점과 같다), center·rotation 한 번 적용, 바깥 감김, 쿠킹
// convex·쿠킹 삼각형 메시가 원천과 같은 표면, 다른 종류 거부.
#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Physics/PhysicsElementSurface.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/PhysicsShapeCook.h>
#include <TestSupport/Test.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/CookedShape.h>
#include <World/Physics/TriangleMeshData.h>

namespace rocks::test::physics_element_surface_tests_file {

namespace {

constexpr double CubeHalf = 50.0;                    // cm
constexpr double PointTolerance = 0.01;              // cm(Jolt float m 왕복)
constexpr usize BoxHullTriangles = 12;               // 면 6 × 삼각형 2
constexpr double QuarterTurn = math::HalfPi<double>; // rad
const Vec3d CubeOffset(100.0, 200.0, 300.0);         // cm

Allocator& DataAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

SharedPtr<ConvexHullPoints> OffsetCube() noexcept {
    auto points = SharedPtr<ConvexHullPoints>::TryMake(DataAllocator(), DataAllocator());
    if (!points) {
        return {};
    }

    bool filled = true;
    for (int corner = 0; corner < 8; ++corner) {
        const Vec3d point((corner & 1) != 0 ? CubeHalf : -CubeHalf,
                          (corner & 2) != 0 ? CubeHalf : -CubeHalf,
                          (corner & 4) != 0 ? CubeHalf : -CubeHalf);
        filled = filled && points.Value()->points.TryPushBack(point + CubeOffset).IsOk();
    }

    return filled ? Move(points.Value()) : SharedPtr<ConvexHullPoints>{};
}

// +X를 향하는 사각형(기하 앞면 순서 — 대수 cross가 +X)이다.
SharedPtr<TriangleMeshData> QuadMesh() noexcept {
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(DataAllocator(), DataAllocator());
    if (!mesh) {
        return {};
    }

    TriangleMeshData& data = *mesh.Value();
    const Vec3d corners[] = {Vec3d(10.0, 0.0, 0.0), Vec3d(10.0, 100.0, 0.0),
                             Vec3d(10.0, 100.0, 100.0), Vec3d(10.0, 0.0, 100.0)};
    const uint32 indices[] = {0u, 1u, 2u, 0u, 2u, 3u};
    bool filled = true;
    for (const Vec3d& corner : corners) {
        filled = filled && data.vertices.TryPushBack(corner).IsOk();
    }

    for (const uint32 index : indices) {
        filled = filled && data.indices.TryPushBack(index).IsOk();
    }

    return filled ? Move(mesh.Value()) : SharedPtr<TriangleMeshData>{};
}

struct Surface {
    Surface() noexcept : vertices(DataAllocator()), indices(DataAllocator()) {
    }

    usize TriangleCount() const noexcept {
        return indices.Size() / 3;
    }

    Vec3d Normal(usize triangle) const noexcept {
        const Vec3d& a = vertices[indices[triangle * 3]];
        const Vec3d& b = vertices[indices[triangle * 3 + 1]];
        const Vec3d& c = vertices[indices[triangle * 3 + 2]];
        return Cross(b - a, c - a);
    }

    Vec3d Centroid(usize triangle) const noexcept {
        return (vertices[indices[triangle * 3]] + vertices[indices[triangle * 3 + 1]] +
                vertices[indices[triangle * 3 + 2]]) /
               3.0;
    }

    Array<Vec3d> vertices;
    Array<uint32> indices;
};

bool HasPoint(Span<const Vec3d> points, const Vec3d& point) noexcept {
    for (const Vec3d& candidate : points) {
        if ((candidate - point).Length() <= PointTolerance) {
            return true;
        }
    }

    return false;
}

// 모든 정점이 expected 점 가운데 하나이고 모든 삼각형이 center 밖을 향한다.
bool IsOutwardHull(const Surface& surface, Span<const Vec3d> expected,
                   const Vec3d& center) noexcept {
    if (surface.TriangleCount() != BoxHullTriangles) {
        return false;
    }

    for (const Vec3d& vertex : surface.vertices) {
        if (!HasPoint(expected, vertex)) {
            return false;
        }
    }

    for (usize triangle = 0; triangle < surface.TriangleCount(); ++triangle) {
        if (Dot(surface.Normal(triangle), surface.Centroid(triangle) - center) <= 0.0) {
            return false;
        }
    }

    return true;
}

} // namespace

TEST(PhysicsElementSurface_OffsetConvexHull) {
    const PhysicsSettings settings;
    SharedPtr<ConvexHullPoints> cube = OffsetCube();
    REQUIRE(cube);
    BodyShapeElement element;
    element.kind = BodyGeometryKind::Convex;
    element.convex = cube;
    Surface surface;
    REQUIRE(ExtractBodyElementSurface(element, settings, surface.vertices, surface.indices));
    CHECK(IsOutwardHull(surface, cube->points.View(), CubeOffset));

    // center·rotation은 한 번만 적용한다(Z축 90° 뒤 이동).
    element.center = Vec3d(0.0, 0.0, 40.0);
    auto turn = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), QuarterTurn);
    REQUIRE(turn);
    element.rotation = turn.Value();
    Array<Vec3d> placed(DataAllocator());
    for (const Vec3d& point : cube->points) {
        REQUIRE(placed.TryPushBack(element.center + element.rotation.RotateVector(point)));
    }

    Surface moved;
    REQUIRE(ExtractBodyElementSurface(element, settings, moved.vertices, moved.indices));
    const Vec3d movedCenter = element.center + element.rotation.RotateVector(CubeOffset);
    CHECK(IsOutwardHull(moved, placed.View(), movedCenter));

    // 앞에 있던 배열 뒤에 더한다(index는 더하기 전 정점 수부터).
    const usize before = moved.vertices.Size();
    REQUIRE(ExtractBodyElementSurface(element, settings, moved.vertices, moved.indices));
    CHECK(moved.vertices.Size() == before * 2);
    CHECK(moved.indices[moved.indices.Size() - 1] >= before);
}

TEST(PhysicsElementSurface_CookedMatchesSource) {
    const PhysicsSettings settings;
    SharedPtr<ConvexHullPoints> cube = OffsetCube();
    REQUIRE(cube);
    auto cooked = SharedPtr<CookedShape>::TryMake(DataAllocator(), DataAllocator());
    REQUIRE(cooked);
    REQUIRE(CookConvexShape(cube->points.View(), settings, *cooked.Value()));

    // 점 없이 쿠킹 형상만 있어도 같은 hull이다.
    BodyShapeElement convex;
    convex.kind = BodyGeometryKind::Convex;
    convex.cooked = Move(cooked.Value());
    Surface fromCooked;
    REQUIRE(ExtractBodyElementSurface(convex, settings, fromCooked.vertices, fromCooked.indices));
    CHECK(IsOutwardHull(fromCooked, cube->points.View(), CubeOffset));

    SharedPtr<TriangleMeshData> quad = QuadMesh();
    REQUIRE(quad);
    BodyShapeElement mesh;
    mesh.kind = BodyGeometryKind::TriangleMesh;
    mesh.triangles = quad;
    Surface fromSource;
    REQUIRE(ExtractBodyElementSurface(mesh, settings, fromSource.vertices, fromSource.indices));
    REQUIRE(fromSource.TriangleCount() == 2u);
    CHECK(fromSource.Normal(0).x > 0.0 && fromSource.Normal(1).x > 0.0);

    auto cookedMesh = SharedPtr<CookedShape>::TryMake(DataAllocator(), DataAllocator());
    REQUIRE(cookedMesh);
    REQUIRE(CookTriangleMeshShape(quad->vertices.View(), quad->indices.View(), settings,
                                  *cookedMesh.Value()));
    BodyShapeElement cookedOnly;
    cookedOnly.kind = BodyGeometryKind::TriangleMesh;
    cookedOnly.cooked = Move(cookedMesh.Value());
    Surface restored;
    REQUIRE(ExtractBodyElementSurface(cookedOnly, settings, restored.vertices, restored.indices));
    REQUIRE(restored.TriangleCount() == 2u);
    for (usize triangle = 0; triangle < restored.TriangleCount(); ++triangle) {
        CHECK(restored.Normal(triangle).x > 0.0);
    }

    for (const Vec3d& vertex : restored.vertices) {
        CHECK(HasPoint(quad->vertices.View(), vertex));
    }
}

TEST(PhysicsElementSurface_RejectsOtherKinds) {
    const PhysicsSettings settings;
    Surface surface;
    REQUIRE(surface.vertices.TryPushBack(Vec3d(1.0, 2.0, 3.0)));
    BodyShapeElement box = BodyShapeElement::Box(Vec3d(10.0, 10.0, 10.0));
    Result<void> rejected =
        ExtractBodyElementSurface(box, settings, surface.vertices, surface.indices);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 점이 모자란 convex는 거부하고 배열은 그대로다.
    auto few = SharedPtr<ConvexHullPoints>::TryMake(DataAllocator(), DataAllocator());
    REQUIRE(few);
    REQUIRE(few.Value()->points.TryPushBack(Vec3d(0.0, 0.0, 0.0)));
    BodyShapeElement convex;
    convex.kind = BodyGeometryKind::Convex;
    convex.convex = Move(few.Value());
    Result<void> tooFew =
        ExtractBodyElementSurface(convex, settings, surface.vertices, surface.indices);
    CHECK(!tooFew && tooFew.Error() == ErrorCode::InvalidArgument);
    CHECK(surface.vertices.Size() == 1u && surface.indices.IsEmpty());

    // 정점을 다 더한 뒤 범위 밖 index에서 실패해도 배열은 부르기 전 크기로 돌아간다.
    SharedPtr<TriangleMeshData> broken = QuadMesh();
    REQUIRE(broken);
    broken->indices[broken->indices.Size() - 1] = static_cast<uint32>(broken->vertices.Size());
    BodyShapeElement mesh;
    mesh.kind = BodyGeometryKind::TriangleMesh;
    mesh.triangles = broken;
    Result<void> outOfRange =
        ExtractBodyElementSurface(mesh, settings, surface.vertices, surface.indices);
    CHECK(!outOfRange && outOfRange.Error() == ErrorCode::InvalidArgument);
    CHECK(surface.vertices.Size() == 1u && surface.indices.IsEmpty());
}

TEST(PhysicsElementSurface_MeshPlacement) {
    const PhysicsSettings settings;
    SharedPtr<TriangleMeshData> quad = QuadMesh();
    REQUIRE(quad);
    BodyShapeElement mesh;
    mesh.kind = BodyGeometryKind::TriangleMesh;
    mesh.triangles = quad;
    mesh.center = Vec3d(5.0, -7.0, 11.0);
    auto turn = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), QuarterTurn);
    REQUIRE(turn);
    mesh.rotation = turn.Value();

    // 앞에 있던 배열 뒤에 center·rotation을 적용한 정점과 base를 더한 index가 붙는다.
    Surface surface;
    REQUIRE(surface.vertices.TryPushBack(Vec3d(1.0, 2.0, 3.0)));
    REQUIRE(surface.indices.TryPushBack(0u));
    const usize base = surface.vertices.Size();
    REQUIRE(ExtractBodyElementSurface(mesh, settings, surface.vertices, surface.indices));
    REQUIRE(surface.vertices.Size() == base + quad->vertices.Size());
    REQUIRE(surface.indices.Size() == 1u + quad->indices.Size());
    for (usize i = 0; i < quad->vertices.Size(); ++i) {
        const Vec3d expected = mesh.center + mesh.rotation.RotateVector(quad->vertices[i]);
        CHECK((surface.vertices[base + i] - expected).Length() <= PointTolerance);
    }

    for (usize i = 0; i < quad->indices.Size(); ++i) {
        CHECK(surface.indices[1 + i] == base + quad->indices[i]);
    }
}

TEST(PhysicsElementSurface_RuntimeConvexInEveryBuild) {
    // 실행 중에 만든 볼록체는 쿠킹 형상이 없어도 Release까지 표면이 나온다(navmesh 수집이 쓴다).
    SharedPtr<ConvexHullPoints> cube = OffsetCube();
    REQUIRE(cube);
    Surface surface;
    const PhysicsSettings settings;
    REQUIRE(ExtractBodyElementSurface(BodyShapeElement::RuntimeConvex(cube), settings,
                                      surface.vertices, surface.indices));
    CHECK(surface.indices.Size() == BoxHullTriangles * 3);

    Surface plain;
    Result<void> extracted = ExtractBodyElementSurface(BodyShapeElement::Convex(cube), settings,
                                                       plain.vertices, plain.indices);
#if ROCKS_BUILD_RELEASE
    CHECK(!extracted && extracted.Error() == ErrorCode::Unsupported);
#else
    CHECK(extracted.IsOk());
#endif
}

TEST(PhysicsElementSurface_CookedRules) {
    const PhysicsSettings settings;
    SharedPtr<ConvexHullPoints> cube = OffsetCube();
    REQUIRE(cube);
    auto cooked = SharedPtr<CookedShape>::TryMake(DataAllocator(), DataAllocator());
    REQUIRE(cooked);
    REQUIRE(CookConvexShape(cube->points.View(), settings, *cooked.Value()));

    // 쿠킹 원소는 메시 공간이라 center가 있으면 거부한다.
    BodyShapeElement placed;
    placed.kind = BodyGeometryKind::Convex;
    placed.cooked = cooked.Value();
    placed.center = Vec3d(0.0, 0.0, 1.0);
    Surface surface;
    Result<void> rejected =
        ExtractBodyElementSurface(placed, settings, surface.vertices, surface.indices);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);

    // 잘린 쿠킹 byte는 CorruptData다.
    auto truncated = SharedPtr<CookedShape>::TryMake(DataAllocator(), DataAllocator());
    REQUIRE(truncated);
    truncated.Value()->format = cooked.Value()->format;
    REQUIRE(truncated.Value()->bytes.TryAppend(
        cooked.Value()->bytes.View().Left(cooked.Value()->bytes.Size() / 2)));
    BodyShapeElement corrupt;
    corrupt.kind = BodyGeometryKind::Convex;
    corrupt.cooked = Move(truncated.Value());
    Result<void> damaged =
        ExtractBodyElementSurface(corrupt, settings, surface.vertices, surface.indices);
    CHECK(!damaged && damaged.Error() == ErrorCode::CorruptData);
    CHECK(surface.vertices.IsEmpty() && surface.indices.IsEmpty());
}

} // namespace rocks::test::physics_element_surface_tests_file
