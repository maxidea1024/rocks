// 속성 층을 켜고 값을 정하는 시험이다(Docs/Design/DynamicMesh 5.5절).
#include "DynamicMeshFailures.h"
#include "DynamicMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_attribute_tests_file {

using namespace rocks::dynamic_mesh_test;

float NotANumber() noexcept {
    return platform::PlatformMath::QuietNaN<float>();
}

// 모든 종류의 층을 켜고 값을 채운다.
void FillLayers(DynamicMesh& mesh) noexcept {
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.SetUvLayerCount(2) && attributes.EnableNormals());
    REQUIRE(attributes.EnableTangents() && attributes.EnableColors());
    REQUIRE(attributes.EnableMaterialIds() && attributes.SetGroupLayerCount(1));
    REQUIRE(attributes.SetWeightLayerCount(1));
    REQUIRE(attributes.UvLayer(1)->CreatePerVertex() && attributes.Normals()->CreatePerVertex());
    REQUIRE(attributes.Tangents()->CreatePerVertex() && attributes.Colors()->CreatePerVertex());
    for (const uint32 element : attributes.UvLayer(1)->Elements()) {
        const Vec3d& position = mesh.Position(attributes.UvLayer(1)->ElementVertex(element));
        const Vec2 value(static_cast<float>(position.x), static_cast<float>(position.y));
        CHECK(attributes.UvLayer(1)->SetValue(element, value) == MeshEditStatus::Ok);
    }

    for (const uint32 triangle : mesh.Triangles()) {
        CHECK(attributes.MaterialIds()->Set(triangle, triangle + 10) == MeshEditStatus::Ok);
        CHECK(attributes.GroupLayer(0)->Set(triangle, triangle + 20) == MeshEditStatus::Ok);
    }

    for (const uint32 vertex : mesh.Vertices()) {
        const float weight = static_cast<float>(vertex) + 0.5f;
        CHECK(attributes.WeightLayer(0)->Set(vertex, weight) == MeshEditStatus::Ok);
    }
}

TEST(DynamicMeshAttributes_LayersStartOff) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    MeshAttributes& attributes = mesh.Attributes();
    CHECK(attributes.UvLayerCount() == 0 && attributes.UvLayer(0) == nullptr);
    CHECK(attributes.Normals() == nullptr && attributes.Tangents() == nullptr);
    CHECK(attributes.Colors() == nullptr && attributes.MaterialIds() == nullptr);
    CHECK(attributes.GroupLayer(0) == nullptr && attributes.WeightLayer(0) == nullptr);

    const uint64 version = mesh.AttributeVersion();
    REQUIRE(attributes.EnableNormals());
    MeshNormalOverlay* const normals = attributes.Normals();
    REQUIRE(normals != nullptr);
    CHECK(mesh.AttributeVersion() > version);
    // 다시 켜면 그대로다.
    const uint64 enabled = mesh.AttributeVersion();
    REQUIRE(attributes.EnableNormals());
    CHECK(attributes.Normals() == normals && mesh.AttributeVersion() == enabled);

    CHECK(attributes.SetUvLayerCount(9).Error() == ErrorCode::InvalidArgument);
    REQUIRE(attributes.SetUvLayerCount(MeshAttributes::MaxUvLayers));
    MeshUvOverlay* const first = attributes.UvLayer(0);
    REQUIRE(first->AddElement(Vec2(1, 2)));
    // 없앨 층에서 여러 번 센 버전도 잃지 않는다.
    for (uint32 count = 0; count < 5; ++count) {
        REQUIRE(attributes.UvLayer(7)->AddElement(Vec2(1, 2)));
    }

    const uint64 filled = mesh.AttributeVersion();
    REQUIRE(attributes.SetUvLayerCount(1));
    // 다른 층을 없애도 포인터와 값이 남는다. 버전은 되돌아가지 않는다.
    CHECK(attributes.UvLayer(0) == first && first->ElementCount() == 1);
    CHECK(attributes.UvLayer(1) == nullptr && mesh.AttributeVersion() > filled);
    attributes.DisableNormals();
    CHECK(attributes.Normals() == nullptr);
    const uint64 disabled = mesh.AttributeVersion();
    attributes.DisableNormals();
    CHECK(mesh.AttributeVersion() == disabled);
}

