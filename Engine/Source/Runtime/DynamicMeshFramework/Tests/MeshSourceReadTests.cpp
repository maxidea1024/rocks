// MeshSource를 DynamicMesh로 읽는 시험이다(Docs/Design/DynamicMesh 5.6.2절).
#include "MeshConversionTestSupport.h"

#include <Platform/PlatformMath.h>
#include <DynamicMeshFramework/MeshSourceConversion.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;

namespace mesh_source_read_tests_file {

using namespace rocks::mesh_conversion_test;

uint32 AddCornerValues(MeshSource& source, StringView name, MeshValueType type,
                       uint8 channels = 1) noexcept {
    return source.AddAttribute(MeshElement::Corner, name, type, channels).Value();
}

TEST(ReadMeshSource_KeepsNumbersAndMaterials) {
    SystemAllocator allocator;
    MeshSource source(allocator);
    BuildSource(source, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {9, 9, 9}},
                {{{0, 2, 1}}, {{1, 1, 3}}, {{1, 2, 3}}}, 2);
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.Attributes().EnableNormals());
    MeshReadReport report;
    REQUIRE(ReadMeshSource(source, {}, mesh, report));
    CHECK(IsSound(mesh) && mesh.VertexCount() == 5 && mesh.TriangleCount() == 2);
    // 정점을 두 번 쓴 삼각형 1을 뺐고, 그 번호는 비었다.
    CHECK(report.removedTriangles == 1 && !mesh.IsTriangle(1));
    CHECK(report.splitTriangles == 0 && report.duplicatedVertices == 0 && report.fixedValues == 0);
    CHECK(report.polygonLayer == InvalidMeshId);
    CHECK((mesh.TriangleVertices(2) == MeshIndexTriple{{1, 2, 3}}));
    CHECK(mesh.Position(4) == Vec3d(9, 9, 9));
    const MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.MaterialIds() != nullptr);
    CHECK(attributes.MaterialIds()->Get(0) == 0 && attributes.MaterialIds()->Get(2) == 0);
    // 원본에 없는 층은 남지 않는다.
    CHECK(attributes.Normals() == nullptr && attributes.Tangents() == nullptr);
    CHECK(attributes.Colors() == nullptr && attributes.UvLayerCount() == 0);
    CHECK(attributes.GroupLayerCount() == 0 && attributes.WeightLayerCount() == 0);

    REQUIRE(ReadMeshSource(source, {.attributes = false, .polygonLayer = true}, mesh, report));
    CHECK(mesh.Attributes().MaterialIds() == nullptr && report.polygonLayer == 0);
    CHECK(mesh.Attributes().GroupLayer(0)->Get(2) == 2);
}

TEST(ReadMeshSource_WeldsEqualValues) {
    SystemAllocator allocator;
    MeshSource source(allocator);
    BuildSource(source, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}}, {{{0, 2, 1}}, {{1, 2, 3}}});
    const uint32 uv = AddCornerValues(source, MeshAttributeName::TexCoord, MeshValueType::Vec2, 2);
    const uint32 normal = AddCornerValues(source, MeshAttributeName::Normal, MeshValueType::Vec3);
    const uint32 tangent = AddCornerValues(source, MeshAttributeName::Tangent, MeshValueType::Vec3);
    const uint32 sign =
        AddCornerValues(source, MeshAttributeName::BinormalSign, MeshValueType::Float);
    const uint32 color = AddCornerValues(source, MeshAttributeName::Color, MeshValueType::Vec4);
    // 코너 0–2는 정점 0, 2, 1이고 3–5는 정점 1, 2, 3이다.
    for (uint32 corner = 0; corner < 6; ++corner) {
        const Vec3 at = source.Positions()[source.CornerVertices()[corner]];
        source.SetVec2(uv, 0, corner, Vec2(at.x, at.y));
        source.SetVec2(uv, 1, corner, Vec2(corner < 3 ? 0.0f : 5.0f, at.y));
        source.SetVec3(normal, 0, corner, Vec3(0, 0, 1));
        source.SetVec3(tangent, 0, corner, Vec3(1, 0, 0));
        // 정점 1의 두 코너만 부호가 다르다.
        source.SetFloat(sign, 0, corner, corner == 3 ? -1.0f : 1.0f);
        source.SetVec4(color, 0, corner, Vec4(at.x, 0, 0, 0.5f));
    }

    // -0과 0은 같은 값이다.
    source.SetVec2(uv, 0, 1, Vec2(-0.0f, 1.0f));
    DynamicMesh mesh(allocator);
    MeshReadReport report;
    REQUIRE(ReadMeshSource(source, {}, mesh, report));
    CHECK(IsSound(mesh) && report.fixedValues == 0);
    const MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.UvLayerCount() == 2 && attributes.Normals() != nullptr);
    REQUIRE(attributes.Tangents() != nullptr && attributes.Colors() != nullptr);
    CHECK(attributes.UvLayer(0)->ElementCount() == 4);
    CHECK(attributes.UvLayer(1)->ElementCount() == 6);
    CHECK(attributes.Normals()->ElementCount() == 4);
    CHECK(attributes.Tangents()->ElementCount() == 5);
    CHECK(attributes.Colors()->ElementCount() == 4);
    for (const uint32 triangle : mesh.Triangles()) {
        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 from = triangle * 3 + corner;
            const auto element = [&](const MeshOverlayBase& layer) noexcept {
                return layer.TriangleElements(triangle)[corner];
            };
            const MeshUvOverlay& first = *attributes.UvLayer(0);
            const MeshUvOverlay& second = *attributes.UvLayer(1);
            CHECK(first.GetValue(element(first)) == source.GetVec2(uv, 0, from));
            CHECK(second.GetValue(element(second)) == source.GetVec2(uv, 1, from));
            const Vec4 basis = attributes.Tangents()->GetValue(element(*attributes.Tangents()));
            CHECK(basis == Vec4(1, 0, 0, source.GetFloat(sign, 0, from)));
            CHECK(attributes.Colors()->GetValue(element(*attributes.Colors())) ==
                  source.GetVec4(color, 0, from));
        }
    }
}

