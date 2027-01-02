// DynamicMesh를 MeshSource로 쓰는 시험이다(Docs/Design/DynamicMesh 5.6.2절).
#include "MeshConversionTestSupport.h"

#include <Core/Math/RandomStream.h>
#include <DynamicMesh/MeshNormals.h>
#include <DynamicMesh/MeshTangents.h>
#include <DynamicMeshFramework/MeshSourceConversion.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;

namespace mesh_source_write_tests_file {

using namespace rocks::mesh_conversion_test;

template <typename Layer>
bool SameCorner(const Layer& left, const Layer& right, uint32 leftTriangle, uint32 rightTriangle,
                uint32 corner) noexcept {
    const uint32 first = left.TriangleElements(leftTriangle)[corner];
    const uint32 second = right.TriangleElements(rightTriangle)[corner];
    return left.GetValue(first) == right.GetValue(second);
}

TEST(WriteMeshSource_RoundTripsEveryLayer) {
    for (uint64 seed = 1; seed <= 6; ++seed) {
        SystemAllocator allocator;
        RandomStream random(seed);
        DynamicMesh mesh(allocator);
        BuildGrid(mesh, 4, 3);
        MeshAttributes& attributes = mesh.Attributes();
        REQUIRE(attributes.SetUvLayerCount(2) && attributes.EnableColors());
        REQUIRE(attributes.EnableMaterialIds() && attributes.SetGroupLayerCount(2));
        REQUIRE(attributes.SetWeightLayerCount(1));
        for (const uint32 vertex : mesh.Vertices()) {
            Vec3d at = mesh.Position(vertex);
            at.z = static_cast<double>(random.NextUInt32Below(4)) * 0.5;
            REQUIRE(mesh.SetPosition(vertex, at) == MeshEditStatus::Ok);
            REQUIRE(attributes.WeightLayer(0)->Set(vertex, static_cast<float>(vertex)) ==
                    MeshEditStatus::Ok);
        }

        for (const uint32 triangle : mesh.Triangles()) {
            (void)attributes.MaterialIds()->Set(triangle, random.NextUInt32Below(3));
            (void)attributes.GroupLayer(0)->Set(triangle, triangle + 100);
            (void)attributes.GroupLayer(1)->Set(triangle, random.NextUInt32Below(5));
        }

        const auto fill = [&](auto& layer, const auto& make) noexcept {
            const auto shared = [&random](uint32, uint32, uint32) noexcept {
                return random.NextBool();
            };
            CHECK(layer.CreateFromPredicate(shared));
            for (const uint32 element : layer.Elements()) {
                (void)layer.SetValue(element, make(element));
            }
        };
        // 원소마다 값이 달라 읽을 때 저절로 합쳐지지 않는다.
        fill(*attributes.UvLayer(0),
             [](uint32 element) noexcept { return Vec2(static_cast<float>(element), 0.25f); });
        fill(*attributes.UvLayer(1),
             [](uint32 element) noexcept { return Vec2(1.0f, static_cast<float>(element)); });
        fill(*attributes.Colors(),
             [](uint32 element) noexcept { return Vec4(static_cast<float>(element), 0, 1, 0.5f); });
        REQUIRE(ComputeNormalsByAngle(mesh, 20.0) && ComputeTangents(mesh));
        // 본마다의 가중치, 프로필 하나, 일부 정점만 옮기는 morph다.
        REQUIRE(attributes.AddSkinLayer("") && attributes.AddSkinLayer("Simple"));
        REQUIRE(attributes.AddMorphLayer("Smile"));
        for (const uint32 vertex : mesh.Vertices()) {
            const auto weight = static_cast<uint16>(random.NextUInt32Below(1000) + 1);
            const MeshBoneWeight items[] = {{static_cast<uint16>(vertex), weight}, {40, 500}};
            (void)attributes.SkinLayer(0)->Set(vertex, MeshBoneWeights::From(items));
            (void)attributes.SkinLayer(1)->Set(
                vertex, MeshBoneWeights::From(Span<const MeshBoneWeight>(items, vertex % 2)));
            (void)attributes.MorphLayer(0)->Set(
                vertex, vertex % 3 == 0 ? Vec3(0, 0, static_cast<float>(vertex)) : Vec3());
        }

        // 번호에 빈자리를 낸다.
        REQUIRE(mesh.RemoveTriangle(static_cast<uint32>(seed)) == MeshEditStatus::Ok);
        REQUIRE(mesh.RemoveVertex(0) == MeshEditStatus::Ok);
        (void)mesh.RemoveIsolatedVertices();

        MeshSource source(allocator);
        CHECK(source.AddVertex(Vec3(5, 5, 5)));
        REQUIRE(WriteMeshSource(mesh, {}, source));
        CHECK(IsValid(source) && source.Count(MeshElement::Vertex) == mesh.VertexCount());
        CHECK(source.Count(MeshElement::Edge) == mesh.EdgeCount());
        CHECK(source.Count(MeshElement::Polygon) == mesh.TriangleCount());

        DynamicMesh back(allocator);
        MeshReadReport report;
        REQUIRE(ReadMeshSource(source, {}, back, report));
        CHECK(IsSound(back) && back.TriangleCount() == mesh.TriangleCount());
        CHECK(report.removedTriangles == 0 && report.splitTriangles == 0);
        const MeshAttributes& copied = back.Attributes();
        REQUIRE(copied.UvLayerCount() == 2 && copied.GroupLayerCount() == 2);
        CHECK(report.fixedValues == 0 && copied.SkinLayerCount() == 2);
        REQUIRE(copied.FindSkinLayer("") == 0 && copied.FindSkinLayer("simple") == 1);
        REQUIRE(copied.MorphLayerCount() == 1 && copied.FindMorphLayer("Smile") == 0);
        REQUIRE(copied.Normals() && copied.Tangents() && copied.Colors());
        CHECK(copied.UvLayer(0)->ElementCount() == attributes.UvLayer(0)->ElementCount());
        CHECK(copied.UvLayer(1)->ElementCount() == attributes.UvLayer(1)->ElementCount());
        CHECK(copied.Colors()->ElementCount() == attributes.Colors()->ElementCount());
        uint32 next = 0;
        for (const uint32 triangle : mesh.Triangles()) {
            const uint32 now = next++;
            CHECK(copied.MaterialIds()->Get(now) == attributes.MaterialIds()->Get(triangle));
            CHECK(copied.GroupLayer(0)->Get(now) == attributes.GroupLayer(0)->Get(triangle));
            CHECK(copied.GroupLayer(1)->Get(now) == attributes.GroupLayer(1)->Get(triangle));
            for (uint32 corner = 0; corner < 3; ++corner) {
                const uint32 vertex = mesh.TriangleVertices(triangle)[corner];
                const uint32 moved = back.TriangleVertices(now)[corner];
                CHECK(back.Position(moved) == mesh.Position(vertex));
                CHECK(copied.WeightLayer(0)->Get(moved) == attributes.WeightLayer(0)->Get(vertex));
                CHECK(copied.MorphLayer(0)->Get(moved) == attributes.MorphLayer(0)->Get(vertex));
                for (uint32 layer = 0; layer < 2; ++layer) {
                    CHECK(copied.SkinLayer(layer)->Get(moved) ==
                          attributes.SkinLayer(layer)->Get(vertex));
                    CHECK(SameCorner(*attributes.UvLayer(layer), *copied.UvLayer(layer), triangle,
                                     now, corner));
                }

                CHECK(SameCorner(*attributes.Normals(), *copied.Normals(), triangle, now, corner));
                CHECK(
                    SameCorner(*attributes.Tangents(), *copied.Tangents(), triangle, now, corner));
                CHECK(SameCorner(*attributes.Colors(), *copied.Colors(), triangle, now, corner));
            }
        }
    }
}

TEST(WriteMeshSource_MarksHardEdges) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 1);
    MeshSource source(allocator);
    REQUIRE(WriteMeshSource(mesh, {}, source));
    // 코너는 삼각형마다 셋이다. 층이 없으면 속성도 없다.
    CHECK(IsValid(source) && source.Count(MeshElement::Corner) == 12);
    CHECK(source.AttributeCount() == 0 && source.Count(MeshElement::PolygonGroup) == 1);

    REQUIRE(mesh.Attributes().SetGroupLayerCount(1));
    for (const uint32 triangle : mesh.Triangles()) {
        const uint32 side = mesh.TriangleCentroid(triangle).x > 1.0 ? 1 : 0;
        (void)mesh.Attributes().GroupLayer(0)->Set(triangle, side);
    }

    REQUIRE(ComputeNormalsByGroup(mesh, 0) && WriteMeshSource(mesh, {}, source));
    CHECK(IsValid(source) && source.Count(MeshElement::Corner) == 12);
    const uint32 hard = source.FindAttribute(MeshElement::Edge, MeshAttributeName::IsHard);
    REQUIRE(hard != MeshNoAttribute);
    for (uint32 edge = 0; edge < source.Count(MeshElement::Edge); ++edge) {
        const MeshEdgeVertices ends = source.Edges()[edge];
        CHECK(source.BoolValues(hard, 0)[edge] == (ends.first == 1 && ends.second == 4 ? 1 : 0));
    }
}