TEST(DynamicMeshAttributes_NamedLayersAreFoundByName) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    MeshAttributes& attributes = mesh.Attributes();
    CHECK(attributes.SkinLayer(0) == nullptr && attributes.MorphLayer(0) == nullptr);
    CHECK(attributes.FindSkinLayer("") == InvalidMeshId);
    const auto weights = attributes.AddSkinLayer("");
    const auto low = attributes.AddSkinLayer("Low");
    REQUIRE(weights && low);
    CHECK(weights.Value() == 0 && low.Value() == 1);
    const uint64 version = mesh.AttributeVersion();
    const auto again = attributes.AddSkinLayer("LOW");
    REQUIRE(again);
    CHECK(again.Value() == 1 && mesh.AttributeVersion() == version);
    CHECK(attributes.AddMorphLayer("").Error() == ErrorCode::InvalidArgument);
    CHECK(attributes.AddMorphLayer("\xFF").Error() == ErrorCode::InvalidArgument);
    REQUIRE(attributes.AddMorphLayer("Smile") && attributes.AddMorphLayer("Frown"));
    CHECK(attributes.MorphLayerCount() == 2 && mesh.AttributeVersion() > version);

    MeshMorphLayer* const frown = attributes.MorphLayer(1);
    CHECK(frown->Set(1, Vec3(1, 2, 3)) == MeshEditStatus::Ok);
    CHECK(frown->Set(9, Vec3()) == MeshEditStatus::NotAVertex);
    CHECK(frown->Set(1, Vec3(0, NotANumber(), 0)) == MeshEditStatus::InvalidValue);
    CHECK(attributes.SkinLayer(0)->Set(9, {}) == MeshEditStatus::NotAVertex);
    CHECK(attributes.RenameMorphLayer(0, "frown").Error() == ErrorCode::InvalidArgument);
    CHECK(attributes.RenameMorphLayer(0, "").Error() == ErrorCode::InvalidArgument);
    CHECK(attributes.RenameMorphLayer(2, "Grin").Error() == ErrorCode::InvalidArgument);
    // 대소문자만 바꿀 수 있다.
    REQUIRE(attributes.RenameMorphLayer(1, "FROWN"));
    CHECK(frown->Name() == "FROWN");

    const uint64 filled = mesh.AttributeVersion();
    CHECK(attributes.RemoveMorphLayer(0) && !attributes.RemoveMorphLayer(1));
    // 남은 층은 포인터와 값이 그대로다.
    CHECK(attributes.MorphLayer(0) == frown && frown->Get(1) == Vec3(1, 2, 3));
    CHECK(mesh.AttributeVersion() > filled && attributes.FindMorphLayer("Smile") == InvalidMeshId);
}

TEST(DynamicMeshAttributes_NamedLayersAreMixed) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.AddSkinLayer("") && attributes.AddMorphLayer("Smile"));
    MeshSkinLayer& skin = *attributes.SkinLayer(0);
    MeshMorphLayer& morph = *attributes.MorphLayer(0);
    const MeshBoneWeight first[] = {{1, 1}};
    const MeshBoneWeight second[] = {{2, 1}};
    // 삼각형 0은 [0, 2, 1]이다. 정점 3은 비워 둔다.
    (void)skin.Set(0, MeshBoneWeights::From(first));
    (void)skin.Set(1, MeshBoneWeights::From(second));
    (void)skin.Set(2, MeshBoneWeights::From(second));
    (void)morph.Set(0, Vec3(4, 0, 0));
    MeshEdgeSplit split;
    REQUIRE(mesh.SplitEdge(mesh.FindEdge(0, 1), 0.5, split) == MeshEditStatus::Ok);
    const MeshBoneWeights middle = skin.Get(split.newVertex);
    CHECK(middle.Count() == 2 && middle.WeightOf(1) + middle.WeightOf(2) == MeshBoneWeights::Total);
    CHECK(middle.WeightOf(1) >= 32767 && middle.WeightOf(1) <= 32768);
    CHECK(morph.Get(split.newVertex) == Vec3(2, 0, 0));
    // 비어 있는 정점은 섞지 않는다.
    REQUIRE(mesh.SplitEdge(mesh.FindEdge(1, 3), 0.5, split) == MeshEditStatus::Ok);
    CHECK(skin.Get(split.newVertex) == MeshBoneWeights::From(second));
    CHECK(IsSound(mesh));
}

