#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Viewport/MeshEdgePicking.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 정적 메시의 변 고르기 시험이다(Docs/Design/MeshEditor 16.6절 4): 가장 가까운 변, 같은 자리의 변,
// 뒤를 보이는 삼각형과 양면 머티리얼, 거리의 한도, 고른 변의 더하기와 넣고 빼기.
namespace mesh_edge_picking_tests_file {

using namespace rocks;
using editor::FindMeshEdges;
using editor::MeshDrawGeometry;
using editor::MeshEdge;
using editor::MeshEdgePickRay;
using editor::MeshEdgeSelection;

namespace {

constexpr float Side = 100.0f;

// +Z에서 앞이 보이는 네모(삼각형 둘)다. 대각선은 (0, 0)–(100, 100)이다.
struct EdgeBench {
    EdgeBench() noexcept : geometry(allocator), found(allocator) {
    }

    // 높이 z에 네모를 더한다. flipped면 앞이 −Z다. seam이면 두 삼각형이 정점을 나누지 않는다.
    bool AddQuad(float z, bool flipped, bool seam = false, uint32 material = 0) noexcept {
        const auto first = static_cast<uint32>(geometry.positions.Size());
        const auto triangle = static_cast<uint32>(geometry.triangles.Size() / 3);
        const Vec3 corners[] = {{0.0f, 0.0f, z}, {Side, 0.0f, z}, {Side, Side, z},
                                {0.0f, Side, z}, {0.0f, 0.0f, z}, {Side, Side, z}};
        uint32 indices[] = {0, 2, 1, 0, 3, 2};
        if (seam) {
            indices[3] = 4;
            indices[5] = 5;
        }

        if (flipped) {
            Swap(indices[1], indices[2]);
            Swap(indices[4], indices[5]);
        }

        for (uint32& index : indices) {
            index += first;
        }

        return geometry.positions.TryAppend(corners).IsOk() &&
               geometry.triangles.TryAppend(indices).IsOk() &&
               geometry.sections
                   .TryPushBack(
                       {.material = material, .firstTriangle = triangle, .triangleCount = 2})
                   .IsOk();
    }

    static void Swap(uint32& left, uint32& right) noexcept {
        const uint32 kept = left;
        left = right;
        right = kept;
    }

    // (x, y)의 위(above)나 아래에서 똑바로 본다.
    static MeshEdgePickRay At(double x, double y, bool above = true,
                              bool perspective = true) noexcept {
        const double z = above ? 500.0 : -500.0;
        return {.ray = {Vec3d(x, y, z), Vec3d(0.0, 0.0, above ? -1.0 : 1.0)},
                .perspective = perspective,
                .eye = Vec3d(x, y, z)};
    }

    bool Find(const MeshEdgePickRay& ray, Span<const bool> twoSided = {}) noexcept {
        return FindMeshEdges(geometry, twoSided, ray, found).IsOk();
    }

    bool Found(Span<const MeshEdge> edges) const noexcept {
        if (found.Size() != edges.Size()) {
            return false;
        }

        for (usize index = 0; index < edges.Size(); ++index) {
            if (!(found[index] == edges[index])) {
                return false;
            }
        }

        return true;
    }

