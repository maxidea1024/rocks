// CheckMesh가 어긋난 메시를 찾는 시험이다(Docs/Design/DynamicMesh 5.3.1절).
#include "../Private/DynamicMeshAccess.h"
#include "DynamicMeshTestSupport.h"

#include <DynamicMesh/DynamicMeshCheck.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_check_tests_file {

using namespace rocks::dynamic_mesh_test;
using MeshAccess = rocks::detail::DynamicMeshAccess;

// 격자 하나를 break로 망가뜨리면 rule이 나오는지다. element가 InvalidMeshId면 번호는 보지 않는다.
template <typename Break>
void CheckBroken(MeshCheckRule rule, uint32 element, Break&& breakMesh) noexcept {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    REQUIRE(IsSound(mesh));
    breakMesh(mesh);
    MeshCheckIssue issue;
    auto checked = CheckMesh(mesh, MeshCheckOptions{}, issue);
    REQUIRE(checked);
    CHECK(!checked.Value() && issue.rule == rule);
    CHECK(element == InvalidMeshId || issue.element == element);
}

TEST(DynamicMeshCheck_FindsBrokenLinks) {
    CheckBroken(MeshCheckRule::TriangleVertices, 3, [](DynamicMesh& mesh) noexcept {
        MeshAccess::Triangles(mesh)[3].vertices[1] = 99;
    });
    CheckBroken(MeshCheckRule::TriangleVertices, 3, [](DynamicMesh& mesh) noexcept {
        auto& triangle = MeshAccess::Triangles(mesh)[3];
        triangle.vertices[1] = triangle.vertices[0];
    });
    CheckBroken(MeshCheckRule::TriangleEdges, 2,
                [](DynamicMesh& mesh) noexcept { MeshAccess::Triangles(mesh)[2].edges[0] = 99; });
    CheckBroken(MeshCheckRule::TriangleEdges, 2, [](DynamicMesh& mesh) noexcept {
        auto& triangle = MeshAccess::Triangles(mesh)[2];
        triangle.edges[0] = triangle.edges[1];
    });
    CheckBroken(MeshCheckRule::EdgeVertices, 1, [](DynamicMesh& mesh) noexcept {
        auto& edge = MeshAccess::Edges(mesh)[1];
        const uint32 first = edge.vertices[0];
        edge.vertices[0] = edge.vertices[1];
        edge.vertices[1] = first;
    });
    CheckBroken(MeshCheckRule::EdgeTriangles, 1, [](DynamicMesh& mesh) noexcept {
        auto& edge = MeshAccess::Edges(mesh)[1];
        edge.triangles[1] = edge.triangles[0];
    });
    CheckBroken(MeshCheckRule::EdgeTriangles, InvalidMeshId, [](DynamicMesh& mesh) noexcept {
        // 경계 모서리가 상관없는 삼각형을 둘째로 가리킨다.
        MeshAccess::Edges(mesh)[mesh.FindEdge(0, 1)].triangles[1] = 7;
    });
}

