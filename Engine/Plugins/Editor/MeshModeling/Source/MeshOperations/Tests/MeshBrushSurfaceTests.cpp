#include "MeshOperationTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <MeshOperations/MeshBrushSurface.h>

// 붓이 닿는 면과 정점을 찾는 시험이다(Docs/Design/MeshModeling 6.3절).
namespace mesh_brush_surface_tests_file {

using namespace rocks;
using namespace rocks::mesh_operation_test;

namespace {

double DistanceOf(const Array<MeshBrushVertex>& found, uint32 vertex) noexcept {
    for (const MeshBrushVertex& item : found) {
        if (item.vertex == vertex) {
            return item.distance;
        }
    }

    return -1.0;
}

// 격자 하나와 그 자리다.
struct GridFixture {
    bool Start(uint32 size) noexcept {
        return BuildFlatGrid(mesh, size) && ReadPositions() && surface.Build(mesh, At());
    }

    bool ReadPositions() noexcept {
        positions.Clear();
        for (uint32 vertex = 0; vertex < mesh.VertexIdLimit(); ++vertex) {
            if (!positions.TryPushBack(mesh.Position(vertex))) {
                return false;
            }
        }

        return true;
    }

    Span<const Vec3d> At() const noexcept {
        return positions.View();
    }

    SystemAllocator allocator;
    DynamicMesh mesh{allocator};
    Array<Vec3d> positions{allocator};
    MeshBrushSurface surface{allocator};
    Array<MeshBrushVertex> found{allocator};
};

} // namespace

TEST(MeshBrushSurface_TraceHitsOnlyFacesTowardTheRay) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(EnableStandardLayers(mesh));
    REQUIRE(BuildCubeMesh(mesh, 10.0));
    Vec3d low = mesh.Position(0);
    Vec3d high = low;
    Array<Vec3d> positions(allocator);
    for (uint32 vertex = 0; vertex < mesh.VertexIdLimit(); ++vertex) {
        const Vec3d at = mesh.Position(vertex);
        low = Vec3d(math::Min(low.x, at.x), math::Min(low.y, at.y), math::Min(low.z, at.z));
        high = Vec3d(math::Max(high.x, at.x), math::Max(high.y, at.y), math::Max(high.z, at.z));
        REQUIRE(positions.TryPushBack(at));
    }

    MeshBrushSurface surface(allocator);
    REQUIRE(surface.Build(mesh, positions.View()));
    const Vec3d center = (low + high) * 0.5;
    const Vec3d above(center.x + 1.0, center.y + 2.0, high.z + 7.0);
    const auto hit = surface.Trace(above, {0.0, 0.0, -3.0});
    REQUIRE(hit.HasValue());
    CHECK(math::Abs(hit->distance - 7.0) < 1.0e-9);
    CHECK(IsNear(hit->normal, {0.0, 0.0, 1.0}));
    CHECK(IsNear(hit->position, {above.x, above.y, high.z}));

    // 안에서는 모든 면의 뒤를 본다. 빗나가는 것과 반대로 가는 것도 없다.
    CHECK(!surface.Trace(center, {0.0, 0.0, -1.0}).HasValue());
    CHECK(!surface.Trace(above, {0.0, 0.0, 1.0}).HasValue());
    CHECK(!surface.Trace(above, {1.0, 0.0, 0.0}).HasValue());
    CHECK(!surface.Trace(above, {0.0, 0.0, 0.0}).HasValue());
}

TEST(MeshBrushSurface_BallAndSurfaceAgreeOnAPlane) {
    GridFixture fixture;
    REQUIRE(fixture.Start(12));
    const auto hit = fixture.surface.Trace({6.3, 5.8, 10.0}, {0.0, 0.0, -1.0});
    REQUIRE(hit.HasValue());
    REQUIRE(fixture.surface.CollectBall(hit->position, 3.5, fixture.found));
    Array<MeshBrushVertex> walked(fixture.allocator);
    REQUIRE(fixture.surface.CollectSurface(*hit, 3.5, walked));
    CHECK(!walked.IsEmpty());
    CHECK(walked.Size() == fixture.found.Size());
    for (const MeshBrushVertex& item : walked) {
        const double straight = Distance(fixture.positions[item.vertex], hit->position);
        CHECK(math::Abs(item.distance - straight) < 1.0e-6);
        CHECK(math::Abs(DistanceOf(fixture.found, item.vertex) - straight) < 1.0e-9);
    }
}