// 거울 UV가 만나는 자리는 접선에만 이음매가 있다.
TEST(WriteMeshSource_KeepsTangentSeams) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 1);
    REQUIRE(ComputeVertexNormals(mesh) && mesh.Attributes().SetUvLayerCount(1));
    MeshUvOverlay& uv = *mesh.Attributes().UvLayer(0);
    REQUIRE(uv.CreatePerVertex());
    for (const uint32 element : uv.Elements()) {
        const Vec3d& at = mesh.Position(uv.ElementVertex(element));
        (void)uv.SetValue(
            element, Vec2(static_cast<float>(math::Abs(at.x - 1.0)), static_cast<float>(at.y)));
    }

    REQUIRE(ComputeTangents(mesh) && mesh.Attributes().Tangents()->ElementCount() == 8);
    MeshSource source(allocator);
    REQUIRE(WriteMeshSource(mesh, {}, source));
    CHECK(IsValid(source));
    const uint32 sign = source.FindAttribute(MeshElement::Corner, MeshAttributeName::BinormalSign);
    REQUIRE(sign != MeshNoAttribute);
    for (uint32 triangle = 0; triangle < 4; ++triangle) {
        for (const uint32 corner : source.TriangleCorners()[triangle].corners) {
            CHECK(source.GetFloat(sign, 0, corner) == (triangle < 2 ? -1.0f : 1.0f));
        }
    }
}

