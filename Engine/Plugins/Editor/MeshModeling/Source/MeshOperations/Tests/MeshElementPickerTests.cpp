#include "MeshOperationTestSupport.h"

#include <Base/InitializerList.h>
#include <DynamicMesh/MeshAttributes.h>
#include <MeshOperations/MeshBrushSurface.h>
#include <MeshOperations/MeshElementPicker.h>
#include <MeshOperations/MeshGroupEdges.h>

// 가리킨 요소와 묶음의 경계를 찾는 시험이다(Docs/Design/MeshModeling 7.2절).
namespace mesh_element_picker_tests_file {

using namespace rocks;
using namespace rocks::mesh_operation_test;

namespace {

// 겉이 +Z인 격자를 위에서 본다.
struct PickFixture {
    bool Start(uint32 size) noexcept {
        return BuildFlatGrid(mesh, size) && Rebuild();
    }

    bool Rebuild() noexcept {
        positions.Clear();
        for (uint32 vertex = 0; vertex < mesh.VertexIdLimit(); ++vertex) {
            if (!positions.TryPushBack(mesh.Position(vertex))) {
                return false;
            }
        }

        return surface.Build(mesh, positions.View()).IsOk();
    }

    // 집지 못했거나 오류면 InvalidMeshId다.
    uint32 Pick(MeshElementKind kind, const MeshPickRay& ray) noexcept {
        const auto picked = picker.Pick(mesh, surface, kind, ray, found);
        return picked && !found.IsEmpty() ? found[0] : InvalidMeshId;
    }

