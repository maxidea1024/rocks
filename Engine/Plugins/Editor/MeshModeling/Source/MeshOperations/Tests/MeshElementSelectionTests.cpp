#include "MeshOperationTestSupport.h"

#include <Base/InitializerList.h>
#include <MeshOperations/MeshElementSelection.h>

// 고른 요소를 합치고 넓히고 바꾸는 시험이다(Docs/Design/MeshModeling 7.2–7.3절).
namespace mesh_element_selection_tests_file {

using namespace rocks;
using namespace rocks::mesh_operation_test;

namespace {

bool Holds(const MeshElementSelection& selection, std::initializer_list<uint32> ids) noexcept {
    if (selection.Ids().Size() != ids.size()) {
        return false;
    }

    usize index = 0;
    for (const uint32 id : ids) {
        if (selection.Ids()[index++] != id) {
            return false;
        }
    }

    return true;
}

Result<void> Pick(MeshElementSelection& selection, MeshSelectionAction action, MeshElementKind kind,
                  std::initializer_list<uint32> ids) noexcept {
    return selection.Combine(action, kind, Span<const uint32>(ids.begin(), ids.size()));
}

// 정점 5×5인 격자에서 가운데 정점이다.
constexpr uint32 Center = 12;

} // namespace

TEST(MeshElementSelection_CombinesPicksByAction) {
    SystemAllocator allocator;
    MeshElementSelection selection(allocator);
    REQUIRE(Pick(selection, MeshSelectionAction::Replace, MeshElementKind::Vertex, {7, 3, 7}));
    CHECK(Holds(selection, {3, 7}));
    REQUIRE(Pick(selection, MeshSelectionAction::Add, MeshElementKind::Vertex, {5, 3}));
    CHECK(Holds(selection, {3, 5, 7}));
    REQUIRE(Pick(selection, MeshSelectionAction::Remove, MeshElementKind::Vertex, {3, 9}));
    CHECK(Holds(selection, {5, 7}));
    REQUIRE(Pick(selection, MeshSelectionAction::Toggle, MeshElementKind::Vertex, {7, 9}));
    CHECK(Holds(selection, {5, 9}));
    CHECK(selection.Contains(MeshElementKind::Vertex, 9));
    CHECK(!selection.Contains(MeshElementKind::Edge, 9));
    CHECK(!selection.Contains(MeshElementKind::Vertex, 7));
}

TEST(MeshElementSelection_RefusesToMixKinds) {
    SystemAllocator allocator;
    MeshElementSelection selection(allocator);
    REQUIRE(Pick(selection, MeshSelectionAction::Add, MeshElementKind::Edge, {1}));
    const auto mixed = Pick(selection, MeshSelectionAction::Add, MeshElementKind::Vertex, {2});
    CHECK(!mixed && mixed.Error() == ErrorCode::InvalidArgument);
    CHECK(selection.Kind() == MeshElementKind::Edge && Holds(selection, {1}));
    REQUIRE(Pick(selection, MeshSelectionAction::Replace, MeshElementKind::Vertex, {2}));
    CHECK(selection.Kind() == MeshElementKind::Vertex && Holds(selection, {2}));
    selection.Clear();
    REQUIRE(Pick(selection, MeshSelectionAction::Toggle, MeshElementKind::Triangle, {4}));
    CHECK(selection.Kind() == MeshElementKind::Triangle && Holds(selection, {4}));
}

TEST(MeshElementSelection_EqualsIgnoresTheKindWhenEmpty) {
    SystemAllocator allocator;
    MeshElementSelection left(allocator);
    MeshElementSelection right(allocator);
    REQUIRE(left.Set(MeshElementKind::Edge, {}));
    CHECK(left.Equals(right));
    REQUIRE(Pick(left, MeshSelectionAction::Replace, MeshElementKind::Edge, {1}));
    REQUIRE(Pick(right, MeshSelectionAction::Replace, MeshElementKind::Vertex, {1}));
    CHECK(!left.Equals(right));
    REQUIRE(right.CopyFrom(left));
    CHECK(left.Equals(right));
}

// 격자의 대각선은 (x + 1, y)와 (x, y + 1)을 잇는다. 그래서 정점 12의 이웃은 7, 8, 11, 13, 16,
// 17이다.
TEST(MeshElementSelection_GrowsAndShrinksVertices) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildFlatGrid(mesh, 4));
    MeshElementSelection selection(allocator);
    REQUIRE(Pick(selection, MeshSelectionAction::Replace, MeshElementKind::Vertex, {Center}));
    REQUIRE(selection.Grow(mesh));
    CHECK(Holds(selection, {7, 8, 11, 12, 13, 16, 17}));
    REQUIRE(selection.Shrink(mesh));
    CHECK(Holds(selection, {Center}));
    REQUIRE(selection.Shrink(mesh));
    CHECK(selection.IsEmpty());
}