// 이름이 같은 층끼리 잇는다. 한쪽에만 있는 층은 켜고, 없던 쪽은 비어 있다.
TEST(DynamicMeshAttributes_AppendJoinsNamedLayers) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    DynamicMesh other(allocator);
    BuildGrid(mesh, 1, 1);
    BuildGrid(other, 1, 1);
    REQUIRE(mesh.Attributes().AddMorphLayer("Smile") && mesh.Attributes().AddMorphLayer("Frown"));
    REQUIRE(other.Attributes().AddMorphLayer("Blink") && other.Attributes().AddMorphLayer("smile"));
    REQUIRE(other.Attributes().AddSkinLayer("Low"));
    (void)mesh.Attributes().MorphLayer(1)->Set(0, Vec3(1, 0, 0));
    (void)other.Attributes().MorphLayer(0)->Set(0, Vec3(2, 0, 0));
    (void)other.Attributes().MorphLayer(1)->Set(0, Vec3(3, 0, 0));
    MeshAppendOffsets offsets;
    REQUIRE(mesh.Append(other, offsets));
    const MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.MorphLayerCount() == 3 && attributes.SkinLayerCount() == 1);
    CHECK(attributes.MorphLayer(2)->Name() == "Blink" && attributes.SkinLayer(0)->Name() == "Low");
    CHECK(attributes.MorphLayer(0)->Get(offsets.vertex) == Vec3(3, 0, 0));
    CHECK(attributes.MorphLayer(1)->Get(0) == Vec3(1, 0, 0));
    CHECK(attributes.MorphLayer(1)->Get(offsets.vertex) == Vec3());
    CHECK(attributes.MorphLayer(2)->Get(0) == Vec3());
    CHECK(attributes.MorphLayer(2)->Get(offsets.vertex) == Vec3(2, 0, 0));
    CHECK(IsSound(mesh));
}

TEST(DynamicMeshAttributes_SetsCornerValues) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.Attributes().SetUvLayerCount(1));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    uint32 elements[5];
    for (uint32 index = 0; index < 5; ++index) {
        auto added = uv.AddElement(Vec2(static_cast<float>(index), 1.0f));
        REQUIRE(added);
        elements[index] = added.Value();
        CHECK(uv.ElementVertex(elements[index]) == InvalidMeshId);
    }

    CHECK(uv.AddElement(Vec2(NotANumber(), 0)).Error() == ErrorCode::InvalidArgument);
    // 삼각형 0은 [0, 2, 1], 1은 [1, 2, 3]이다.
    REQUIRE(uv.SetTriangle(0, {{elements[0], elements[2], elements[1]}}) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && uv.IsTriangleSet(0) && !uv.IsTriangleSet(1));
    CHECK(uv.ElementVertex(elements[2]) == 2 && uv.ElementUseCount(elements[2]) == 1);
    CHECK(uv.ElementAt(0, 2) == elements[2] && uv.ElementAt(0, 3) == InvalidMeshId);
    CHECK(uv.ElementAt(1, 2) == InvalidMeshId);

    const uint64 version = mesh.AttributeVersion();
    CHECK(uv.SetTriangle(7, {{0, 1, 2}}) == MeshEditStatus::NotATriangle);
    CHECK(uv.SetTriangle(1, {{elements[1], elements[2], 77}}) == MeshEditStatus::NotAnElement);
    CHECK(uv.SetTriangle(1, {{elements[0], elements[2], elements[3]}}) ==
          MeshEditStatus::ElementOfOtherVertex);
    CHECK(uv.SetTriangle(1, {{elements[3], elements[2], elements[3]}}) ==
          MeshEditStatus::ElementOfOtherVertex);
    CHECK(uv.UnsetTriangle(7) == MeshEditStatus::NotATriangle);
    CHECK(uv.SetValue(77, Vec2(0, 0)) == MeshEditStatus::NotAnElement);
    CHECK(uv.SetValue(elements[0], Vec2(0, NotANumber())) == MeshEditStatus::InvalidValue);
    CHECK(mesh.AttributeVersion() == version);

    REQUIRE(uv.SetTriangle(1, {{elements[1], elements[2], elements[3]}}) == MeshEditStatus::Ok);
    CHECK(uv.ElementUseCount(elements[2]) == 2 && !uv.IsSeamEdge(mesh.FindEdge(1, 2)));
    // 같은 원소를 다시 정해도 사이에 없어지지 않는다.
    REQUIRE(uv.SetTriangle(1, {{elements[1], elements[2], elements[3]}}) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && uv.GetValue(elements[3]) == Vec2(3, 1));
    REQUIRE(uv.UnsetTriangle(1) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && !uv.IsElement(elements[3]) && uv.IsElement(elements[4]));
    CHECK(uv.RemoveUnusedElements() == 1 && uv.RemoveUnusedElements() == 0);
    CHECK(uv.ElementCount() == 3 && mesh.AttributeVersion() > version);
    CHECK(mesh.TopologyVersion() == 6);
}

