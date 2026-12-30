// 메시를 고칠 때 속성이 함께 바뀌는 시험이다(Docs/Design/DynamicMesh 5.5.1절).
#include "DynamicMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_seam_tests_file {

using namespace rocks::dynamic_mesh_test;

constexpr double Tolerance = 1.0e-4;

// 위치에서 바로 정해지는 UV다. 비율대로 섞으면 섞은 위치의 값과 같다.
Vec2 Expected(const Vec3d& position) noexcept {
    return Vec2(static_cast<float>(position.x * 2.0 + position.z),
                static_cast<float>(position.y - position.x * 0.5));
}

bool IsClose(const Vec2& left, const Vec2& right) noexcept {
    return math::Abs(left.x - right.x) < Tolerance && math::Abs(left.y - right.y) < Tolerance;
}

void FillFromPositions(const DynamicMesh& mesh, MeshUvOverlay& uv) noexcept {
    for (const uint32 element : uv.Elements()) {
        const Vec3d& position = mesh.Position(uv.ElementVertex(element));
        CHECK(uv.SetValue(element, Expected(position)) == MeshEditStatus::Ok);
    }
}

// 값이 있는 코너가 모두 위치에서 정한 값과 같은지다.
bool FollowsPositions(const DynamicMesh& mesh, const MeshUvOverlay& uv) noexcept {
    for (const uint32 element : uv.Elements()) {
        const uint32 vertex = uv.ElementVertex(element);
        if (vertex != InvalidMeshId &&
            !IsClose(uv.GetValue(element), Expected(mesh.Position(vertex)))) {
            return false;
        }
    }

    return true;
}

// 두 칸 격자다. 칸 사이(정점 1–4)에 이음매가 있고, 오른쪽 값은 왼쪽보다 10 크다.
MeshUvOverlay& BuildSeamed(DynamicMesh& mesh) noexcept {
    BuildGrid(mesh, 2, 1);
    CHECK(mesh.Attributes().SetUvLayerCount(1));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    CHECK(uv.CreateFromPredicate([&](uint32, uint32 first, uint32 second) noexcept {
        return (mesh.TriangleCentroid(first).x < 1.0) == (mesh.TriangleCentroid(second).x < 1.0);
    }));
    FillFromPositions(mesh, uv);
    for (const uint32 triangle : mesh.Triangles()) {
        if (mesh.TriangleCentroid(triangle).x > 1.0) {
            for (const uint32 vertex : mesh.TriangleVertices(triangle).ids) {
                const Vec2 value = Expected(mesh.Position(vertex));
                CHECK(uv.SetValue(uv.ElementAt(triangle, vertex), Vec2(value.x + 10, value.y)) ==
                      MeshEditStatus::Ok);
            }
        }
    }

    return uv;
}

TEST(DynamicMeshSeam_SplitInterpolatesEachSide) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    MeshUvOverlay& uv = BuildSeamed(mesh);
    const uint32 edge = mesh.FindEdge(1, 4);
    REQUIRE(uv.IsSeamEdge(edge) && !uv.IsSeamEndEdge(edge));
    MeshEdgeSplit split;
    REQUIRE(mesh.SplitEdge(edge, 0.25, split) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh));
    const Vec2 middle = Expected(mesh.Position(split.newVertex));
    Array<uint32> elements(allocator);
    REQUIRE(uv.VertexElements(split.newVertex, elements));
    CHECK(elements.Size() == 2);
    for (const MeshIndexPair& triangles : {split.triangles, split.newTriangles}) {
        for (const uint32 triangle : triangles.ids) {
            const float shift = mesh.TriangleCentroid(triangle).x > 1.0 ? 10.0f : 0.0f;
            const Vec2 value = uv.GetValue(uv.ElementAt(triangle, split.newVertex));
            CHECK(IsClose(value, Vec2(middle.x + shift, middle.y)));
        }
    }

    // 나눈 두 조각 사이의 모서리는 이음매가 아니다.
    for (const uint32 spoke : split.newSpokes.ids) {
        CHECK(!uv.IsSeamEdge(spoke));
    }

    CHECK(uv.IsSeamEdge(split.edge) && uv.IsSeamEdge(split.newEdge));
}