TEST(ReadMeshSource_SplitsNonmanifoldEdges) {
    SystemAllocator allocator;
    MeshSource source(allocator);
    // 모서리 0-1에 네 장이 붙는다. 셋째와 넷째는 정점을 복제한다.
    BuildSource(source, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, -1, 0}, {0, 0, -1}},
                {{{0, 1, 2}}, {{1, 0, 3}}, {{0, 1, 4}}, {{4, 0, 1}}, {{4, 1, 5}}});
    const auto weights = source.AddAttribute(
        MeshElement::Vertex, DynamicMeshAttributeName::WeightLayers, MeshValueType::Float, 1);
    REQUIRE(weights);
    for (uint32 vertex = 0; vertex < 6; ++vertex) {
        source.SetFloat(weights.Value(), 0, vertex, static_cast<float>(vertex) + 0.5f);
    }

    DynamicMesh mesh(allocator);
    MeshReadReport report;
    REQUIRE(ReadMeshSource(source, {}, mesh, report));
    CHECK(IsSound(mesh) && mesh.TriangleCount() == 5);
    CHECK(report.splitTriangles == 2 && report.duplicatedVertices == 4);
    CHECK(mesh.VertexCount() == 10 && report.removedTriangles == 0);
    CHECK((mesh.TriangleVertices(2) == MeshIndexTriple{{6, 7, 4}}));
    CHECK((mesh.TriangleVertices(3) == MeshIndexTriple{{4, 8, 9}}));
    // 마지막 삼각형은 원본의 정점 1과 4에 붙는다. 4-1에는 아직 삼각형이 없다.
    CHECK((mesh.TriangleVertices(4) == MeshIndexTriple{{4, 1, 5}}));
    const MeshVertexLayer& layer = *mesh.Attributes().WeightLayer(0);
    const uint32 originals[4] = {0, 1, 0, 1};
    for (uint32 copy = 0; copy < 4; ++copy) {
        CHECK(mesh.Position(6 + copy) == mesh.Position(originals[copy]));
        CHECK(layer.Get(6 + copy) == static_cast<float>(originals[copy]) + 0.5f);
    }
}