TEST(DynamicMeshCheck_FindsBrokenRings) {
    CheckBroken(MeshCheckRule::EdgeRing, 4,
                [](DynamicMesh& mesh) noexcept { ++MeshAccess::Vertices(mesh)[4].edgeCount; });
    CheckBroken(MeshCheckRule::EdgeRing, 4,
                [](DynamicMesh& mesh) noexcept { --MeshAccess::Vertices(mesh)[4].edgeCount; });
    CheckBroken(MeshCheckRule::EdgeRing, 4, [](DynamicMesh& mesh) noexcept {
        MeshAccess::Vertices(mesh)[4].firstEdge = InvalidMeshId;
    });
    CheckBroken(MeshCheckRule::EdgeRing, 4, [](DynamicMesh& mesh) noexcept {
        auto& edge = MeshAccess::Edges(mesh)[MeshAccess::Vertices(mesh)[4].firstEdge];
        edge.previous[edge.vertices[0] == 4 ? 0 : 1] = 99;
    });
    // 고리에서 모서리 하나를 깨끗이 뺀다. 고리만 보면 맞다.
    CheckBroken(MeshCheckRule::EdgeRing, 4, [](DynamicMesh& mesh) noexcept {
        auto& edges = MeshAccess::Edges(mesh);
        auto& vertex = MeshAccess::Vertices(mesh)[4];
        const auto side = [&](uint32 edge) noexcept {
            return edges[edge].vertices[0] == 4 ? 0 : 1;
        };
        const uint32 first = vertex.firstEdge;
        const uint32 next = edges[first].next[side(first)];
        const uint32 previous = edges[first].previous[side(first)];
        edges[next].previous[side(next)] = previous;
        edges[previous].next[side(previous)] = next;
        vertex.firstEdge = next;
        --vertex.edgeCount;
    });
    // 둘째 정점의 고리에서 빠진 것도 찾는다. 정점 0의 모서리에서는 상대가 늘 둘째다.
    CheckBroken(MeshCheckRule::EdgeRing, 1, [](DynamicMesh& mesh) noexcept {
        auto& edges = MeshAccess::Edges(mesh);
        const uint32 edge = mesh.FindEdge(0, 1);
        const auto side = [&](uint32 other) noexcept {
            return edges[other].vertices[0] == 1 ? 0 : 1;
        };
        REQUIRE(side(edge) == 1);
        const uint32 next = edges[edge].next[1];
        const uint32 previous = edges[edge].previous[1];
        edges[next].previous[side(next)] = previous;
        edges[previous].next[side(previous)] = next;
        MeshAccess::Vertices(mesh)[1].firstEdge = next;
        --MeshAccess::Vertices(mesh)[1].edgeCount;
    });
    CheckBroken(MeshCheckRule::TriangleCount, 4,
                [](DynamicMesh& mesh) noexcept { ++MeshAccess::Vertices(mesh)[4].triangleCount; });
    CheckBroken(MeshCheckRule::Position, 4, [](DynamicMesh& mesh) noexcept {
        MeshAccess::Vertices(mesh)[4].position.y = platform::PlatformMath::Infinity<double>();
    });
}

TEST(DynamicMeshCheck_FindsBrokenLayers) {
    const auto check = [](MeshCheckRule rule, uint32 element, auto&& breakLayer) noexcept {
        CheckBroken(rule, element, [&](DynamicMesh& mesh) noexcept {
            REQUIRE(mesh.Attributes().EnableColors());
            MeshColorOverlay& colors = *mesh.Attributes().Colors();
            REQUIRE(colors.CreatePerVertex());
            REQUIRE(IsSound(mesh));
            breakLayer(mesh, colors);
        });
    };
    check(MeshCheckRule::LayerElements, 4, [](DynamicMesh&, MeshColorOverlay& colors) noexcept {
        ++MeshAccess::Elements(colors)[4].useCount;
    });
    check(MeshCheckRule::LayerElements, 9, [](DynamicMesh&, MeshColorOverlay& colors) noexcept {
        const auto added = colors.AddElement(Vec4(0, 0, 0, 0));
        REQUIRE(added && added.Value() == 9);
        MeshAccess::Elements(colors)[9].vertex = 0;
    });
    check(MeshCheckRule::LayerCorners, 3, [](DynamicMesh&, MeshColorOverlay& colors) noexcept {
        MeshIndexTriple corners = colors.TriangleElements(3);
        corners[1] = InvalidMeshId;
        MeshAccess::Corners(colors).Set(3, corners);
    });
    check(MeshCheckRule::LayerCorners, 3, [](DynamicMesh&, MeshColorOverlay& colors) noexcept {
        MeshIndexTriple corners = colors.TriangleElements(3);
        const uint32 first = corners[0];
        corners[0] = corners[1];
        corners[1] = first;
        MeshAccess::Corners(colors).Set(3, corners);
    });
    check(MeshCheckRule::LayerCorners, 3, [](DynamicMesh& mesh, MeshColorOverlay& colors) noexcept {
        const MeshIndexTriple corners = colors.TriangleElements(3);
        REQUIRE(mesh.RemoveTriangle(3) == MeshEditStatus::Ok);
        MeshAccess::Corners(colors).Set(3, corners);
    });
    // 삼각형의 끝 번호 밖에 남은 값이다.
    check(MeshCheckRule::LayerCorners, 8, [](DynamicMesh& mesh, MeshColorOverlay& colors) noexcept {
        REQUIRE(mesh.TriangleIdLimit() == 8 && mesh.Reserve(20, 20));
        MeshAccess::Corners(colors).Set(8, colors.TriangleElements(3));
    });
}