TEST(DynamicMeshSeam_SplitAcrossMissingValues) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    MeshUvOverlay& uv = BuildSeamed(mesh);
    const uint32 edge = mesh.FindEdge(1, 4);
    const MeshIndexPair sides = mesh.EdgeTriangles(edge);
    for (uint32 side = 0; side < 2; ++side) {
        DynamicMesh copy(allocator);
        REQUIRE(copy.CopyFrom(mesh));
        MeshUvOverlay& layer = *copy.Attributes().UvLayer(0);
        REQUIRE(layer.UnsetTriangle(sides[side]) == MeshEditStatus::Ok);
        MeshEdgeSplit split;
        REQUIRE(copy.SplitEdge(edge, 0.5, split) == MeshEditStatus::Ok);
        CHECK(IsSound(copy));
        CHECK(!layer.IsTriangleSet(split.triangles[side]));
        CHECK(!layer.IsTriangleSet(split.newTriangles[side]));
        CHECK(layer.IsTriangleSet(split.newTriangles[1 - side]));
        CHECK(layer.ElementAt(split.triangles[1 - side], split.newVertex) != InvalidMeshId);
    }

    CHECK(uv.IsSeamEdge(edge));
}

TEST(DynamicMeshSeam_FlipNeedsSharedValues) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    MeshUvOverlay& uv = BuildSeamed(mesh);
    MeshEdgeFlip flip;
    const uint64 version = mesh.TopologyVersion();
    CHECK(mesh.FlipEdge(mesh.FindEdge(1, 4), flip) == MeshEditStatus::AttributeSeam);
    CHECK(mesh.TopologyVersion() == version && flip.edge == InvalidMeshId);
    const uint32 inner = mesh.FindEdge(1, 3);
    REQUIRE(mesh.FlipEdge(inner, flip) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && FollowsPositions(mesh, uv) == false);
    for (const uint32 triangle : flip.triangles.ids) {
        for (const uint32 vertex : mesh.TriangleVertices(triangle).ids) {
            CHECK(IsClose(uv.GetValue(uv.ElementAt(triangle, vertex)),
                          Expected(mesh.Position(vertex))));
        }
    }

    // 한쪽에만 값이 있으면 거부하고, 양쪽에 없으면 돌린다.
    REQUIRE(uv.UnsetTriangle(flip.triangles[0]) == MeshEditStatus::Ok);
    MeshEdgeFlip again;
    CHECK(mesh.FlipEdge(inner, again) == MeshEditStatus::AttributeSeam);
    REQUIRE(uv.UnsetTriangle(flip.triangles[1]) == MeshEditStatus::Ok);
    CHECK(mesh.FlipEdge(inner, again) == MeshEditStatus::Ok && IsSound(mesh));
}

TEST(DynamicMeshSeam_CollapseAlongTheSeam) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    // 이음매 1-4-7을 따라 접는다. 가운데 정점 4가 1로 들어간다.
    BuildGrid(mesh, 2, 2);
    REQUIRE(mesh.Attributes().SetUvLayerCount(1));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    const auto isLeft = [&](uint32 triangle) noexcept {
        return mesh.TriangleCentroid(triangle).x < 1.0;
    };
    REQUIRE(uv.CreateFromPredicate([&](uint32, uint32 first, uint32 second) noexcept {
        return isLeft(first) == isLeft(second);
    }));
    FillFromPositions(mesh, uv);
    for (const uint32 element : uv.Elements()) {
        for (const uint32 triangle : mesh.VertexTriangles(uv.ElementVertex(element))) {
            if (uv.TriangleElements(triangle).Contains(element) && !isLeft(triangle)) {
                const Vec2 value = Expected(mesh.Position(uv.ElementVertex(element)));
                REQUIRE(uv.SetValue(element, Vec2(value.x + 10, value.y)) == MeshEditStatus::Ok);
            }
        }
    }

    MeshEdgeCollapse collapse;
    REQUIRE(mesh.CollapseEdge(1, 4, 0.25, MeshCollapseOptions{}, collapse) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh));
    Array<uint32> elements(allocator);
    REQUIRE(uv.VertexElements(1, elements));
    CHECK(elements.Size() == 2);
    for (const uint32 triangle : mesh.VertexTriangles(1)) {
        const Vec2 value = Expected(mesh.Position(1));
        const float shift = isLeft(triangle) ? 0.0f : 10.0f;
        CHECK(IsClose(uv.GetValue(uv.ElementAt(triangle, 1)), Vec2(value.x + shift, value.y)));
    }

    CHECK(uv.IsSeamEdge(mesh.FindEdge(1, 7)));
}