TEST(DynamicMeshAttributes_KnowsSeams) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    REQUIRE(mesh.Attributes().SetUvLayerCount(1));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    // 왼쪽 두 칸과 오른쪽 두 칸 사이, 곧 정점 1-4-7에 이음매를 둔다.
    REQUIRE(uv.CreateFromPredicate([&](uint32, uint32 first, uint32 second) noexcept {
        return (mesh.TriangleCentroid(first).x < 1.0) == (mesh.TriangleCentroid(second).x < 1.0);
    }));
    CHECK(IsSound(mesh) && uv.ElementCount() == 12);
    for (const uint32 edge : mesh.Edges()) {
        const MeshIndexPair ends = mesh.EdgeVertices(edge);
        const bool middle = mesh.Position(ends[0]).x == 1.0 && mesh.Position(ends[1]).x == 1.0;
        CHECK(uv.IsSeamEdge(edge) == middle && !uv.IsSeamEndEdge(edge));
    }

    for (const uint32 vertex : mesh.Vertices()) {
        CHECK(uv.IsSeamVertex(vertex) == (mesh.Position(vertex).x == 1.0));
    }

    Array<uint32> elements(allocator);
    REQUIRE(uv.VertexElements(4, elements));
    REQUIRE(elements.Size() == 2);
    // 가운데 정점의 두 원소를 합치면 이음매가 4에서 끝난다.
    REQUIRE(uv.MergeElements(elements[0], elements[1]) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && uv.ElementCount() == 11 && uv.ElementUseCount(elements[0]) == 6);
    CHECK(uv.IsSeamEndEdge(mesh.FindEdge(1, 4)) && uv.IsSeamEdge(mesh.FindEdge(1, 4)));
    CHECK(uv.IsSeamVertex(4));
    CHECK(uv.MergeElements(elements[0], elements[0]) == MeshEditStatus::InvalidValue);
    CHECK(uv.MergeElements(elements[0], elements[1]) == MeshEditStatus::NotAnElement);
    CHECK(uv.MergeElements(elements[0], uv.ElementAt(0, 0)) ==
          MeshEditStatus::ElementOfOtherVertex);

    // 한쪽에만 값이 있어도 이음매다. 둘 다 없으면 아니다.
    const MeshIndexPair sides = mesh.EdgeTriangles(mesh.FindEdge(3, 4));
    REQUIRE(uv.UnsetTriangle(sides[0]) == MeshEditStatus::Ok);
    CHECK(uv.IsSeamEdge(mesh.FindEdge(3, 4)) && !uv.IsSeamEndEdge(mesh.FindEdge(3, 4)));
    REQUIRE(uv.UnsetTriangle(sides[1]) == MeshEditStatus::Ok);
    CHECK(!uv.IsSeamEdge(mesh.FindEdge(3, 4)) && IsSound(mesh));
}

TEST(DynamicMeshAttributes_PredicateFollowsClosedFans) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildFan(mesh, 6, true);
    REQUIRE(mesh.Attributes().EnableNormals());
    MeshNormalOverlay& normals = *mesh.Attributes().Normals();
    REQUIRE(normals.CreateFromPredicate([](uint32, uint32, uint32) noexcept { return true; }));
    CHECK(IsSound(mesh) && normals.ElementCount() == mesh.VertexCount());
    // 한 자리만 끊으면 가운데는 여전히 하나다. 끊긴 모서리의 바깥 정점만 둘이 된다.
    const MeshIndexPair cut = mesh.EdgeTriangles(mesh.FindEdge(0, 1));
    const auto isCut = [&](uint32 first, uint32 second) noexcept {
        return cut.Contains(first) && cut.Contains(second);
    };
    REQUIRE(normals.CreateFromPredicate(
        [&](uint32, uint32 first, uint32 second) noexcept { return !isCut(first, second); }));
    CHECK(IsSound(mesh) && normals.ElementCount() == mesh.VertexCount() + 1);
    CHECK(normals.IsSeamEndEdge(mesh.FindEdge(0, 1)));
    // 두 자리를 끊으면 가운데도 둘이다.
    const MeshIndexPair other = mesh.EdgeTriangles(mesh.FindEdge(0, 4));
    REQUIRE(normals.CreateFromPredicate([&](uint32, uint32 first, uint32 second) noexcept {
        return !isCut(first, second) && !(other.Contains(first) && other.Contains(second));
    }));
    CHECK(IsSound(mesh) && normals.ElementCount() == mesh.VertexCount() + 3);
    CHECK(normals.ElementUseCount(normals.ElementAt(cut[0], 0)) == 3);
    REQUIRE(normals.CreateFromPredicate([](uint32, uint32, uint32) noexcept { return false; }));
    CHECK(IsSound(mesh) && normals.ElementCount() == mesh.TriangleCount() * 3);
    for (const uint32 element : normals.Elements()) {
        CHECK(normals.GetValue(element) == Vec3(0, 0, 0));
    }
}

