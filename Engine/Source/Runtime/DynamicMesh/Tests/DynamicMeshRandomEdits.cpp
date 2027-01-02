#include "DynamicMeshRandomEdits.h"

#include "../Private/DynamicMeshAccess.h"
#include "DynamicMeshTestSupport.h"

#include <DynamicMesh/MeshChange.h>
#include <TestSupport/Test.h>

namespace rocks::dynamic_mesh_test {

// 정점마다 고리의 첫 모서리가, 모서리마다 앞뒤 번호가 같은지다. 기록과 상관없이 저장소를 바로 본다.
static bool IsSameRings(const DynamicMesh& left, const DynamicMesh& right) noexcept {
    using Access = rocks::detail::DynamicMeshAccess;
    bool same = true;
    for (const uint32 vertex : left.Vertices()) {
        same = same && Access::Vertices(left)[vertex].firstEdge ==
                           Access::Vertices(right)[vertex].firstEdge;
    }

    for (const uint32 edge : left.Edges()) {
        const auto& mine = Access::Edges(left)[edge];
        const auto& theirs = Access::Edges(right)[edge];
        for (uint32 end = 0; end < 2; ++end) {
            same = same && mine.next[end] == theirs.next[end] &&
                   mine.previous[end] == theirs.previous[end];
        }
    }

    return same;
}

// 두 메시가 고리의 차례와 값의 비트까지 같은지다.
bool IsExactlySame(const DynamicMesh& left, const DynamicMesh& right) noexcept {
    MeshChange change(right.GetAllocator());
    CHECK(change.Capture(left, right));
    return IsSameMesh(left, right) && IsSameRings(left, right) && IsSameAttributes(left, right) &&
           change.IsEmpty();
}

// 모든 층에 정점마다 다른 값을 채운다.
void FillLayers(DynamicMesh& mesh) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.SetUvLayerCount(2) && attributes.EnableNormals());
    REQUIRE(attributes.EnableTangents() && attributes.EnableColors());
    REQUIRE(attributes.EnableMaterialIds() && attributes.SetGroupLayerCount(2));
    REQUIRE(attributes.SetWeightLayerCount(2));
    REQUIRE(attributes.AddSkinLayer("") && attributes.AddSkinLayer("Low"));
    REQUIRE(attributes.AddMorphLayer("Smile"));
    const auto fill = [](auto& layer, const auto& make) noexcept {
        REQUIRE(layer.CreatePerVertex());
        for (const uint32 element : layer.Elements()) {
            REQUIRE(
                layer.SetValue(element, make(static_cast<float>(layer.ElementVertex(element)))) ==
                MeshEditStatus::Ok);
        }
    };
    fill(*attributes.UvLayer(0), [](float id) noexcept { return Vec2(id, 1.0f); });
    fill(*attributes.UvLayer(1), [](float id) noexcept { return Vec2(-id, 0.5f); });
    fill(*attributes.Normals(), [](float) noexcept { return Vec3(0, 0, 1); });
    fill(*attributes.Tangents(), [](float) noexcept { return Vec4(1, 0, 0, -1); });
    fill(*attributes.Colors(), [](float id) noexcept { return Vec4(id, 0, 1, 1); });
    for (const uint32 triangle : mesh.Triangles()) {
        (void)attributes.MaterialIds()->Set(triangle, triangle % 3 + 1);
        (void)attributes.GroupLayer(0)->Set(triangle, triangle + 100);
    }

    for (const uint32 vertex : mesh.Vertices()) {
        (void)attributes.WeightLayer(1)->Set(vertex, static_cast<float>(vertex) * 0.5f);
        const MeshBoneWeight items[] = {{static_cast<uint16>(vertex % 20), 3},
                                        {static_cast<uint16>(20 + vertex % 7), 2}};
        (void)attributes.SkinLayer(0)->Set(vertex, MeshBoneWeights::From(items));
        (void)attributes.MorphLayer(0)->Set(vertex, Vec3(static_cast<float>(vertex), 0, 1));
    }
}