TEST(DynamicMeshSeam_CollapseRefusesTheSeamEnd) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    REQUIRE(mesh.Attributes().EnableColors());
    MeshColorOverlay& colors = *mesh.Attributes().Colors();
    REQUIRE(colors.CreatePerVertex());
    // 정점 1에서만 원소를 나눈다. 이음매 1–4가 4에서 끝난다.
    const uint32 edge = mesh.FindEdge(1, 4);
    const uint32 one[1] = {mesh.EdgeTriangles(edge)[0]};
    uint32 created = InvalidMeshId;
    const uint32 shared = colors.ElementAt(one[0], 1);
    REQUIRE(colors.SplitElement(shared, one, created) == MeshEditStatus::Ok);
    REQUIRE(colors.IsSeamEndEdge(edge));
    MeshEdgeCollapse collapse;
    const uint64 version = mesh.TopologyVersion();
    CHECK(mesh.CanCollapseEdge(4, 1, {}) == MeshEditStatus::AttributeSeam);
    CHECK(mesh.CollapseEdge(4, 1, 0.5, {}, collapse) == MeshEditStatus::AttributeSeam);
    MeshVertexMerge merge;
    CHECK(mesh.MergeVertices(4, 1, 0.5, {}, merge) == MeshEditStatus::AttributeSeam);
    CHECK(mesh.TopologyVersion() == version && IsSound(mesh));
    // 층을 비우면 접는다.
    colors.Clear();
    CHECK(mesh.CollapseEdge(4, 1, 0.5, {}, collapse) == MeshEditStatus::Ok && IsSound(mesh));
}

TEST(DynamicMeshSeam_CollapseKeepsOtherValuesAtTheVertices) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    REQUIRE(mesh.Attributes().SetUvLayerCount(1));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    REQUIRE(uv.CreatePerVertex());
    FillFromPositions(mesh, uv);
    // 없어질 정점 4에서, 접을 모서리에 닿지 않는 삼각형 하나만 다른 값을 쓴다.
    const uint32 edge = mesh.FindEdge(1, 4);
    uint32 alone[1] = {InvalidMeshId};
    for (const uint32 triangle : mesh.VertexTriangles(4)) {
        if (!mesh.TriangleVertices(triangle).Contains(1) &&
            mesh.TriangleVertices(triangle).Contains(7)) {
            alone[0] = triangle;
        }
    }

    uint32 created = InvalidMeshId;
    REQUIRE(uv.SplitElement(uv.ElementAt(alone[0], 4), alone, created) == MeshEditStatus::Ok);
    REQUIRE(uv.SetValue(created, Vec2(77, 88)) == MeshEditStatus::Ok);
    REQUIRE(!uv.IsSeamEdge(edge));
    MeshEdgeCollapse collapse;
    REQUIRE(mesh.CollapseEdge(1, 4, 0.5, {}, collapse) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && uv.ElementVertex(created) == 1);
    CHECK(uv.GetValue(uv.ElementAt(alone[0], 1)) == Vec2(77, 88));
    for (const uint32 triangle : mesh.VertexTriangles(1)) {
        if (triangle != alone[0]) {
            CHECK(IsClose(uv.GetValue(uv.ElementAt(triangle, 1)), Expected(mesh.Position(1))));
        }
    }
}