    SystemAllocator allocator;
    DynamicMesh mesh{allocator};
    Array<Vec3d> positions{allocator};
    MeshBrushSurface surface{allocator};
    MeshElementPicker picker{allocator};
    Array<uint32> found{allocator};
};

MeshPickRay DownAt(double x, double y) noexcept {
    return {.origin = {x, y, 10.0}, .direction = {0.0, 0.0, -1.0}, .reach = 0.3};
}

// (x, y)를 중심으로 반 폭이 half인 네모 기둥이다. z가 50보다 낮은 쪽이다.
MeshPickVolume BoxAt(double x, double y, double half) noexcept {
    return {{{{1.0, 0.0, 0.0}, x - half},
             {{-1.0, 0.0, 0.0}, -x - half},
             {{0.0, 1.0, 0.0}, y - half},
             {{0.0, -1.0, 0.0}, -y - half},
             {{0.0, 0.0, -1.0}, -50.0}}};
}

} // namespace

TEST(MeshElementPicker_PicksWithinTheReach) {
    PickFixture fixture;
    REQUIRE(fixture.Start(4));
    CHECK(fixture.Pick(MeshElementKind::Vertex, DownAt(2.1, 2.2)) == 12);
    CHECK(fixture.Pick(MeshElementKind::Vertex, DownAt(2.3, 2.2)) == InvalidMeshId);
    CHECK(fixture.Pick(MeshElementKind::Edge, DownAt(2.5, 2.1)) == fixture.mesh.FindEdge(12, 13));
    CHECK(fixture.Pick(MeshElementKind::Triangle, DownAt(2.2, 2.2)) ==
          fixture.mesh.FindTriangle(12, 13, 17));
    for (const MeshElementKind kind :
         {MeshElementKind::Vertex, MeshElementKind::Edge, MeshElementKind::Triangle}) {
        CHECK(fixture.Pick(kind, DownAt(9.0, 9.0)) == InvalidMeshId);
    }
}

TEST(MeshElementPicker_PerspectiveReachGrowsWithDistance) {
    PickFixture fixture;
    REQUIRE(fixture.Start(4));
    MeshPickRay ray = DownAt(2.2, 2.0);
    ray.reach = 0.0;
    ray.slope = 0.03;
    CHECK(fixture.Pick(MeshElementKind::Vertex, ray) == 12);
    ray.origin.z = 5.0;
    CHECK(fixture.Pick(MeshElementKind::Vertex, ray) == InvalidMeshId);
}

// 닿은 정점이 여럿이면 포인터에 가까운 것이다.
TEST(MeshElementPicker_PrefersTheVertexUnderThePointer) {
    PickFixture fixture;
    REQUIRE(fixture.Start(4));
    REQUIRE(fixture.mesh.SetPosition(13, {3.0, 2.0, 0.5}) == MeshEditStatus::Ok);
    REQUIRE(fixture.Rebuild());
    MeshPickRay ray = DownAt(2.1, 2.0);
    ray.reach = 1.5;
    CHECK(fixture.Pick(MeshElementKind::Vertex, ray) == 12);
}

TEST(MeshElementPicker_SkipsHiddenElements) {
    PickFixture fixture;
    REQUIRE(fixture.Start(4));
    DynamicMesh cover(fixture.allocator);
    REQUIRE(BuildFlatGrid(cover, 1));
    for (const uint32 vertex : cover.Vertices()) {
        const Vec3d at = cover.Position(vertex) * 1.4 + Vec3d(1.3, 1.3, 3.0);
        REQUIRE(cover.SetPosition(vertex, at) == MeshEditStatus::Ok);
    }

    MeshAppendOffsets offsets;
    REQUIRE(fixture.mesh.Append(cover, offsets));
    REQUIRE(fixture.Rebuild());
    // 정점 12는 덮개 밑이고 덮개의 정점은 멀다.
    CHECK(fixture.Pick(MeshElementKind::Vertex, DownAt(2.0, 2.0)) == InvalidMeshId);
    CHECK(fixture.Pick(MeshElementKind::Vertex, DownAt(3.0, 3.0)) == 18);
    CHECK(fixture.Pick(MeshElementKind::Triangle, DownAt(1.7, 1.7)) == 32);
}

// 격자를 옆에서 직교로 본다. 모두 겹쳐 선 하나로 보인다.
TEST(MeshElementPicker_FlatViewTakesEverythingInLine) {
    PickFixture fixture;
    REQUIRE(fixture.Start(4));
    const auto across = [](double x) noexcept {
        return MeshPickRay{.origin = {x, -10.0, 0.0}, .direction = {0.0, 1.0, 0.0}, .reach = 0.2};
    };
    // x가 2인 세로줄이다. 앞의 것이 처음이다.
    CHECK(fixture.Pick(MeshElementKind::Vertex, across(2.0)) == 2);
    CHECK(fixture.found.Size() == 5);
    CHECK(fixture.Pick(MeshElementKind::Edge, across(2.0)) == fixture.mesh.FindEdge(2, 7));
    CHECK(fixture.found.Size() == 4);
    // 정점에서 먼 곳이면 면이 모두 한 평면에 든다.
    CHECK(fixture.Pick(MeshElementKind::Triangle, across(2.5)) != InvalidMeshId);
    CHECK(fixture.found.Size() >= 8);
    // 원근이면 하나만 잡는다.
    MeshPickRay narrow = across(2.0);
    narrow.reach = 0.0;
    narrow.slope = 0.02;
    CHECK(fixture.Pick(MeshElementKind::Vertex, narrow) == 2 && fixture.found.Size() == 1);
}

TEST(MeshElementPicker_HitsBackFacesToo) {
    PickFixture fixture;
    REQUIRE(fixture.Start(4));
    const MeshPickRay up{.origin = {2.2, 2.2, -10.0}, .direction = {0.0, 0.0, 1.0}, .reach = 0.3};
    CHECK(fixture.Pick(MeshElementKind::Triangle, up) == fixture.mesh.FindTriangle(12, 13, 17));
    CHECK(fixture.Pick(MeshElementKind::Vertex, up) == 12);
}

TEST(MeshElementPicker_VolumeTakesWhatItTouches) {
    PickFixture fixture;
    REQUIRE(fixture.Start(4));
    const auto pick = [&](MeshElementKind kind, const MeshPickVolume& volume) noexcept {
        return fixture.picker.PickInside(fixture.mesh, fixture.surface, kind, volume, fixture.found)
            .IsOk();
    };
    REQUIRE(pick(MeshElementKind::Vertex, BoxAt(2.0, 2.0, 1.1)));
    CHECK(fixture.found.Size() == 9);
    // 삼각형 안쪽의 작은 네모다. 정점도 모서리도 없다.
    const MeshPickVolume inside = BoxAt(2.2, 2.2, 0.05);
    REQUIRE(pick(MeshElementKind::Vertex, inside));
    CHECK(fixture.found.IsEmpty());
    REQUIRE(pick(MeshElementKind::Edge, inside));
    CHECK(fixture.found.IsEmpty());
    REQUIRE(pick(MeshElementKind::Triangle, inside));
    CHECK(fixture.found.Size() == 1 && fixture.found[0] == fixture.mesh.FindTriangle(12, 13, 17));
    // 모서리의 가운데만 걸친다.
    REQUIRE(pick(MeshElementKind::Edge, BoxAt(2.5, 2.0, 0.1)));
    CHECK(fixture.found.Size() == 1 && fixture.found[0] == fixture.mesh.FindEdge(12, 13));
    // 시점 뒤의 것은 잡지 않는다.
    MeshPickVolume behind = BoxAt(2.0, 2.0, 1.1);
    behind.sides[4].offset = 1.0;
    REQUIRE(pick(MeshElementKind::Triangle, behind));
    CHECK(fixture.found.IsEmpty());
}

// 격자를 네 묶음으로 나눈다. groups는 왼아래, 오른아래, 왼위, 오른위다.
bool DivideGrid(DynamicMesh& mesh, const uint32 (&groups)[4]) noexcept {
    MeshTriangleLayer* const layer = mesh.Attributes().GroupLayer(0);
    for (const uint32 triangle : mesh.Triangles()) {
        const Vec3d center = mesh.TriangleCentroid(triangle);
        const uint32 group = groups[(center.x > 2.0 ? 1 : 0) + (center.y > 2.0 ? 2 : 0)];
        if (layer == nullptr || layer->Set(triangle, group) != MeshEditStatus::Ok) {
            return false;
        }
    }

    return true;
}

TEST(MeshGroupEdges_ListsEdgesBetweenGroups) {
    PickFixture fixture;
    REQUIRE(fixture.Start(4));
    REQUIRE(CollectGroupEdges(fixture.mesh, fixture.found));
    CHECK(fixture.found.IsEmpty());
    REQUIRE(DivideGrid(fixture.mesh, {1, 2, 3, 4}));
    REQUIRE(CollectGroupEdges(fixture.mesh, fixture.found));
    CHECK(fixture.found.Size() == 8);
}

TEST(MeshGroupEdges_LoopCrossesAFourWayCorner) {
    PickFixture fixture;
    REQUIRE(fixture.Start(4));
    REQUIRE(DivideGrid(fixture.mesh, {1, 2, 3, 4}));
    REQUIRE(CollectGroupEdgeLoop(fixture.mesh, fixture.mesh.FindEdge(2, 7), fixture.found));
    REQUIRE(fixture.found.Size() == 4);
    for (const uint32 edge : fixture.found) {
        const MeshIndexPair ends = fixture.mesh.EdgeVertices(edge);
        CHECK(ends[0] % 5 == 2 && ends[1] % 5 == 2);
    }

    // 세 묶음이 만나는 갈림길에서는 멈춘다.
    REQUIRE(DivideGrid(fixture.mesh, {1, 2, 3, 3}));
    REQUIRE(CollectGroupEdgeLoop(fixture.mesh, fixture.mesh.FindEdge(2, 7), fixture.found));
    CHECK(fixture.found.Size() == 2);
}

TEST(MeshGroupEdges_LoopFollowsTheMeshBoundary) {
    PickFixture fixture;
    REQUIRE(fixture.Start(4));
    REQUIRE(DivideGrid(fixture.mesh, {1, 2, 3, 4}));
    REQUIRE(CollectGroupEdgeLoop(fixture.mesh, fixture.mesh.FindEdge(0, 1), fixture.found));
    CHECK(fixture.found.Size() == 16);
    // 묶음 안의 모서리는 고리가 없다.
    REQUIRE(CollectGroupEdgeLoop(fixture.mesh, fixture.mesh.FindEdge(6, 7), fixture.found));
    CHECK(fixture.found.IsEmpty());
    REQUIRE(CollectGroupEdgeLoop(fixture.mesh, InvalidMeshId, fixture.found));
    CHECK(fixture.found.IsEmpty());
}

TEST(MeshGroupEdges_BoundaryLoopStopsWhereTwoRimsMeet) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    for (const Vec3d& at : {Vec3d(0.0, 0.0, 0.0), Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0),
                            Vec3d(-1.0, 0.0, 0.0), Vec3d(0.0, -1.0, 0.0)}) {
        REQUIRE(mesh.AddVertex(at));
    }

    uint32 triangle = InvalidMeshId;
    REQUIRE(mesh.AddTriangle({{0, 1, 2}}, triangle) == MeshEditStatus::Ok);
    REQUIRE(mesh.AddTriangle({{0, 3, 4}}, triangle) == MeshEditStatus::Ok);
    Array<uint32> loop(allocator);
    REQUIRE(CollectGroupEdgeLoop(mesh, mesh.FindEdge(1, 2), loop));
    CHECK(loop.Size() == 3);
}

} // namespace mesh_element_picker_tests_file