TEST(DynamicMeshAttributes_SplitsElements) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildFan(mesh, 4, true);
    REQUIRE(mesh.Attributes().EnableColors());
    MeshColorOverlay& colors = *mesh.Attributes().Colors();
    REQUIRE(colors.CreatePerVertex());
    const uint32 center = colors.ElementAt(0, 0);
    REQUIRE(colors.SetValue(center, Vec4(1, 2, 3, 4)) == MeshEditStatus::Ok);
    uint32 created = InvalidMeshId;
    const uint32 some[3] = {0, 1, 0};
    const uint32 missing[1] = {77};
    CHECK(colors.SplitElement(77, some, created) == MeshEditStatus::NotAnElement);
    CHECK(colors.SplitElement(center, Span<const uint32>(), created) ==
          MeshEditStatus::InvalidValue);
    CHECK(colors.SplitElement(center, missing, created) == MeshEditStatus::NotATriangle);
    CHECK(colors.SplitElement(colors.ElementAt(0, 1), some, created) ==
          MeshEditStatus::InvalidValue);
    CHECK(created == InvalidMeshId);
    REQUIRE(colors.SplitElement(center, some, created) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && colors.GetValue(created) == Vec4(1, 2, 3, 4));
    CHECK(colors.ElementUseCount(created) == 2 && colors.ElementUseCount(center) == 2);
    // 남은 것을 모두 옮기면 원래 원소는 없어진다.
    const uint32 rest[2] = {2, 3};
    uint32 last = InvalidMeshId;
    REQUIRE(colors.SplitElement(center, rest, last) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && !colors.IsElement(center) && colors.ElementUseCount(last) == 2);
}

TEST(DynamicMeshAttributes_SplitsBowties) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildFan(mesh, 6, true);
    // 가운데 정점에 떨어진 삼각형을 하나 더 붙인다.
    const uint32 lone = AddFace(mesh, 0, AddPoint(mesh, 0, 0, 5), AddPoint(mesh, 1, 0, 5));
    REQUIRE(mesh.Attributes().EnableColors());
    MeshColorOverlay& colors = *mesh.Attributes().Colors();
    REQUIRE(colors.CreatePerVertex());
    const uint32 center = colors.ElementAt(0, 0);
    REQUIRE(colors.SetValue(center, Vec4(1, 2, 3, 4)) == MeshEditStatus::Ok);
    CHECK(colors.ElementUseCount(center) == 7);
    REQUIRE(colors.SplitBowties());
    CHECK(IsSound(mesh) && colors.ElementAt(lone, 0) != colors.ElementAt(0, 0));
    CHECK(colors.GetValue(colors.ElementAt(lone, 0)) == Vec4(1, 2, 3, 4));
    CHECK(colors.ElementUseCount(colors.ElementAt(0, 0)) == 6);
    // 더 나눌 것이 없으면 그대로다.
    const uint64 version = mesh.AttributeVersion();
    REQUIRE(colors.SplitBowties());
    CHECK(mesh.AttributeVersion() == version);

    // 닫힌 둘레에서 마주 보는 두 삼각형이 값을 잃으면 남은 넷이 둘씩 끊긴다.
    Array<uint32> around(allocator);
    Array<MeshFan> fans(allocator);
    REQUIRE(mesh.VertexFans(0, around, fans));
    const MeshFan& ring = fans[0].closed ? fans[0] : fans[1];
    REQUIRE(ring.count == 6);
    REQUIRE(colors.UnsetTriangle(around[ring.first + 1]) == MeshEditStatus::Ok);
    REQUIRE(colors.UnsetTriangle(around[ring.first + 4]) == MeshEditStatus::Ok);
    REQUIRE(colors.SplitBowties());
    CHECK(IsSound(mesh));
    const auto at = [&](uint32 step) noexcept {
        return colors.ElementAt(around[ring.first + step], 0);
    };
    CHECK(at(2) == at(3) && at(5) == at(0) && at(2) != at(5));
}