TEST(DynamicMeshSeam_MergeLeavesASeamAndSplitCopies) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    REQUIRE(mesh.Attributes().SetUvLayerCount(1) && mesh.Attributes().SetWeightLayerCount(1));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    MeshVertexLayer& weights = *mesh.Attributes().WeightLayer(0);
    REQUIRE(uv.CreatePerVertex());
    FillFromPositions(mesh, uv);
    REQUIRE(weights.Set(4, 2.0f) == MeshEditStatus::Ok);
    Array<uint32> upper(allocator);
    for (const uint32 triangle : mesh.VertexTriangles(4)) {
        if (mesh.TriangleCentroid(triangle).y > 1.0) {
            REQUIRE(upper.TryPushBack(triangle));
        }
    }

    MeshVertexSplit split;
    REQUIRE(mesh.SplitVertex(4, upper.View(), split) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && FollowsPositions(mesh, uv) && uv.ElementCount() == 10);
    CHECK(weights.Get(split.newVertex) == 2.0f);
    REQUIRE(weights.Set(split.newVertex, 6.0f) == MeshEditStatus::Ok);

    MeshVertexMerge merge;
    REQUIRE(mesh.MergeVertices(4, split.newVertex, 0.25, {}, merge) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && FollowsPositions(mesh, uv));
    // 원소는 합치지 않는다.
    Array<uint32> elements(allocator);
    REQUIRE(uv.VertexElements(4, elements));
    CHECK(elements.Size() == 2 && uv.IsSeamVertex(4) && weights.Get(4) == 3.0f);
    REQUIRE(uv.MergeElements(elements[0], elements[1]) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && !uv.IsSeamVertex(4));

    // 모든 삼각형이 옮겨 가면 원소도 그대로 옮겨 간다.
    Array<uint32> all(allocator);
    for (const uint32 triangle : mesh.VertexTriangles(4)) {
        REQUIRE(all.TryPushBack(triangle));
    }

    REQUIRE(mesh.SplitVertex(4, all.View(), split) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && uv.ElementVertex(elements[0]) == split.newVertex);
    CHECK(uv.ElementCount() == 9);
}

TEST(DynamicMeshSeam_DirectionsKeepTheirLength) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.EnableNormals() && attributes.EnableTangents());
    REQUIRE(attributes.Normals()->CreatePerVertex() && attributes.Tangents()->CreatePerVertex());
    MeshNormalOverlay& normals = *attributes.Normals();
    MeshTangentOverlay& tangents = *attributes.Tangents();
    const auto set = [&](uint32 vertex, const Vec3& normal, const Vec4& tangent) noexcept {
        const uint32 triangle = mesh.EdgeTriangles(mesh.FindEdge(1, 2))[0];
        CHECK(normals.SetValue(normals.ElementAt(triangle, vertex), normal) == MeshEditStatus::Ok);
        CHECK(tangents.SetValue(tangents.ElementAt(triangle, vertex), tangent) ==
              MeshEditStatus::Ok);
    };
    set(1, Vec3(1, 0, 0), Vec4(0, 1, 0, 1));
    set(2, Vec3(0, 1, 0), Vec4(0, 0, 1, -1));
    MeshEdgeSplit split;
    REQUIRE(mesh.SplitEdge(mesh.FindEdge(1, 2), 0.5, split) == MeshEditStatus::Ok);
    const float half = math::Sqrt(0.5f);
    const Vec3 normal = normals.GetValue(normals.ElementAt(split.triangles[0], split.newVertex));
    const Vec4 tangent = tangents.GetValue(tangents.ElementAt(split.triangles[0], split.newVertex));
    CHECK(math::Abs(normal.x - half) < Tolerance && math::Abs(normal.y - half) < Tolerance);
    CHECK(tangent.Equals(Vec4(0, half, half, 1), 1.0e-4f));

    // 정점 2에 가까우면 부호도 정점 2의 것이다. 반대 방향이면 가까운 쪽 값이다.
    DynamicMesh other(allocator);
    BuildGrid(other, 1, 1);
    REQUIRE(other.Attributes().EnableTangents());
    MeshTangentOverlay& layer = *other.Attributes().Tangents();
    REQUIRE(layer.CreatePerVertex());
    const uint32 triangle = other.EdgeTriangles(other.FindEdge(1, 2))[0];
    CHECK(layer.SetValue(layer.ElementAt(triangle, 1), Vec4(1, 0, 0, 1)) == MeshEditStatus::Ok);
    CHECK(layer.SetValue(layer.ElementAt(triangle, 2), Vec4(-1, 0, 0, -1)) == MeshEditStatus::Ok);
    REQUIRE(other.SplitEdge(other.FindEdge(1, 2), 0.5, split) == MeshEditStatus::Ok);
    CHECK(layer.GetValue(layer.ElementAt(split.triangles[0], split.newVertex)) == Vec4(1, 0, 0, 1));
    REQUIRE(other.SplitEdge(split.newEdge, 0.75, split) == MeshEditStatus::Ok);
    const Vec4 near2 = layer.GetValue(layer.ElementAt(split.triangles[0], split.newVertex));
    CHECK(near2.w == (split.vertices[1] == 2 ? -1.0f : 1.0f));
}