TEST(WriteMeshSource_FillsMissingValues) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(ComputeVertexNormals(mesh) && mesh.Attributes().EnableColors());
    REQUIRE(mesh.Attributes().Normals()->UnsetTriangle(1) == MeshEditStatus::Ok);
    MeshSource source(allocator);
    REQUIRE(WriteMeshSource(mesh, {}, source));
    CHECK(IsValid(source) && source.Count(MeshElement::Corner) == 6);
    const uint32 normal = source.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    const uint32 color = source.FindAttribute(MeshElement::Corner, MeshAttributeName::Color);
    REQUIRE(normal != MeshNoAttribute && color != MeshNoAttribute);
    for (uint32 triangle = 0; triangle < 2; ++triangle) {
        for (const uint32 corner : source.TriangleCorners()[triangle].corners) {
            CHECK(source.GetVec3(normal, 0, corner) == Vec3(0, 0, triangle == 0 ? 1.0f : 0.0f));
            CHECK(source.GetVec4(color, 0, corner) == Vec4(1, 1, 1, 1));
        }
    }
}

TEST(WriteMeshSource_NamesMaterialSlots) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.Attributes().EnableMaterialIds());
    REQUIRE(mesh.Attributes().MaterialIds()->Set(1, 2) == MeshEditStatus::Ok);
    const StringView names[5] = {"Rock", "Moss", "Snow", "Ice", "Mud"};
    MeshSource source(allocator);
    REQUIRE(WriteMeshSource(mesh, {Span<const StringView>(names, 2)}, source));
    CHECK(IsValid(source) && source.Count(MeshElement::PolygonGroup) == 3);
    CHECK(source.PolygonGroups()[0] == 0 && source.PolygonGroups()[1] == 2);
    const uint32 slot =
        source.FindAttribute(MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName);
    REQUIRE(slot != MeshNoAttribute);
    CHECK(source.NameValue(slot, 0, 1) == "Moss" && source.NameValue(slot, 0, 2).IsEmpty());
    REQUIRE(WriteMeshSource(mesh, {names}, source));
    CHECK(IsValid(source) && source.Count(MeshElement::PolygonGroup) == 5);

    // 고칠 원본의 이름을 그 원본에 다시 쓴다.
    Array<StringView> slots(allocator);
    REQUIRE(ReadMaterialSlotNames(source, slots) && slots.Size() == 5);
    REQUIRE(WriteMeshSource(mesh, {slots.View()}, source));
    REQUIRE(ReadMaterialSlotNames(source, slots) && slots.Size() == 5);
    CHECK(slots[0] == "Rock" && slots[4] == "Mud");
    REQUIRE(WriteMeshSource(mesh, {}, source));
    CHECK(ReadMaterialSlotNames(source, slots) && slots.IsEmpty());
}