// 메시의 가장자리도 경계다(UE).
TEST(MeshElementSelection_ShrinkTreatsTheMeshEdgeAsBorder) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildFlatGrid(mesh, 4));
    MeshElementSelection selection(allocator);
    REQUIRE(Pick(selection, MeshSelectionAction::Replace, MeshElementKind::Vertex, {0}));
    REQUIRE(selection.Flood(mesh));
    CHECK(selection.Ids().Size() == 25);
    REQUIRE(selection.Shrink(mesh));
    CHECK(Holds(selection, {6, 7, 8, 11, 12, 13, 16, 17, 18}));
}

TEST(MeshElementSelection_GrowsAndShrinksTriangles) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildFlatGrid(mesh, 6));
    MeshElementSelection selection(allocator);
    REQUIRE(Pick(selection, MeshSelectionAction::Replace, MeshElementKind::Triangle, {28}));
    REQUIRE(selection.Grow(mesh));
    // 안쪽 삼각형의 세 정점에 붙은 면은 모두 13개다.
    CHECK(selection.Ids().Size() == 13);
    CHECK(selection.Contains(MeshElementKind::Triangle, 28));
    REQUIRE(selection.Shrink(mesh));
    CHECK(Holds(selection, {28}));
}

TEST(MeshElementSelection_GrowsEdgesAroundTheirEnds) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildFlatGrid(mesh, 4));
    const uint32 edge = mesh.FindEdge(Center, Center + 1);
    REQUIRE(edge != InvalidMeshId);
    MeshElementSelection selection(allocator);
    REQUIRE(Pick(selection, MeshSelectionAction::Replace, MeshElementKind::Edge, {edge}));
    REQUIRE(selection.Grow(mesh));
    CHECK(selection.Ids().Size() == 11);
    REQUIRE(selection.Shrink(mesh));
    CHECK(Holds(selection, {edge}));
}

TEST(MeshElementSelection_FloodStaysOnItsPiece) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    DynamicMesh other(allocator);
    REQUIRE(BuildFlatGrid(mesh, 2));
    REQUIRE(BuildFlatGrid(other, 1));
    MeshAppendOffsets offsets;
    REQUIRE(mesh.Append(other, offsets));
    for (const MeshElementKind kind :
         {MeshElementKind::Vertex, MeshElementKind::Edge, MeshElementKind::Triangle}) {
        MeshElementSelection selection(allocator);
        REQUIRE(Pick(selection, MeshSelectionAction::Replace, kind, {0}));
        REQUIRE(selection.Flood(mesh));
        const usize expected = kind == MeshElementKind::Vertex ? 9
                               : kind == MeshElementKind::Edge ? 16
                                                               : 8;
        CHECK(selection.Ids().Size() == expected);
    }
}

TEST(MeshElementSelection_BorderLeavesOutInnerVertices) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildFlatGrid(mesh, 4));
    MeshElementSelection selection(allocator);
    REQUIRE(Pick(selection, MeshSelectionAction::Replace, MeshElementKind::Vertex, {Center}));
    REQUIRE(selection.Grow(mesh));
    REQUIRE(selection.Convert(mesh, MeshElementKind::Triangle));
    CHECK(selection.Ids().Size() == 6);
    Array<uint32> border(allocator);
    REQUIRE(selection.CollectBorder(mesh, border));
    MeshElementSelection vertices(allocator);
    REQUIRE(vertices.Set(MeshElementKind::Vertex, border.View()));
    CHECK(Holds(vertices, {7, 8, 11, 13, 16, 17}));
}

TEST(MeshElementSelection_ConvertsOnlyWholeElements) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildFlatGrid(mesh, 4));
    const uint32 triangle = mesh.FindTriangle(6, 7, 11);
    REQUIRE(triangle != InvalidMeshId);
    MeshElementSelection selection(allocator);
    REQUIRE(Pick(selection, MeshSelectionAction::Replace, MeshElementKind::Triangle, {triangle}));
    REQUIRE(selection.Convert(mesh, MeshElementKind::Vertex));
    CHECK(Holds(selection, {6, 7, 11}));
    REQUIRE(selection.Convert(mesh, MeshElementKind::Edge));
    CHECK(selection.Kind() == MeshElementKind::Edge && selection.Ids().Size() == 3);
    REQUIRE(selection.Convert(mesh, MeshElementKind::Triangle));
    CHECK(Holds(selection, {triangle}));
    REQUIRE(Pick(selection, MeshSelectionAction::Replace, MeshElementKind::Vertex, {6, 7, 24}));
    REQUIRE(selection.Convert(mesh, MeshElementKind::Edge));
    CHECK(Holds(selection, {mesh.FindEdge(6, 7)}));
    REQUIRE(selection.Convert(mesh, MeshElementKind::Triangle));
    CHECK(selection.IsEmpty());
}

} // namespace mesh_element_selection_tests_file