TEST(DynamicMeshSeam_OppositeDirectionsTakeTheNearestValue) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.Attributes().EnableNormals() && mesh.Attributes().Normals()->CreatePerVertex());
    MeshNormalOverlay& normals = *mesh.Attributes().Normals();
    // 따로 구한 반대 방향이라 마지막 자리가 다르다. 섞으면 0이 아니라 아주 짧은 벡터가 남는다.
    const Vec3 first(-0.41220790f, 0.67669076f, 0.61006093f);
    const Vec3 second(0.41220790f, -0.67669076f, -0.61006087f);
    REQUIRE(normals.SetValue(normals.ElementAt(0, 1), first) == MeshEditStatus::Ok);
    REQUIRE(normals.SetValue(normals.ElementAt(0, 2), second) == MeshEditStatus::Ok);
    MeshEdgeSplit split;
    REQUIRE(mesh.SplitEdge(mesh.FindEdge(1, 2), 0.5, split) == MeshEditStatus::Ok);
    CHECK(normals.GetValue(normals.ElementAt(split.triangles[0], split.newVertex)) == first);

    // 아주 짧은 값도 방향은 있다.
    DynamicMesh small(allocator);
    BuildGrid(small, 1, 1);
    REQUIRE(small.Attributes().EnableNormals() && small.Attributes().Normals()->CreatePerVertex());
    MeshNormalOverlay& tiny = *small.Attributes().Normals();
    REQUIRE(tiny.SetValue(tiny.ElementAt(0, 1), Vec3(1.0e-12f, 0, 0)) == MeshEditStatus::Ok);
    REQUIRE(tiny.SetValue(tiny.ElementAt(0, 2), Vec3(0, 1.0e-12f, 0)) == MeshEditStatus::Ok);
    REQUIRE(small.SplitEdge(small.FindEdge(1, 2), 0.5, split) == MeshEditStatus::Ok);
    const Vec3 mixed = tiny.GetValue(tiny.ElementAt(split.triangles[0], split.newVertex));
    CHECK(mixed.Equals(Vec3(math::Sqrt(0.5f), math::Sqrt(0.5f), 0), 1.0e-5f));
}