    SystemAllocator allocator;
    MeshDrawGeometry geometry;
    Array<MeshEdge> found;
};

} // namespace

// 가장 가까운 변 하나를 고른다. 두 삼각형이 함께 쓰는 대각선도 하나다.
TEST(EditorMesh_EdgePickNearest) {
    EdgeBench bench;
    REQUIRE(bench.AddQuad(0.0f, false));
    const MeshEdge bottom[] = {{0, 1}};
    const MeshEdge diagonal[] = {{0, 2}};
    const MeshEdge right[] = {{1, 2}};
    REQUIRE(bench.Find(EdgeBench::At(50.0, 3.0)));
    CHECK(bench.Found(bottom));
    REQUIRE(bench.Find(EdgeBench::At(50.0, 51.0)));
    CHECK(bench.Found(diagonal));
    REQUIRE(bench.Find(EdgeBench::At(97.0, 40.0)));
    CHECK(bench.Found(right));
}

// 광선에서 10 cm 안에 있어야 한다. 메시 밖을 눌러도 가까우면 고른다.
TEST(EditorMesh_EdgePickDistance) {
    EdgeBench bench;
    REQUIRE(bench.AddQuad(0.0f, false));
    REQUIRE(bench.Find(EdgeBench::At(50.0, -9.9)));
    CHECK(bench.found.Size() == 1u);
    REQUIRE(bench.Find(EdgeBench::At(50.0, -10.1)));
    CHECK(bench.found.IsEmpty());
    REQUIRE(bench.Find(EdgeBench::At(70.0, 30.0)));
    CHECK(bench.found.IsEmpty());
}

// 이음새에서 자리가 같은 변은 정점 번호가 달라도 함께 고른다.
TEST(EditorMesh_EdgePickSeam) {
    EdgeBench bench;
    REQUIRE(bench.AddQuad(0.0f, false, true));
    REQUIRE(bench.Find(EdgeBench::At(50.0, 50.0)));
    const MeshEdge both[] = {{0, 2}, {4, 5}};
    CHECK(bench.Found(both));
}

// 뒤를 보이는 삼각형의 변은 고르지 않는다. 섹션의 머티리얼이 양면이면 고른다.
TEST(EditorMesh_EdgePickFacing) {
    EdgeBench bench;
    REQUIRE(bench.AddQuad(0.0f, false));
    const bool both[] = {true};
    for (const bool perspective : {true, false}) {
        const MeshEdgePickRay behind = EdgeBench::At(50.0, 0.0, false, perspective);
        REQUIRE(bench.Find(behind));
        CHECK(bench.found.IsEmpty());
        REQUIRE(bench.Find(behind, both));
        CHECK(bench.found.Size() == 1u);
        REQUIRE(bench.Find(EdgeBench::At(50.0, 0.0, true, perspective)));
        CHECK(bench.found.Size() == 1u);
    }
}

// 뒤를 보이는 가까운 변에 막히지 않고 보이는 변을 고른다. 섹션마다 양면을 따로 본다.
TEST(EditorMesh_EdgePickSkipsHiddenNearest) {
    EdgeBench bench;
    REQUIRE(bench.AddQuad(0.0f, true, false, 0) && bench.AddQuad(-20.0f, false, false, 1));
    // 뒤집힌 네모의 변은 광선에서 0 cm, 아래 네모의 변은 5 cm 떨어지게 옮긴다.
    for (usize vertex = 6; vertex < 12; ++vertex) {
        bench.geometry.positions[vertex].y += 5.0f;
    }

    const MeshEdgePickRay ray = EdgeBench::At(50.0, 0.0);
    const MeshEdge lower[] = {{6, 7}};
    const MeshEdge upper[] = {{0, 1}};
    REQUIRE(bench.Find(ray));
    CHECK(bench.Found(lower));
    const bool secondOnly[] = {false, true};
    REQUIRE(bench.Find(ray, secondOnly));
    CHECK(bench.Found(lower));
    const bool firstOnly[] = {true};
    REQUIRE(bench.Find(ray, firstOnly));
    CHECK(bench.Found(upper));
}

// 닫힌 상자를 직교로 위에서 보면 윗변과 아랫변이 겹친다. 보이는 윗변을 고른다. 옆으로 선 면의 변은
// 후보가 아니고, 양면이어도 눈에 가까운 것이 먼저다.
TEST(EditorMesh_EdgePickClosedBoxFromTop) {
    EdgeBench bench;
    // 0–3이 아래, 4–7이 위다. 아랫변이 번호의 앞과 뒤 어느 쪽에 있어도 같다.
    const Vec3 corners[] = {{0.0f, 0.0f, 0.0f}, {Side, 0.0f, 0.0f}, {Side, Side, 0.0f},
                            {0.0f, Side, 0.0f}, {0.0f, 0.0f, Side}, {Side, 0.0f, Side},
                            {Side, Side, Side}, {0.0f, Side, Side}};
    const uint32 indices[] = {4, 6, 5, 4, 7, 6, 0, 1, 2, 0, 2, 3, 0, 5, 1, 0, 4, 5,
                              1, 6, 2, 1, 5, 6, 2, 7, 3, 2, 6, 7, 3, 4, 0, 3, 7, 4};
    REQUIRE(bench.geometry.positions.TryAppend(corners) &&
            bench.geometry.triangles.TryAppend(indices) &&
            bench.geometry.sections.TryPushBack({.triangleCount = 12}));
    const MeshEdge top[] = {{4, 5}};
    const MeshEdgePickRay ray = EdgeBench::At(50.0, 3.0, true, false);
    REQUIRE(bench.Find(ray));
    CHECK(bench.Found(top));
    const bool twoSided[] = {true};
    REQUIRE(bench.Find(ray, twoSided));
    CHECK(bench.Found(top));
    // 아래에서 보면 아랫변이다.
    const MeshEdge bottom[] = {{0, 1}};
    REQUIRE(bench.Find(EdgeBench::At(50.0, 3.0, false, false)));
    CHECK(bench.Found(bottom));
}

// 길이가 없는 변은 후보가 아니다. 같은 자리의 정점을 되풀이한 삼각형 옆에서도 변을 고른다.
TEST(EditorMesh_EdgePickSkipsPoints) {
    EdgeBench bench;
    REQUIRE(bench.AddQuad(0.0f, false));
    const uint32 degenerate[] = {0, 0, 0};
    REQUIRE(bench.geometry.triangles.TryAppend(degenerate));
    bench.geometry.sections[0].triangleCount = 3;
    const MeshEdge bottom[] = {{0, 1}};
    const bool twoSided[] = {true};
    REQUIRE(bench.Find(EdgeBench::At(-1.0, -2.0), twoSided));
    REQUIRE(!bench.found.IsEmpty());
    CHECK(!(bench.found[0].a == bench.found[0].b));
    REQUIRE(bench.Find(EdgeBench::At(1.0, 0.0), twoSided));
    CHECK(bench.Found(bottom));
}

// 앞에 찾은 것은 남지 않고, 메시가 비면 찾지 못한다.
TEST(EditorMesh_EdgePickEmptyMesh) {
    EdgeBench bench;
    REQUIRE(bench.found.TryPushBack({1, 2}));
    REQUIRE(bench.Find(EdgeBench::At(0.0, 0.0)));
    CHECK(bench.found.IsEmpty());
}

// 더하기는 겹치지 않고, 넣고 빼기는 첫 변을 골랐는지로 정한다.
TEST(EditorMesh_EdgeSelection) {
    SystemAllocator allocator;
    MeshEdgeSelection selection(allocator);
    const MeshEdge pair[] = {{0, 1}, {4, 5}};
    const MeshEdge other[] = {{4, 5}, {2, 3}};
    REQUIRE(selection.Add(pair) && selection.Add(pair));
    CHECK(selection.Edges().Size() == 2u && selection.Contains({0, 1}));
    REQUIRE(selection.Toggle(other));
    CHECK(selection.Edges().Size() == 1u && !selection.Contains({4, 5}) &&
          !selection.Contains({2, 3}));
    REQUIRE(selection.Toggle(other));
    CHECK(selection.Edges().Size() == 3u);
    REQUIRE(selection.Toggle({}));
    CHECK(selection.Edges().Size() == 3u);
    selection.Clear();
    CHECK(selection.Edges().IsEmpty());
}

} // namespace mesh_edge_picking_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