TEST(DynamicMeshAttributes_FollowCopiesAndMoves) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    FillLayers(mesh);
    REQUIRE(mesh.RemoveTriangle(3) == MeshEditStatus::Ok);
    DynamicMesh copy(allocator);
    REQUIRE(copy.CopyFrom(mesh));
    CHECK(IsSound(copy) && IsSameMesh(copy, mesh) && IsSameAttributes(copy, mesh));

    // 층의 포인터가 가리키는 메시도 함께 옮겨진다.
    const uint64 copyVersion = copy.AttributeVersion();
    DynamicMesh moved(allocator);
    REQUIRE(moved.Attributes().EnableColors());
    const uint64 movedVersion = moved.AttributeVersion();
    moved = Move(copy);
    CHECK(moved.AttributeVersion() > movedVersion && copy.AttributeVersion() > copyVersion);
    CHECK(IsSameAttributes(moved, mesh) && copy.Attributes().Colors() == nullptr);
    REQUIRE(mesh.RemoveTriangle(0) == MeshEditStatus::Ok);
    CHECK(moved.Attributes().MaterialIds()->Set(0, 5) == MeshEditStatus::Ok);
    CHECK(moved.Attributes().UvLayer(1)->UnsetTriangle(0) == MeshEditStatus::Ok);
    CHECK(mesh.Attributes().MaterialIds()->Set(0, 5) == MeshEditStatus::NotATriangle);
    const uint64 before = moved.AttributeVersion();
    DynamicMesh built(Move(moved));
    CHECK(built.AttributeVersion() == before && moved.AttributeVersion() > before);
    CHECK(built.Attributes().WeightLayer(0)->Set(0, 1.0f) == MeshEditStatus::Ok && IsSound(built));

    // 빈 메시도 켜 둔 층을 베낀다. 지워도 층은 남는다.
    built.Clear();
    CHECK(IsSound(built) && built.Attributes().UvLayer(1)->ElementCount() == 0);
    DynamicMesh empty(allocator);
    REQUIRE(empty.CopyFrom(built));
    CHECK(empty.Attributes().UvLayerCount() == 2 && empty.Attributes().Normals() != nullptr);
}

TEST(DynamicMeshAttributes_AppendJoinsLayers) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.Attributes().SetUvLayerCount(1) && mesh.Attributes().EnableNormals());
    REQUIRE(mesh.Attributes().Normals()->CreatePerVertex());
    DynamicMesh other(allocator);
    BuildGrid(other, 1, 1);
    FillLayers(other);
    MeshAppendOffsets offsets;
    REQUIRE(mesh.Append(other, offsets));
    CHECK(IsSound(mesh));
    const MeshAttributes& attributes = mesh.Attributes();
    const MeshAttributes& source = other.Attributes();
    CHECK(attributes.UvLayerCount() == 2 && attributes.Normals()->ElementCount() == 8);
    REQUIRE(attributes.UvLayer(1) != nullptr && attributes.MaterialIds() != nullptr);
    CHECK(!attributes.UvLayer(1)->IsTriangleSet(0) && attributes.MaterialIds()->Get(0) == 0);
    for (const uint32 triangle : other.Triangles()) {
        const uint32 joined = offsets.triangle + triangle;
        CHECK(attributes.MaterialIds()->Get(joined) == source.MaterialIds()->Get(triangle));
        CHECK(attributes.GroupLayer(0)->Get(joined) == source.GroupLayer(0)->Get(triangle));
        for (const uint32 vertex : other.TriangleVertices(triangle).ids) {
            const uint32 mine = attributes.UvLayer(1)->ElementAt(joined, offsets.vertex + vertex);
            const uint32 theirs = source.UvLayer(1)->ElementAt(triangle, vertex);
            CHECK(attributes.UvLayer(1)->GetValue(mine) == source.UvLayer(1)->GetValue(theirs));
        }
    }

    for (const uint32 vertex : other.Vertices()) {
        CHECK(attributes.WeightLayer(0)->Get(offsets.vertex + vertex) ==
              source.WeightLayer(0)->Get(vertex));
    }

    REQUIRE(mesh.Append(mesh, offsets));
    CHECK(IsSound(mesh) && mesh.Attributes().Normals()->ElementCount() == 16);
}