// 끝(t가 0이나 1)에서는 길이가 1이 아닌 값도 그대로 옮긴다.
TEST(DynamicMeshSeam_EndsKeepTheExactValue) {
    SystemAllocator allocator;
    const Vec4 low(3, 0, 0, -1);
    const Vec4 high(0, 0, 5, 1);
    const auto build = [&](DynamicMesh& mesh) noexcept -> MeshTangentOverlay& {
        BuildGrid(mesh, 2, 2);
        CHECK(mesh.Attributes().EnableTangents());
        MeshTangentOverlay& layer = *mesh.Attributes().Tangents();
        CHECK(layer.CreatePerVertex());
        const uint32 triangle = mesh.EdgeTriangles(mesh.FindEdge(1, 4))[0];
        CHECK(layer.SetValue(layer.ElementAt(triangle, 1), low) == MeshEditStatus::Ok);
        CHECK(layer.SetValue(layer.ElementAt(triangle, 4), high) == MeshEditStatus::Ok);
        return layer;
    };
    for (const double t : {0.0, 1.0}) {
        DynamicMesh cut(allocator);
        const MeshTangentOverlay& cutLayer = build(cut);
        MeshEdgeSplit split;
        REQUIRE(cut.SplitEdge(cut.FindEdge(1, 4), t, split) == MeshEditStatus::Ok);
        CHECK(cutLayer.GetValue(cutLayer.ElementAt(split.triangles[0], split.newVertex)) ==
              (t == 0.0 ? low : high));

        DynamicMesh closed(allocator);
        const MeshTangentOverlay& closedLayer = build(closed);
        MeshEdgeCollapse collapse;
        REQUIRE(closed.CollapseEdge(4, 1, t, {}, collapse) == MeshEditStatus::Ok);
        for (const uint32 triangle : closed.VertexTriangles(4)) {
            CHECK(closedLayer.GetValue(closedLayer.ElementAt(triangle, 4)) ==
                  (t == 0.0 ? high : low));
        }
    }

    DynamicMesh poked(allocator);
    const MeshTangentOverlay& layer = build(poked);
    const uint32 triangle = poked.EdgeTriangles(poked.FindEdge(1, 4))[0];
    const uint32 slot = poked.TriangleVertices(triangle).IndexOf(1);
    MeshTrianglePoke poke;
    REQUIRE(poked.PokeTriangle(triangle, Vec3d(slot == 0, slot == 1, slot == 2), poke) ==
            MeshEditStatus::Ok);
    CHECK(layer.GetValue(layer.ElementAt(triangle, poke.newVertex)) == low);
}

// 접을 모서리의 한쪽에만 값이 있어도 그쪽 값을 섞는다.
TEST(DynamicMeshSeam_CollapseWithValuesOnOneSide) {
    for (uint32 side = 0; side < 2; ++side) {
        SystemAllocator allocator;
        DynamicMesh mesh(allocator);
        BuildGrid(mesh, 2, 2);
        REQUIRE(mesh.Attributes().SetUvLayerCount(1));
        MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
        REQUIRE(uv.CreatePerVertex());
        FillFromPositions(mesh, uv);
        const MeshIndexPair sides = mesh.EdgeTriangles(mesh.FindEdge(1, 4));
        REQUIRE(uv.UnsetTriangle(sides[side]) == MeshEditStatus::Ok);
        MeshEdgeCollapse collapse;
        REQUIRE(mesh.CollapseEdge(4, 1, 0.25, {}, collapse) == MeshEditStatus::Ok);
        CHECK(IsSound(mesh) && FollowsPositions(mesh, uv));
        for (const uint32 triangle : mesh.VertexTriangles(4)) {
            CHECK(uv.IsTriangleSet(triangle));
        }
    }
}