TEST(ReadMeshSource_FixesNonFiniteValues) {
    SystemAllocator allocator;
    MeshSource source(allocator);
    BuildSource(source, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}, {{{0, 1, 2}}});
    const float bad = platform::PlatformMath::QuietNaN<float>();
    const uint32 uv = AddCornerValues(source, MeshAttributeName::TexCoord, MeshValueType::Vec2);
    const uint32 normal = AddCornerValues(source, MeshAttributeName::Normal, MeshValueType::Vec3);
    const uint32 color = AddCornerValues(source, MeshAttributeName::Color, MeshValueType::Vec4);
    source.SetVec2(uv, 0, 0, Vec2(3, bad));
    source.SetVec3(normal, 0, 1, Vec3(bad, bad, 1));
    source.SetVec4(color, 0, 2, Vec4(0, 0, bad, 1));
    // 부호가 없으면 접선도 옮기지 않는다.
    (void)AddCornerValues(source, MeshAttributeName::Tangent, MeshValueType::Vec3);
    const auto weights = source.AddAttribute(
        MeshElement::Vertex, DynamicMeshAttributeName::WeightLayers, MeshValueType::Float, 1);
    source.SetFloat(weights.Value(), 0, 2, platform::PlatformMath::Infinity<float>());
    // 이름만 같은 다른 형태의 속성은 묶음 층이 아니다.
    REQUIRE(source.AddAttribute(MeshElement::Triangle, DynamicMeshAttributeName::GroupLayers,
                                MeshValueType::Float, 1));
    DynamicMesh mesh(allocator);
    MeshReadReport report;
    REQUIRE(ReadMeshSource(source, {}, mesh, report));
    const MeshAttributes& attributes = mesh.Attributes();
    CHECK(IsSound(mesh) && report.fixedValues == 4 && attributes.Tangents() == nullptr);
    CHECK(attributes.UvLayer(0)->GetValue(attributes.UvLayer(0)->ElementAt(0, 0)) == Vec2());
    CHECK(attributes.Normals()->GetValue(attributes.Normals()->ElementAt(0, 1)) == Vec3());
    CHECK(attributes.Colors()->GetValue(attributes.Colors()->ElementAt(0, 2)) == Vec4(1, 1, 1, 1));
    CHECK(attributes.WeightLayer(0)->Get(2) == 0.0f && attributes.GroupLayerCount() == 0);
}

TEST(ReadMeshSource_RefusesBrokenSources) {
    SystemAllocator allocator;
    MeshSource source(allocator);
    BuildSource(source, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}}, {{{0, 1, 2}}});
    source.Positions()[1].x = platform::PlatformMath::Infinity<float>();
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    MeshReadReport report;
    report.splitTriangles = 77;
    MeshDiagnostic failure;
    const uint64 version = mesh.TopologyVersion();
    CHECK(ReadMeshSource(source, {}, mesh, report, &failure).Error() == ErrorCode::InvalidArgument);
    CHECK(failure.issue == MeshIssue::NonFinitePosition && failure.index == 1);
    CHECK(mesh.TopologyVersion() == version && mesh.TriangleCount() == 2);
    CHECK(report.splitTriangles == 77);

    const MeshSource empty(allocator);
    REQUIRE(ReadMeshSource(empty, {}, mesh, report));
    CHECK(IsSound(mesh) && mesh.VertexCount() == 0 && report.splitTriangles == 0);
}

TEST(ReadMeshSource_OutOfMemoryChangesNothing) {
    SystemAllocator system;
    MeshSource source(system);
    BuildSource(source, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, -1, 0}},
                {{{0, 1, 2}}, {{1, 0, 3}}, {{0, 1, 4}}}, 2);
    (void)AddCornerValues(source, MeshAttributeName::TexCoord, MeshValueType::Vec2, 2);
    (void)AddCornerValues(source, MeshAttributeName::Normal, MeshValueType::Vec3);
    REQUIRE(source.AddAttribute(MeshElement::Vertex, DynamicMeshAttributeName::WeightLayers,
                                MeshValueType::Float, 1));
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 200 && !finished; ++attempt) {
        test::NFailAllocator allocator(system);
        DynamicMesh mesh(allocator);
        BuildGrid(mesh, 1, 1);
        MeshReadReport report;
        report.fixedValues = 9;
        allocator.FailOnAttempt(attempt);
        const auto read = ReadMeshSource(source, {.polygonLayer = true}, mesh, report);
        allocator.DisableFailure();
        finished = read.IsOk();
        failures += finished ? 0 : 1;
        CHECK(IsSound(mesh) && mesh.TriangleCount() == (finished ? 3u : 2u));
        CHECK(report.fixedValues == (finished ? 0u : 9u));
        CHECK(finished || read.Error() == ErrorCode::OutOfMemory);
        CHECK((mesh.Attributes().Normals() != nullptr) == finished);
    }

    CHECK(finished && failures >= 15);
}

} // namespace mesh_source_read_tests_file