TEST(WriteMeshSource_RefusesWhatDoesNotFit) {
    SystemAllocator allocator;
    MeshSource source(allocator);
    CHECK(source.AddVertex(Vec3(5, 5, 5)));
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.SetPosition(3, Vec3d(1.0e300, 0, 0)) == MeshEditStatus::Ok);
    CHECK(WriteMeshSource(mesh, {}, source).Error() == ErrorCode::Overflow);
    REQUIRE(mesh.SetPosition(3, Vec3d(1, 1, 0)) == MeshEditStatus::Ok);
    REQUIRE(mesh.Attributes().EnableMaterialIds());
    REQUIRE(mesh.Attributes().MaterialIds()->Set(1, MeshMaxPolygonGroups) == MeshEditStatus::Ok);
    CHECK(WriteMeshSource(mesh, {}, source).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(mesh.Attributes().MaterialIds()->Set(1, 0) == MeshEditStatus::Ok);
    REQUIRE(mesh.Attributes().SetGroupLayerCount(256));
    CHECK(WriteMeshSource(mesh, {}, source).Error() == ErrorCode::CapacityExceeded);
    CHECK(source.Count(MeshElement::Vertex) == 1);
    REQUIRE(mesh.Attributes().SetGroupLayerCount(255) && WriteMeshSource(mesh, {}, source));
    CHECK(IsValid(source) && source.Count(MeshElement::Vertex) == 4);

    const DynamicMesh empty(allocator);
    REQUIRE(WriteMeshSource(empty, {}, source));
    CHECK(IsValid(source) && source.Count(MeshElement::Vertex) == 0);
    CHECK(source.Count(MeshElement::PolygonGroup) == 0);
}

TEST(WriteMeshSource_OutOfMemoryChangesNothing) {
    SystemAllocator system;
    DynamicMesh mesh(system);
    BuildGrid(mesh, 2, 1);
    REQUIRE(ComputeVertexNormals(mesh) && mesh.Attributes().SetUvLayerCount(1));
    REQUIRE(mesh.Attributes().UvLayer(0)->CreatePerVertex() && ComputeTangents(mesh));
    REQUIRE(mesh.Attributes().EnableColors() && mesh.Attributes().SetGroupLayerCount(1));
    REQUIRE(mesh.Attributes().SetWeightLayerCount(1));
    REQUIRE(mesh.Attributes().AddSkinLayer("Simple") && mesh.Attributes().AddMorphLayer("Smile"));
    const MeshBoneWeight bone[] = {{1, 1}};
    (void)mesh.Attributes().SkinLayer(0)->Set(2, MeshBoneWeights::From(bone));
    (void)mesh.Attributes().MorphLayer(0)->Set(1, Vec3(0, 1, 0));
    const StringView names[1] = {"Rock"};
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 400 && !finished; ++attempt) {
        test::NFailAllocator allocator(system);
        MeshSource source(allocator);
        CHECK(source.AddVertex(Vec3(5, 5, 5)));
        allocator.FailOnAttempt(attempt);
        const auto written = WriteMeshSource(mesh, {names}, source);
        allocator.DisableFailure();
        finished = written.IsOk();
        failures += finished ? 0 : 1;
        CHECK(finished || written.Error() == ErrorCode::OutOfMemory);
        CHECK(IsValid(source) && source.Count(MeshElement::Vertex) == (finished ? 6u : 1u));
    }

    CHECK(finished && failures >= 20);
}

} // namespace mesh_source_write_tests_file