// 아무 편집이나 하나 한다. 거부되면 메시는 그대로다.
void EditRandomly(DynamicMesh& mesh, RandomStream& random) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    const uint32 vertex = random.NextUInt32Below(mesh.VertexIdLimit() + 1);
    const uint32 other = random.NextUInt32Below(mesh.VertexIdLimit() + 1);
    const uint32 edge = random.NextUInt32Below(mesh.EdgeIdLimit() + 1);
    const uint32 triangle = random.NextUInt32Below(mesh.TriangleIdLimit() + 1);
    const double t = random.NextDouble01();
    const uint32 kind = random.NextUInt32Below(23);
    if (kind == 0) {
        MeshEdgeSplit split;
        (void)mesh.SplitEdge(edge, t, split);
    } else if (kind == 1) {
        MeshEdgeFlip flip;
        (void)mesh.FlipEdge(edge, flip);
    } else if (kind == 2) {
        MeshTrianglePoke poke;
        (void)mesh.PokeTriangle(triangle, Vec3d(t, (1.0 - t) * 0.5, (1.0 - t) * 0.5), poke);
    } else if (kind == 3 && mesh.IsEdge(edge)) {
        const MeshIndexPair ends = mesh.EdgeVertices(edge);
        MeshEdgeCollapse collapse;
        (void)mesh.CollapseEdge(ends[0], ends[1], t, {}, collapse);
    } else if (kind == 4) {
        (void)mesh.RemoveTriangle(triangle);
    } else if (kind == 5 && random.NextBool()) {
        (void)mesh.RemoveVertex(vertex);
    } else if (kind == 6) {
        const auto added = mesh.AddVertex(Vec3d(t, 1.0 - t, 2.0));
        uint32 face = InvalidMeshId;
        CHECK(added);
        (void)mesh.AddTriangle({{vertex, other, added.Value()}}, face);
    } else if (kind == 7) {
        (void)mesh.SetPosition(vertex, Vec3d(t, -t, t * 3.0));
    } else if (kind == 8) {
        (void)mesh.ReverseTriangle(triangle);
    } else if (kind == 9) {
        (void)mesh.RemoveIsolatedVertices();
    } else if (kind == 10 && attributes.UvLayerCount() != 0) {
        MeshUvOverlay& uv = *attributes.UvLayer(0);
        const uint32 element = random.NextUInt32Below(uv.ElementIdLimit() + 1);
        uint32 created = InvalidMeshId;
        (void)uv.SplitElement(element, Span<const uint32>(&triangle, 1), created);
        (void)uv.SetValue(element, Vec2(static_cast<float>(t), 0));
    } else if (kind == 11 && attributes.Normals() != nullptr) {
        (void)attributes.Normals()->UnsetTriangle(triangle);
        CHECK(attributes.Normals()->AddElement(Vec3(0, 1, 0)));
    } else if (kind == 18 && attributes.Normals() != nullptr) {
        MeshIndexTriple elements;
        for (uint32& element : elements.ids) {
            const auto added = attributes.Normals()->AddElement(Vec3(1, 0, 0));
            CHECK(added);
            element = added.Value();
        }

        (void)attributes.Normals()->SetTriangle(triangle, elements);
    } else if (kind == 12 && attributes.MaterialIds() != nullptr) {
        (void)attributes.MaterialIds()->Set(triangle, other);
    } else if (kind == 13) {
        // 층을 켜고 끈다. 다시 켠 층은 비어 있다.
        if (attributes.Colors() != nullptr) {
            attributes.DisableColors();
        } else {
            CHECK(attributes.EnableColors());
            CHECK(random.NextBool() || attributes.Colors()->CreatePerVertex());
        }
    } else if (kind == 19) {
        (void)mesh.SetTriangle(triangle, {{vertex, other, vertex + 1}});
    } else if (kind == 14) {
        CHECK(attributes.SetUvLayerCount(random.NextUInt32Below(4)));
        CHECK(attributes.SetGroupLayerCount(random.NextUInt32Below(4)));
    } else if (kind == 15) {
        CHECK(attributes.SetWeightLayerCount(random.NextUInt32Below(3) + 1));
        (void)attributes.WeightLayer(0)->Set(vertex, static_cast<float>(t));
    } else if (kind == 16 && random.NextUInt32Below(4) == 0) {
        CHECK(mesh.Compact());
    } else if (kind == 17 || kind >= 20) {
        MeshVertexMerge merge;
        (void)mesh.MergeVertices(vertex, other, t, {}, merge);
    }
}

} // namespace rocks::dynamic_mesh_test