TEST(MeshBrushSurface_SurfaceWalksAroundAFold) {
    // x = 6에서 접어 두 쪽이 1cm 떨어져 마주 보는 U 모양이다.
    GridFixture fixture;
    REQUIRE(fixture.Start(13));
    for (uint32 vertex = 0; vertex < fixture.positions.Size(); ++vertex) {
        Vec3d& at = fixture.positions[vertex];
        if (at.x >= 7.0) {
            at = Vec3d(13.0 - at.x, at.y, -1.0);
        }
    }

    REQUIRE(fixture.surface.Build(fixture.mesh, fixture.At()));
    const auto hit = fixture.surface.Trace({1.2, 6.3, 10.0}, {0.0, 0.0, -1.0});
    REQUIRE(hit.HasValue());
    const uint32 across = 6 * 14 + 12;
    REQUIRE(fixture.surface.CollectBall(hit->position, 2.0, fixture.found));
    CHECK(DistanceOf(fixture.found, across) >= 0.0);
    REQUIRE(fixture.surface.CollectSurface(*hit, 2.0, fixture.found));
    CHECK(!fixture.found.IsEmpty());
    CHECK(DistanceOf(fixture.found, across) < 0.0);
    CHECK(DistanceOf(fixture.found, 6 * 14 + 1) >= 0.0);
}

TEST(MeshBrushSurface_SurfaceMeasuresAlongACorner) {
    // x = 5에서 아래로 직각으로 꺾은 판이다.
    GridFixture fixture;
    REQUIRE(fixture.Start(10));
    for (Vec3d& at : fixture.positions) {
        if (at.x > 5.0) {
            at = Vec3d(5.0, at.y, 5.0 - at.x);
        }
    }

    REQUIRE(fixture.surface.Build(fixture.mesh, fixture.At()));
    const auto hit = fixture.surface.Trace({3.0, 5.0, 10.0}, {0.0, 0.0, -1.0});
    REQUIRE(hit.HasValue());
    REQUIRE(fixture.surface.CollectSurface(*hit, 5.0, fixture.found));
    // 펼치면 4cm이고 곧게는 그보다 가깝다.
    const uint32 around = 5 * 11 + 7;
    const double distance = DistanceOf(fixture.found, around);
    CHECK(distance > 3.0);
    CHECK(distance < 5.0);
}

TEST(MeshBrushSurface_MovedTreeMatchesARebuiltOne) {
    for (const uint32 size : {1u, 40u}) {
        GridFixture fixture;
        REQUIRE(fixture.Start(20));
        Array<uint32> moved(fixture.allocator);
        for (uint32 index = 0; index < size; ++index) {
            const uint32 vertex = 210 + index;
            fixture.positions[vertex] += Vec3d(0.2, -0.1, 4.0 + 0.1 * index);
            REQUIRE(moved.TryPushBack(vertex));
        }

        fixture.surface.Move(moved.View(), fixture.At());
        MeshBrushSurface rebuilt(fixture.allocator);
        REQUIRE(rebuilt.Build(fixture.mesh, fixture.At()));
        Array<MeshBrushVertex> expected(fixture.allocator);
        for (uint32 step = 0; step < 60; ++step) {
            const Vec3d from(0.31 * step + 0.17, 9.713 + 0.01 * step, 20.0);
            const auto hit = fixture.surface.Trace(from, {0.0, 0.0, -1.0});
            const auto wanted = rebuilt.Trace(from, {0.0, 0.0, -1.0});
            REQUIRE(hit.HasValue() == wanted.HasValue());
            if (!hit.HasValue()) {
                continue;
            }

            CHECK(hit->triangle == wanted->triangle);
            REQUIRE(fixture.surface.CollectBall(hit->position, 2.5, fixture.found));
            REQUIRE(rebuilt.CollectBall(hit->position, 2.5, expected));
            CHECK(fixture.found.Size() == expected.Size());
        }
    }
}

TEST(MeshBrushSurface_StrengthFallsToTheEdge) {
    // 0이면 가장자리까지 1이다.
    CHECK(BrushStrengthAt(0.0, 10.0, 0.0) == 1.0);
    CHECK(BrushStrengthAt(9.9, 10.0, 0.0) == 1.0);
    CHECK(BrushStrengthAt(10.1, 10.0, 0.0) == 0.0);
    // 0.5면 반까지 1이고 거기서 줄어든다.
    CHECK(BrushStrengthAt(5.0, 10.0, 0.5) == 1.0);
    CHECK(math::Abs(BrushStrengthAt(7.5, 10.0, 0.5) - 0.421875) < 1.0e-12);
    CHECK(BrushStrengthAt(10.0, 10.0, 0.5) == 0.0);
    CHECK(BrushStrengthAt(0.0, 10.0, 1.0) == 1.0);
    CHECK(math::Abs(BrushStrengthAt(5.0, 10.0, 1.0) - 0.421875) < 1.0e-12);
}

TEST(MeshBrushSurface_AcceptsAnEmptyMesh) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    MeshBrushSurface surface(allocator);
    REQUIRE(surface.Build(mesh, {}));
    CHECK(!surface.Trace({0.0, 0.0, 0.0}, {1.0, 0.0, 0.0}).HasValue());
    Array<MeshBrushVertex> found(allocator);
    REQUIRE(surface.CollectBall({0.0, 0.0, 0.0}, 5.0, found));
    REQUIRE(surface.CollectSurface(MeshBrushHit{}, 5.0, found));
    CHECK(found.IsEmpty());
    const Vec3d extra[] = {{0.0, 0.0, 0.0}};
    CHECK(surface.Build(mesh, extra).Error() == ErrorCode::InvalidArgument);
}

} // namespace mesh_brush_surface_tests_file