// 두 모서리가 같은 두 정점을 잇는다. 고리와 개수는 모두 맞는다.
TEST(DynamicMeshCheck_FindsDuplicateEdges) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    for (uint32 point = 0; point < 5; ++point) {
        (void)AddPoint(mesh, point, point * point, 0);
    }

    const uint32 first = AddFace(mesh, 0, 1, 2);
    const uint32 second = AddFace(mesh, 0, 3, 4);
    // 정점 3을 정점 1로 바꾸고 두 고리를 잇는다.
    const uint32 ring[4] = {mesh.TriangleEdges(first)[0], mesh.TriangleEdges(first)[1],
                            mesh.TriangleEdges(second)[0], mesh.TriangleEdges(second)[1]};
    auto& edges = MeshAccess::Edges(mesh);
    edges[ring[2]].vertices[1] = 1;
    edges[ring[3]].vertices[0] = 1;
    for (uint32 slot = 0; slot < 4; ++slot) {
        auto& edge = edges[ring[slot]];
        const uint32 side = edge.vertices[0] == 1 ? 0 : 1;
        edge.next[side] = ring[(slot + 1) % 4];
        edge.previous[side] = ring[(slot + 3) % 4];
    }

    auto& vertices = MeshAccess::Vertices(mesh);
    vertices[1].edgeCount = 4;
    vertices[1].triangleCount = 2;
    MeshAccess::Triangles(mesh)[second].vertices[1] = 1;
    REQUIRE(vertices.TryRemoveAt(3));
    MeshCheckIssue issue;
    auto checked = CheckMesh(mesh, MeshCheckOptions{}, issue);
    REQUIRE(checked);
    CHECK(!checked.Value() && issue.rule == MeshCheckRule::DuplicateEdge);
    // 고리에서 나중에 만난 쪽이다.
    CHECK(issue.element == ring[0] || issue.element == ring[2]);
}

TEST(DynamicMeshCheck_OptionsRefuseAllowedShapes) {
    SystemAllocator allocator;
    MeshCheckIssue issue;
    MeshCheckOptions options;
    options.allowBowties = false;
    options.allowOppositeOrientation = false;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    auto clean = CheckMesh(mesh, options, issue);
    REQUIRE(clean);
    CHECK(clean.Value() && issue.element == InvalidMeshId);

    REQUIRE(mesh.ReverseTriangle(0) == MeshEditStatus::Ok);
    auto reversed = CheckMesh(mesh, options, issue);
    REQUIRE(reversed);
    CHECK(!reversed.Value() && issue.rule == MeshCheckRule::Orientation);
    CHECK(mesh.EdgeTriangles(issue.element).Contains(0));
    CHECK(IsSound(mesh));

    REQUIRE(mesh.ReverseTriangle(0) == MeshEditStatus::Ok);
    (void)AddFace(mesh, 0, AddPoint(mesh, 0, -1, 0), AddPoint(mesh, -1, 0, 0));
    auto bowtie = CheckMesh(mesh, options, issue);
    REQUIRE(bowtie);
    CHECK(!bowtie.Value() && issue.rule == MeshCheckRule::Bowtie && issue.element == 0);
    CHECK(IsSound(mesh));
}

TEST(DynamicMeshCheck_ReportsOutOfMemory) {
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    for (uint32 attempt = 1; attempt <= 2; ++attempt) {
        MeshCheckIssue issue;
        allocator.FailOnAttempt(attempt);
        const auto checked = CheckMesh(mesh, MeshCheckOptions{}, issue);
        allocator.DisableFailure();
        CHECK(!checked && checked.Error() == ErrorCode::OutOfMemory);
        CHECK(issue.rule == MeshCheckRule::None);
    }
}

} // namespace dynamic_mesh_check_tests_file