TEST(DynamicMeshAttributes_CompactFollowsIds) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    FillLayers(mesh);
    REQUIRE(mesh.RemoveVertex(0) == MeshEditStatus::Ok);
    DynamicMesh before(allocator);
    REQUIRE(before.CopyFrom(mesh));
    MeshCompactMap map(allocator);
    REQUIRE(mesh.Compact(&map));
    CHECK(IsSound(mesh));
    const MeshAttributes& now = mesh.Attributes();
    const MeshAttributes& old = before.Attributes();
    for (const uint32 triangle : before.Triangles()) {
        const uint32 moved = map.triangles[triangle];
        CHECK(now.MaterialIds()->Get(moved) == old.MaterialIds()->Get(triangle));
        CHECK(now.UvLayer(1)->TriangleElements(moved) ==
              old.UvLayer(1)->TriangleElements(triangle));
    }

    for (const uint32 vertex : before.Vertices()) {
        CHECK(now.WeightLayer(0)->Get(map.vertices[vertex]) == old.WeightLayer(0)->Get(vertex));
    }

    // 당긴 뒤 새로 더한 요소에는 옛 값이 남지 않는다.
    const uint32 vertex = AddPoint(mesh, 9, 9, 9);
    CHECK(now.WeightLayer(0)->Get(vertex) == 0.0f);
}

TEST(DynamicMeshAttributes_NewElementsStartEmpty) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    FillLayers(mesh);
    const MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
    CHECK(!mesh.IsVertex(3) && IsSound(mesh));
    // 지운 번호를 다시 쓴다.
    CHECK(AddPoint(mesh, 1, 1, 0) == 3 && attributes.WeightLayer(0)->Get(3) == 0.0f);
    CHECK(AddFace(mesh, 1, 2, 3) == 1 && attributes.MaterialIds()->Get(1) == 0);
    CHECK(attributes.GroupLayer(0)->Get(1) == 0 && !attributes.UvLayer(1)->IsTriangleSet(1));

    // 정점을 바꾸면 코너 값만 없어진다.
    REQUIRE(mesh.SetTriangle(0, {{0, 3, 1}}, IsolatedVertices::Keep) == MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && attributes.MaterialIds()->Get(0) == 10);
    CHECK(!attributes.UvLayer(1)->IsTriangleSet(0) && attributes.UvLayer(1)->ElementCount() == 0);
    CHECK(mesh.Attributes().MaterialIds()->Set(9, 1) == MeshEditStatus::NotATriangle);
    CHECK(mesh.Attributes().WeightLayer(0)->Set(9, 1.0f) == MeshEditStatus::NotAVertex);
    CHECK(mesh.Attributes().WeightLayer(0)->Set(0, NotANumber()) == MeshEditStatus::InvalidValue);
}

TEST(DynamicMeshAttributes_InsertedIdsLeaveRoom) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    FillLayers(mesh);
    REQUIRE(mesh.InsertVertex(5000, Vec3d(3, 0, 0)) == MeshEditStatus::Ok);
    REQUIRE(mesh.InsertVertex(5002, Vec3d(3, 3, 0)) == MeshEditStatus::Ok);
    REQUIRE(mesh.InsertTriangle(7000, {{1, 5000, 5002}}) == MeshEditStatus::Ok);
    MeshAttributes& attributes = mesh.Attributes();
    CHECK(attributes.WeightLayer(0)->Get(5002) == 0.0f && attributes.MaterialIds()->Get(7000) == 0);
    REQUIRE(attributes.WeightLayer(0)->Set(5002, 2.0f) == MeshEditStatus::Ok);
    REQUIRE(attributes.MaterialIds()->Set(7000, 9) == MeshEditStatus::Ok);
    MeshUvOverlay& uv = *attributes.UvLayer(1);
    uint32 elements[2];
    for (uint32& element : elements) {
        const auto added = uv.AddElement(Vec2(4, 5));
        REQUIRE(added);
        element = added.Value();
    }

    REQUIRE(uv.SetTriangle(7000, {{uv.ElementAt(0, 1), elements[0], elements[1]}}) ==
            MeshEditStatus::Ok);
    CHECK(IsSound(mesh) && attributes.WeightLayer(0)->Get(5002) == 2.0f);
    CHECK(attributes.MaterialIds()->Get(7000) == 9 && !uv.IsTriangleSet(6999));
}

TEST(DynamicMeshAttributes_ReverseKeepsCornerValues) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 1);
    FillLayers(mesh);
    DynamicMesh before(allocator);
    REQUIRE(before.CopyFrom(mesh));
    mesh.ReverseOrientation();
    CHECK(IsSound(mesh));
    const MeshUvOverlay& uv = *mesh.Attributes().UvLayer(1);
    const MeshUvOverlay& old = *before.Attributes().UvLayer(1);
    for (const uint32 triangle : mesh.Triangles()) {
        CHECK(mesh.TriangleVertices(triangle) != before.TriangleVertices(triangle));
        for (const uint32 vertex : mesh.TriangleVertices(triangle).ids) {
            CHECK(uv.ElementAt(triangle, vertex) == old.ElementAt(triangle, vertex));
        }
    }
}