// 한 정점에 삼각형이 아주 많고 값이 저마다 달라도 정점을 나누는 비용은 삼각형 수에 비례한다.
TEST(DynamicMeshSeam_SplitsAFacetedHub) {
    constexpr uint32 Count = 20'000;
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildFan(mesh, Count, true);
    REQUIRE(mesh.Attributes().SetUvLayerCount(1) && mesh.Attributes().EnableNormals());
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    MeshNormalOverlay& normals = *mesh.Attributes().Normals();
    REQUIRE(uv.CreateFromPredicate([](uint32, uint32, uint32) noexcept { return false; }));
    // 이웃한 둘씩 원소를 나눠 쓴다. 절반은 나누는 경계에 걸친다.
    REQUIRE(normals.CreateFromPredicate(
        [](uint32, uint32 first, uint32 second) noexcept { return first / 2 == second / 2; }));
    const uint32 facets = uv.ElementCount();
    const uint32 pairs = normals.ElementCount();
    Array<uint32> odd(allocator);
    for (const uint32 triangle : mesh.Triangles()) {
        if (triangle % 2 == 1) {
            REQUIRE(odd.TryPushBack(triangle));
        }
    }

    MeshVertexSplit split;
    REQUIRE(mesh.SplitVertex(0, odd.View(), split) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh));
    // 삼각형마다 하나이던 것은 옮겨 가고, 둘이 나눠 쓰던 것은 갈라진다.
    CHECK(uv.ElementCount() == facets && normals.ElementCount() == pairs + Count / 2);
    Array<uint32> elements(allocator);
    REQUIRE(normals.VertexElements(split.newVertex, elements));
    REQUIRE(elements.Size() == Count / 2);
    for (usize index = 1; index < elements.Size(); ++index) {
        CHECK(elements[index - 1] < elements[index]);
    }

    REQUIRE(uv.SplitBowties());
    CHECK(uv.ElementCount() == facets);
}

// 이음매 없는 UV와 가중치는 연산마다 같은 비율로 섞이므로, 언제나 위치에서 정한 값과 같다.
TEST(DynamicMeshSeam_SmoothValuesFollowRandomEdits) {
    for (uint64 seed = 1; seed <= 3; ++seed) {
        SystemAllocator allocator;
        RandomStream random(seed);
        DynamicMesh mesh(allocator);
        BuildGrid(mesh, 3, 3);
        REQUIRE(mesh.Attributes().SetUvLayerCount(1) && mesh.Attributes().SetWeightLayerCount(1));
        REQUIRE(mesh.Attributes().EnableMaterialIds());
        MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
        MeshVertexLayer& weights = *mesh.Attributes().WeightLayer(0);
        REQUIRE(uv.CreatePerVertex());
        FillFromPositions(mesh, uv);
        for (const uint32 vertex : mesh.Vertices()) {
            REQUIRE(weights.Set(vertex, Expected(mesh.Position(vertex)).x) == MeshEditStatus::Ok);
        }

        uint32 accepted = 0;
        for (uint32 step = 0; step < 600; ++step) {
            const uint32 edge = random.NextUInt32Below(mesh.EdgeIdLimit());
            const uint32 triangle = random.NextUInt32Below(mesh.TriangleIdLimit());
            const double t = random.NextDouble01();
            MeshEditStatus status = MeshEditStatus::NotAnEdge;
            const uint32 kind = random.NextUInt32Below(mesh.TriangleCount() > 60 ? 3 : 6);
            if (kind == 4) {
                MeshTrianglePoke poke;
                status =
                    mesh.PokeTriangle(triangle, Vec3d(t, (1.0 - t) * 0.5, (1.0 - t) * 0.5), poke);
            } else if (mesh.IsEdge(edge) && kind >= 3) {
                MeshEdgeSplit split;
                status = mesh.SplitEdge(edge, t, split);
            } else if (mesh.IsEdge(edge) && kind == 2) {
                MeshEdgeFlip flip;
                status = mesh.FlipEdge(edge, flip);
            } else if (mesh.IsEdge(edge)) {
                const MeshIndexPair ends = mesh.EdgeVertices(edge);
                MeshEdgeCollapse collapse;
                status = mesh.CollapseEdge(ends[kind], ends[1 - kind], t, {}, collapse);
            }

            CHECK(status != MeshEditStatus::AttributeSeam);
            accepted += status == MeshEditStatus::Ok ? 1 : 0;
            bool followed = IsSound(mesh) && FollowsPositions(mesh, uv) &&
                            uv.ElementCount() == mesh.VertexCount();
            for (const uint32 vertex : mesh.Vertices()) {
                followed = followed && math::Abs(weights.Get(vertex) -
                                                 Expected(mesh.Position(vertex)).x) < Tolerance;
            }

            CHECK(followed);
            if (!followed) {
                return;
            }
        }

        CHECK(accepted > 200);
    }
}

} // namespace dynamic_mesh_seam_tests_file
