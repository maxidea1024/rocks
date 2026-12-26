// 메시의 두 상태를 오가는 변경 기록의 시험이다(Docs/Design/DynamicMesh 5.7절).
#include "DynamicMeshFailures.h"

#include <Core/Math/RandomStream.h>
#include <Core/Move.h>
#include <DynamicMesh/MeshChange.h>

using namespace rocks;

namespace dynamic_mesh_change_tests_file {

using namespace rocks::dynamic_mesh_test;

// 정점마다 고리의 첫 모서리가, 모서리마다 앞뒤 번호가 같은지다. 기록과 상관없이 저장소를 바로 본다.
bool IsSameRings(const DynamicMesh& left, const DynamicMesh& right) noexcept {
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

TEST(DynamicMeshChange_RandomEditsGoBackAndForth) {
    constexpr uint32 Changes = 60;
    for (uint64 seed = 1; seed <= 6; ++seed) {
        SystemAllocator allocator;
        RandomStream random(seed);
        DynamicMesh mesh(allocator);
        BuildGrid(mesh, 5, 5);
        FillLayers(mesh);
        Array<DynamicMesh> states(allocator);
        Array<MeshChange> changes(allocator);
        REQUIRE(states.TryEmplaceBack(allocator) && states[0].CopyFrom(mesh));
        uint32 filled = 0;
        for (uint32 index = 0; index < Changes; ++index) {
            const uint32 edits = random.NextUInt32Below(6) + 1;
            for (uint32 edit = 0; edit < edits; ++edit) {
                EditRandomly(mesh, random);
            }

            REQUIRE(IsSound(mesh));
            REQUIRE(changes.TryEmplaceBack(allocator));
            REQUIRE(changes[index].Capture(states[index], mesh));
            filled += changes[index].IsEmpty() ? 0 : 1;
            REQUIRE(states.TryEmplaceBack(allocator) && states[index + 1].CopyFrom(mesh));
        }

        CHECK(filled > Changes / 2);
        for (uint32 round = 0; round < 2; ++round) {
            for (uint32 index = Changes; index-- > 0;) {
                REQUIRE(changes[index].Revert(mesh));
                REQUIRE(IsSound(mesh) && IsExactlySame(mesh, states[index]));
            }

            for (uint32 index = 0; index < Changes; ++index) {
                REQUIRE(changes[index].Apply(mesh));
                REQUIRE(IsSound(mesh) && IsExactlySame(mesh, states[index + 1]));
            }
        }

        // 되돌린 메시는 계속 고칠 수 있다.
        for (uint32 edit = 0; edit < 200; ++edit) {
            EditRandomly(mesh, random);
        }

        CHECK(IsSound(mesh));
    }
}

// 기록이 맞지 않는 메시에는 거부하거나, 적용했으면 이웃 관계가 맞아야 한다.
TEST(DynamicMeshChange_OtherMeshesAreRefusedOrStaySound) {
    uint32 refused = 0;
    uint32 applied = 0;
    for (uint64 seed = 1; seed <= 6000; ++seed) {
        SystemAllocator allocator;
        RandomStream random(seed);
        DynamicMesh start(allocator);
        // 띠에서는 모든 정점이 경계라 합치기가 잘 된다.
        BuildGrid(start, seed % 2 == 0 ? 3 : 6, seed % 2 == 0 ? 3 : 1);
        FillLayers(start);
        const uint32 unset = static_cast<uint32>(seed % start.TriangleCount());
        REQUIRE(start.Attributes().Normals()->UnsetTriangle(unset) == MeshEditStatus::Ok);
        DynamicMesh first(allocator);
        DynamicMesh second(allocator);
        REQUIRE(first.CopyFrom(start) && second.CopyFrom(start));
        for (uint32 edit = 0; edit < 2; ++edit) {
            EditRandomly(first, random);
            EditRandomly(second, random);
        }

        MeshChange change(allocator);
        REQUIRE(change.Capture(start, first));
        DynamicMesh kept(allocator);
        REQUIRE(kept.CopyFrom(second));
        const auto result = change.Apply(second);
        CHECK(IsSound(second));
        if (result) {
            ++applied;
            // 두 편집이 떨어져 있었으므로 차례를 바꿔 되돌릴 수 있다.
            REQUIRE(change.Revert(second));
            CHECK(IsExactlySame(second, kept));
        } else {
            ++refused;
            CHECK(result.Error() == ErrorCode::InvalidArgument);
            CHECK(IsExactlySame(second, kept));
        }
    }

    CHECK(refused > 600 && applied > 600);
}

// 정점을 합치면 이웃의 칸은 그대로인데 이웃으로 가는 모서리의 끝이 바뀐다. 두 편집이 같은 칸을
// 고치지 않고도 같은 두 정점을 이으면 거부한다.
TEST(DynamicMeshChange_RefusesASecondEdgeBetweenTwoVertices) {
    SystemAllocator allocator;
    DynamicMesh strip(allocator);
    BuildGrid(strip, 6, 1);
    DynamicMesh collapsed(allocator);
    DynamicMesh merged(allocator);
    REQUIRE(collapsed.CopyFrom(strip) && merged.CopyFrom(strip));
    MeshEdgeCollapse collapse;
    MeshVertexMerge merge;
    REQUIRE(collapsed.CollapseEdge(2, 3, 0.0, {}, collapse) == MeshEditStatus::Ok);
    REQUIRE(merged.MergeVertices(4, 1, 0.0, {}, merge) == MeshEditStatus::Ok);
    MeshChange change(allocator);
    REQUIRE(change.Capture(strip, collapsed));
    DynamicMesh mesh(allocator);
    REQUIRE(mesh.CopyFrom(merged));
    CHECK(mesh.FindEdge(2, 4) != InvalidMeshId && collapsed.FindEdge(2, 4) != InvalidMeshId);
    CHECK(change.Apply(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(IsSound(mesh) && IsExactlySame(mesh, merged));

    // 되돌리는 쪽도 같다. 나눈 정점의 모서리를 도로 옮기면 뒤에 합친 정점의 모서리와 겹친다.
    DynamicMesh start(allocator);
    BuildGrid(start, 4, 2);
    REQUIRE(mesh.CopyFrom(start));
    const uint32 fan[] = {2};
    MeshVertexSplit split;
    REQUIRE(mesh.SplitVertex(1, Span<const uint32>(fan, 1), split) == MeshEditStatus::Ok);
    REQUIRE(change.Capture(start, mesh));
    REQUIRE(mesh.MergeVertices(2, 0, 0.0, {}, merge) == MeshEditStatus::Ok);
    DynamicMesh kept(allocator);
    REQUIRE(kept.CopyFrom(mesh));
    CHECK(change.Revert(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(IsSound(mesh) && IsExactlySame(mesh, kept));
}

// -0인 가중치도 적은 값이다. 사본이 0으로 바꾸면 다음 기록이 끼어들어 앞의 기록을 막는다.
TEST(DynamicMeshChange_NegativeZeroWeightsSurvive) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 1);
    REQUIRE(mesh.Attributes().SetWeightLayerCount(1));
    DynamicMesh start(allocator);
    REQUIRE(start.CopyFrom(mesh));
    MeshVertexLayer& weights = *mesh.Attributes().WeightLayer(0);
    REQUIRE(weights.Set(3, -0.0f) == MeshEditStatus::Ok);
    MeshChange first(allocator);
    REQUIRE(first.Capture(start, mesh));
    CHECK(!first.IsEmpty());
    DynamicMesh middle(allocator);
    REQUIRE(middle.CopyFrom(mesh));
    MeshChange nothing(allocator);
    REQUIRE(nothing.Capture(middle, mesh));
    CHECK(nothing.IsEmpty());
    REQUIRE(weights.Set(1, 1.0f) == MeshEditStatus::Ok);
    MeshChange second(allocator);
    REQUIRE(second.Capture(middle, mesh));
    REQUIRE(second.Revert(mesh) && first.Revert(mesh));
    CHECK(IsExactlySame(mesh, start));
    REQUIRE(first.Apply(mesh) && first.Revert(mesh) && first.Apply(mesh) && second.Apply(mesh));

    // 층을 켜며 적은 -0도 같다.
    DynamicMesh bare(allocator);
    BuildGrid(bare, 2, 1);
    REQUIRE(first.Capture(bare, mesh) && first.Revert(mesh) && first.Apply(mesh));
    CHECK(first.Revert(mesh));
}

TEST(DynamicMeshChange_MovesBetweenAllocators) {
    SystemAllocator longLived;
    SystemAllocator allocator;
    DynamicMesh start(longLived);
    BuildGrid(start, 1, 1);
    DynamicMesh mesh(longLived);
    REQUIRE(mesh.CopyFrom(start));
    REQUIRE(mesh.SetPosition(0, Vec3d(1, 2, 3)) == MeshEditStatus::Ok);
    MeshChange kept(longLived);
    REQUIRE(kept.Capture(start, mesh));
    MeshChange change(allocator);
    REQUIRE(change.Capture(mesh, start));
    change = Move(kept);
    CHECK(kept.IsEmpty() && !change.IsEmpty());
    MeshChange& same = change;
    change = Move(same);
    CHECK(!change.IsEmpty() && change.Revert(mesh) && IsExactlySame(mesh, start));

    // 다시 담으면 전의 것은 없다. 같은 두 상태를 담으면 비워진다.
    REQUIRE(mesh.SetPosition(2, Vec3d(4, 5, 6)) == MeshEditStatus::Ok);
    REQUIRE(change.Capture(start, mesh) && change.Revert(mesh));
    CHECK(IsExactlySame(mesh, start));
    REQUIRE(change.Capture(start, mesh));
    CHECK(change.IsEmpty() && kept.Capture(start, mesh) && kept.IsEmpty());
}

TEST(DynamicMeshChange_DistantEditsUndoInAnyOrder) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 8, 2);
    FillLayers(mesh);
    DynamicMesh start(allocator);
    REQUIRE(start.CopyFrom(mesh));
    MeshChange left(allocator);
    MeshTrianglePoke poke;
    REQUIRE(mesh.PokeTriangle(0, Vec3d(0.5, 0.25, 0.25), poke) == MeshEditStatus::Ok);
    REQUIRE(left.Capture(start, mesh));
    DynamicMesh middle(allocator);
    REQUIRE(middle.CopyFrom(mesh));
    MeshChange right(allocator);
    REQUIRE(mesh.SetPosition(8, Vec3d(8, 0, 3)) == MeshEditStatus::Ok);
    REQUIRE(mesh.RemoveTriangle(15) == MeshEditStatus::Ok);
    REQUIRE(right.Capture(middle, mesh));
    CHECK(left.ChangesTopology() && right.ChangesTopology());

    const uint64 topology = mesh.TopologyVersion();
    const uint64 before = mesh.ShapeVersion();
    REQUIRE(left.Revert(mesh));
    CHECK(mesh.TopologyVersion() > topology && mesh.ShapeVersion() > before);
    CHECK(IsSound(mesh) && !mesh.IsTriangle(15) && !mesh.IsVertex(poke.newVertex));
    // 이미 되돌린 것은 다시 되돌리지 못하고, 메시도 그대로다.
    const uint64 version = mesh.ShapeVersion();
    CHECK(left.Revert(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.ShapeVersion() == version);
    REQUIRE(right.Revert(mesh));
    CHECK(IsExactlySame(mesh, start));

    // 같은 자리를 뒤에 또 고쳤으면 거부한다.
    REQUIRE(left.Apply(mesh));
    REQUIRE(mesh.SetPosition(poke.newVertex, Vec3d(9, 9, 9)) == MeshEditStatus::Ok);
    CHECK(left.Revert(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.Position(poke.newVertex) == Vec3d(9, 9, 9));
}

TEST(DynamicMeshChange_VersionsFollowWhatChanged) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    FillLayers(mesh);
    DynamicMesh start(allocator);
    REQUIRE(start.CopyFrom(mesh));
    MeshChange change(allocator);
    CHECK(change.IsEmpty() && !change.ChangesTopology() && change.Apply(mesh));
    REQUIRE(change.Capture(start, mesh));
    CHECK(change.IsEmpty());

    // 위치만 바꾼다. -0도 되돌아온다.
    REQUIRE(mesh.SetPosition(4, Vec3d(-0.0, 1, 5)) == MeshEditStatus::Ok);
    REQUIRE(change.Capture(start, mesh));
    CHECK(!change.IsEmpty() && !change.ChangesTopology());
    uint64 shape = mesh.ShapeVersion();
    const uint64 topology = mesh.TopologyVersion();
    uint64 attributes = mesh.AttributeVersion();
    REQUIRE(change.Revert(mesh) && change.Apply(mesh));
    CHECK(mesh.ShapeVersion() == shape + 2 && mesh.TopologyVersion() == topology);
    CHECK(mesh.AttributeVersion() == attributes);
    REQUIRE(mesh.SetPosition(4, Vec3d(0.0, 1, 5)) == MeshEditStatus::Ok);
    CHECK(change.Revert(mesh).Error() == ErrorCode::InvalidArgument);
    REQUIRE(mesh.SetPosition(4, start.Position(4)) == MeshEditStatus::Ok);

    // 속성만 바꾼다.
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(1);
    REQUIRE(uv.SetValue(uv.ElementAt(0, 0), Vec2(7, 7)) == MeshEditStatus::Ok);
    REQUIRE(change.Capture(start, mesh));
    attributes = mesh.AttributeVersion();
    REQUIRE(change.Revert(mesh));
    CHECK(mesh.AttributeVersion() > attributes);
    REQUIRE(mesh.Attributes().MaterialIds()->Set(0, 9) == MeshEditStatus::Ok);
    REQUIRE(change.Capture(start, mesh));
    attributes = mesh.AttributeVersion();
    REQUIRE(change.Revert(mesh));
    CHECK(mesh.AttributeVersion() > attributes && IsExactlySame(mesh, start));
    REQUIRE(mesh.Attributes().WeightLayer(0)->Set(3, 0.25f) == MeshEditStatus::Ok);
    REQUIRE(change.Capture(start, mesh));
    CHECK(!change.IsEmpty() && !change.ChangesTopology());
    shape = mesh.ShapeVersion();
    attributes = mesh.AttributeVersion();
    REQUIRE(change.Revert(mesh));
    CHECK(mesh.ShapeVersion() == shape && mesh.AttributeVersion() > attributes);
    CHECK(IsExactlySame(mesh, start) && mesh.Attributes().UvLayer(1) == &uv);
    REQUIRE(mesh.Attributes().WeightLayer(0)->Set(3, 0.5f) == MeshEditStatus::Ok);
    CHECK(change.Apply(mesh).Error() == ErrorCode::InvalidArgument);
    REQUIRE(mesh.Attributes().WeightLayer(0)->Set(3, 0.0f) == MeshEditStatus::Ok);

    // 외따로 떨어진 정점을 더하는 것도 위상의 변화다.
    (void)AddPoint(mesh, 9, 9, 9);
    REQUIRE(change.Capture(start, mesh));
    CHECK(change.ChangesTopology());
}

TEST(DynamicMeshChange_LayersComeAndGo) {
    SystemAllocator allocator;
    DynamicMesh bare(allocator);
    BuildGrid(bare, 2, 1);
    DynamicMesh mesh(allocator);
    REQUIRE(mesh.CopyFrom(bare));
    FillLayers(mesh);
    DynamicMesh filled(allocator);
    REQUIRE(filled.CopyFrom(mesh));
    MeshChange change(allocator);
    REQUIRE(change.Capture(bare, mesh));
    CHECK(!change.IsEmpty() && !change.ChangesTopology());
    const uint64 version = mesh.AttributeVersion();
    REQUIRE(change.Revert(mesh));
    CHECK(mesh.Attributes().Normals() == nullptr && mesh.Attributes().UvLayerCount() == 0);
    CHECK(mesh.AttributeVersion() > version && IsExactlySame(mesh, bare));
    REQUIRE(change.Apply(mesh));
    CHECK(IsExactlySame(mesh, filled));

    // 켜 둔 층이 다르면 거부한다.
    mesh.Attributes().DisableTangents();
    CHECK(change.Revert(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.Attributes().Normals() != nullptr);
    REQUIRE(mesh.CopyFrom(filled) && mesh.Attributes().SetUvLayerCount(3));
    CHECK(change.Revert(mesh).Error() == ErrorCode::InvalidArgument);
    REQUIRE(mesh.CopyFrom(filled) && mesh.Attributes().SetGroupLayerCount(3));
    CHECK(change.Revert(mesh).Error() == ErrorCode::InvalidArgument);
    REQUIRE(mesh.CopyFrom(filled) && mesh.Attributes().SetWeightLayerCount(3));
    CHECK(change.Revert(mesh).Error() == ErrorCode::InvalidArgument);
    REQUIRE(mesh.CopyFrom(filled));

    // 기록에 없는 값이 더 든 층은 없애지 않는다.
    REQUIRE(mesh.Attributes().Normals()->AddElement(Vec3(1, 0, 0)));
    CHECK(change.Revert(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.Attributes().Normals()->RemoveUnusedElements() == 1);
    const uint32 extra = AddPoint(mesh, 0, 5, 0);
    REQUIRE(mesh.Attributes().WeightLayer(1)->Set(extra, 0.5f) == MeshEditStatus::Ok);
    CHECK(change.Revert(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.IsVertex(extra) && mesh.Attributes().WeightLayerCount() == 2);
    REQUIRE(mesh.Attributes().WeightLayer(1)->Set(extra, 0.0f) == MeshEditStatus::Ok);
    const uint32 face = AddFace(mesh, extra, AddPoint(mesh, 1, 5, 0), AddPoint(mesh, 0, 6, 0));
    MeshTriangleLayer* const triangleLayers[] = {mesh.Attributes().MaterialIds(),
                                                 mesh.Attributes().GroupLayer(1)};
    for (MeshTriangleLayer* const layer : triangleLayers) {
        REQUIRE(layer->Set(face, 7) == MeshEditStatus::Ok);
        CHECK(change.Revert(mesh).Error() == ErrorCode::InvalidArgument);
        CHECK(layer->Get(face) == 7);
        REQUIRE(layer->Set(face, 0) == MeshEditStatus::Ok);
    }

    // 기본값만 든 요소는 잃을 것이 없다.
    REQUIRE(change.Revert(mesh));
    CHECK(mesh.IsVertex(extra) && mesh.Attributes().WeightLayerCount() == 0);

    // 켤 층의 값을 둘 요소가 없으면 거부한다.
    REQUIRE(mesh.CopyFrom(bare) && mesh.RemoveTriangle(3) == MeshEditStatus::Ok);
    CHECK(change.Apply(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.Attributes().Normals() == nullptr);

    // 비어 있는 층을 켠 것만으로도 기록이다.
    DynamicMesh empty(allocator);
    DynamicMesh enabled(allocator);
    REQUIRE(enabled.Attributes().EnableColors() && change.Capture(empty, enabled));
    REQUIRE(!change.IsEmpty() && change.Apply(empty));
    CHECK(empty.Attributes().Colors() != nullptr);
}

// 기록은 삼각형만, 메시는 그 삼각형의 코너만 바뀌었거나 그 반대면 거부한다. 둘을 합치면 코너의
// 원소가 다른 정점에 놓인다.
TEST(DynamicMeshChange_CornersAndTrianglesMustAgree) {
    SystemAllocator allocator;
    DynamicMesh start(allocator);
    BuildGrid(start, 2, 1);
    REQUIRE(start.Attributes().EnableNormals());
    const auto setNormals = [](DynamicMesh& mesh) noexcept {
        MeshNormalOverlay& normals = *mesh.Attributes().Normals();
        MeshIndexTriple elements;
        for (uint32& element : elements.ids) {
            const auto added = normals.AddElement(Vec3(0, 0, 1));
            REQUIRE(added);
            element = added.Value();
        }

        REQUIRE(normals.SetTriangle(1, elements) == MeshEditStatus::Ok);
    };
    DynamicMesh reversed(allocator);
    REQUIRE(reversed.CopyFrom(start) && reversed.ReverseTriangle(1) == MeshEditStatus::Ok);
    DynamicMesh shaded(allocator);
    REQUIRE(shaded.CopyFrom(start));
    setNormals(shaded);

    MeshChange reverse(allocator);
    MeshChange shade(allocator);
    REQUIRE(reverse.Capture(start, reversed) && shade.Capture(start, shaded));
    DynamicMesh mesh(allocator);
    REQUIRE(mesh.CopyFrom(shaded));
    CHECK(reverse.Apply(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(IsSound(mesh) && IsExactlySame(mesh, shaded));
    REQUIRE(mesh.CopyFrom(reversed));
    CHECK(shade.Apply(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(IsSound(mesh) && IsExactlySame(mesh, reversed));
}

// 켤 층의 값을 둘 삼각형이나 정점이 없으면 거부한다.
TEST(DynamicMeshChange_AddedValuesNeedTheirOwners) {
    SystemAllocator allocator;
    DynamicMesh start(allocator);
    BuildGrid(start, 2, 1);
    const uint32 loose = AddPoint(start, 9, 9, 9);
    DynamicMesh materials(allocator);
    REQUIRE(materials.CopyFrom(start) && materials.Attributes().EnableMaterialIds());
    REQUIRE(materials.Attributes().MaterialIds()->Set(3, 5) == MeshEditStatus::Ok);
    DynamicMesh weights(allocator);
    REQUIRE(weights.CopyFrom(start) && weights.Attributes().SetWeightLayerCount(1));
    REQUIRE(weights.Attributes().WeightLayer(0)->Set(loose, 0.5f) == MeshEditStatus::Ok);
    MeshChange material(allocator);
    MeshChange weight(allocator);
    REQUIRE(material.Capture(start, materials) && weight.Capture(start, weights));

    DynamicMesh mesh(allocator);
    REQUIRE(mesh.CopyFrom(start) && mesh.RemoveTriangle(3) == MeshEditStatus::Ok);
    CHECK(material.Apply(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.Attributes().MaterialIds() == nullptr);
    REQUIRE(mesh.CopyFrom(start) && mesh.RemoveVertex(loose) == MeshEditStatus::Ok);
    CHECK(weight.Apply(mesh).Error() == ErrorCode::InvalidArgument);
    CHECK(mesh.Attributes().WeightLayerCount() == 0);
    CHECK(material.Apply(mesh) && mesh.Attributes().MaterialIds()->Get(3) == 5);
}

TEST(DynamicMeshChange_RevertedIdsAreReusedFromTheSmallest) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    DynamicMesh start(allocator);
    REQUIRE(start.CopyFrom(mesh));
    for (uint32 index = 0; index < 5; ++index) {
        (void)AddPoint(mesh, index, 0, 5);
    }

    MeshChange change(allocator);
    REQUIRE(change.Capture(start, mesh) && change.Revert(mesh));
    CHECK(mesh.VertexCount() == 4 && mesh.VertexIdLimit() == 9);
    CHECK(AddPoint(mesh, 0, 0, 0) == 4 && AddPoint(mesh, 0, 0, 0) == 5);
}

// 메시를 통째로 갈아 끼운 것과 번호를 당긴 것도 같은 기록이다.
TEST(DynamicMeshChange_ReplacesTheWholeMesh) {
    SystemAllocator allocator;
    DynamicMesh grid(allocator);
    BuildGrid(grid, 3, 3);
    FillLayers(grid);
    DynamicMesh ball(allocator);
    BuildOctahedron(ball);
    MeshChange change(allocator);
    REQUIRE(change.Capture(grid, ball));
    DynamicMesh mesh(allocator);
    REQUIRE(mesh.CopyFrom(grid) && change.Apply(mesh));
    CHECK(IsSound(mesh) && IsExactlySame(mesh, ball));
    REQUIRE(change.Revert(mesh));
    CHECK(IsSound(mesh) && IsExactlySame(mesh, grid));

    MeshChange moved(Move(change));
    CHECK(change.IsEmpty() && !moved.IsEmpty() && moved.Apply(mesh));
    CHECK(IsExactlySame(mesh, ball));
}

TEST(DynamicMeshChange_OutOfMemoryChangesNothing) {
    SystemAllocator system;
    DynamicMesh small(system);
    BuildGrid(small, 1, 1);
    DynamicMesh large(system);
    BuildGrid(large, 4, 4);
    FillLayers(large);
    MeshChange change(system);
    REQUIRE(change.Capture(small, large));
    CheckFailures(
        15, [](DynamicMesh& mesh) noexcept { BuildGrid(mesh, 1, 1); },
        [&](DynamicMesh& mesh) noexcept {
            const auto applied = change.Apply(mesh);
            CHECK(!applied || IsExactlySame(mesh, large));
            return applied ? ErrorCode::None : applied.Error();
        });

    // 켜 둔 코너 층의 원소 자리만 모자란다.
    const auto enable = [](DynamicMesh& mesh) noexcept {
        BuildGrid(mesh, 1, 1);
        REQUIRE(mesh.Attributes().EnableNormals() && mesh.Attributes().EnableColors());
    };
    DynamicMesh plain(system);
    enable(plain);
    DynamicMesh shaded(system);
    REQUIRE(shaded.CopyFrom(plain) && shaded.Attributes().Normals()->CreatePerVertex());
    REQUIRE(shaded.Attributes().Colors()->CreatePerVertex() && change.Capture(plain, shaded));
    CheckFailures(2, enable, [&](DynamicMesh& mesh) noexcept {
        const auto applied = change.Apply(mesh);
        CHECK(!applied || IsExactlySame(mesh, shaded));
        return applied ? ErrorCode::None : applied.Error();
    });

    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 400 && !finished; ++attempt) {
        test::NFailAllocator allocator(system);
        MeshChange kept(allocator);
        DynamicMesh moved(system);
        REQUIRE(moved.CopyFrom(small));
        REQUIRE(moved.SetPosition(0, Vec3d(1, 2, 3)) == MeshEditStatus::Ok);
        REQUIRE(kept.Capture(small, moved));
        allocator.FailOnAttempt(attempt);
        const auto captured = kept.Capture(small, large);
        allocator.DisableFailure();
        finished = captured.IsOk();
        failures += finished ? 0 : 1;
        CHECK(finished || captured.Error() == ErrorCode::OutOfMemory);
        // 실패하면 전에 담은 것이 그대로다.
        DynamicMesh target(system);
        REQUIRE(target.CopyFrom(small) && kept.Apply(target));
        CHECK(IsExactlySame(target, finished ? large : moved));
    }

    CHECK(finished && failures >= 30);
}

} // namespace dynamic_mesh_change_tests_file