TEST(DynamicMeshAttributes_AppendCountsUnusedElements) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    DynamicMesh other(allocator);
    REQUIRE(mesh.Attributes().SetUvLayerCount(1) && other.Attributes().SetUvLayerCount(1));
    REQUIRE(other.Attributes().UvLayer(0)->AddElement(Vec2(1, 2)));
    const uint64 version = mesh.AttributeVersion();
    MeshAppendOffsets offsets;
    REQUIRE(mesh.Append(other, offsets));
    CHECK(mesh.Attributes().UvLayer(0)->ElementCount() == 1);
    CHECK(mesh.AttributeVersion() > version);
}

TEST(DynamicMeshAttributes_MovedFromMeshStartsSmall) {
    using MeshAccess = rocks::detail::DynamicMeshAccess;
    SystemAllocator allocator;
    DynamicMesh first(allocator);
    REQUIRE(first.Reserve(1000, 1000));
    DynamicMesh second(Move(first));
    REQUIRE(first.Attributes().SetUvLayerCount(1) && second.Attributes().SetUvLayerCount(1));
    CHECK(MeshAccess::Corners(*first.Attributes().UvLayer(0)).Capacity() == 0);
    CHECK(MeshAccess::Corners(*second.Attributes().UvLayer(0)).Capacity() >= 1000);
    DynamicMesh third(allocator);
    third = Move(second);
    REQUIRE(second.Attributes().SetUvLayerCount(1));
    CHECK(MeshAccess::Corners(*second.Attributes().UvLayer(0)).Capacity() == 0);
    // 다시 쓰면 필요한 만큼 자란다.
    BuildGrid(second, 1, 1);
    REQUIRE(second.Attributes().UvLayer(0)->CreatePerVertex());
    CHECK(IsSound(second));
}

TEST(DynamicMeshAttributes_OutOfMemoryChangesNothing) {
    const auto build = [](DynamicMesh& mesh) noexcept {
        BuildGrid(mesh, 1, 1);
        FillLayers(mesh);
        // 가운데 모서리에 이음매가 있는 층을 하나 둔다.
        CHECK(mesh.Attributes().UvLayer(0)->CreateFromPredicate(
            [](uint32, uint32, uint32) noexcept { return false; }));
    };
    CheckFailures(4, build, [](DynamicMesh& mesh) noexcept {
        MeshEdgeSplit split;
        return ToErrorCode(mesh.SplitEdge(mesh.FindEdge(1, 2), 0.5, split));
    });
    CheckFailures(4, build, [](DynamicMesh& mesh) noexcept {
        MeshTrianglePoke poke;
        return ToErrorCode(mesh.PokeTriangle(0, Vec3d(0.5, 0.25, 0.25), poke));
    });
    // 층 0의 원소는 옮겨 가기만 한다. 나머지 층은 원소를 새로 만든다.
    CheckFailures(2, build, [](DynamicMesh& mesh) noexcept {
        const uint32 triangles[1] = {0};
        MeshVertexSplit split;
        return ToErrorCode(mesh.SplitVertex(1, triangles, split));
    });
    CheckFailures(4, build, [](DynamicMesh& mesh) noexcept {
        MeshAppendOffsets offsets;
        const auto appended = mesh.Append(mesh, offsets);
        return appended ? ErrorCode::None : appended.Error();
    });
    // 없던 층을 켜는 붙이기도 실패하면 층이 생기지 않는다.
    CheckFailures(
        4, [](DynamicMesh& mesh) noexcept { BuildGrid(mesh, 1, 1); },
        [&](DynamicMesh& mesh) noexcept {
            SystemAllocator system;
            DynamicMesh other(system);
            build(other);
            MeshAppendOffsets offsets;
            const auto appended = mesh.Append(other, offsets);
            return appended ? ErrorCode::None : appended.Error();
        });
    CheckFailures(2, build, [](DynamicMesh& mesh) noexcept {
        const auto resized = mesh.Attributes().SetUvLayerCount(6);
        return resized ? ErrorCode::None : resized.Error();
    });
    CheckFailures(2, build, [](DynamicMesh& mesh) noexcept {
        const auto created = mesh.Attributes().Normals()->CreatePerVertex();
        return created ? ErrorCode::None : created.Error();
    });
    CheckFailures(2, build, [](DynamicMesh& mesh) noexcept {
        const auto created = mesh.Attributes().Normals()->CreateFromPredicate(
            [](uint32, uint32, uint32) noexcept { return false; });
        return created ? ErrorCode::None : created.Error();
    });
}

} // namespace dynamic_mesh_attribute_tests_file
