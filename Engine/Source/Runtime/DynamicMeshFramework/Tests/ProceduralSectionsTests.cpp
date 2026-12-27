// DynamicMesh를 절차 메시의 구간으로 바꾸는 시험이다(Docs/Design/DynamicMesh 5.6.2절).
#include "MeshConversionTestSupport.h"

#include <Base/InitializerList.h>
#include <DynamicMesh/MeshNormals.h>
#include <DynamicMesh/MeshTangents.h>
#include <DynamicMeshFramework/ProceduralSections.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;

namespace procedural_sections_tests_file {

using namespace rocks::mesh_conversion_test;

TEST(BuildProceduralSections_SplitsByMaterial) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 1);
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(ComputeVertexNormals(mesh) && attributes.SetUvLayerCount(5));
    for (uint32 layer = 0; layer < 5; ++layer) {
        MeshUvOverlay& uv = *attributes.UvLayer(layer);
        REQUIRE(uv.CreatePerVertex());
        for (const uint32 element : uv.Elements()) {
            const Vec3d& at = mesh.Position(uv.ElementVertex(element));
            (void)uv.SetValue(element, Vec2(static_cast<float>(at.x) + static_cast<float>(layer),
                                            static_cast<float>(at.y)));
        }
    }

    // 다섯째 UV 층은 옮기지 않으므로 그 이음매로 정점이 늘지 않는다.
    REQUIRE(attributes.UvLayer(4)->UnsetTriangle(0) == MeshEditStatus::Ok);
    REQUIRE(ComputeTangents(mesh) && attributes.EnableColors() && attributes.EnableMaterialIds());
    REQUIRE(attributes.Colors()->CreatePerVertex());
    for (const uint32 element : attributes.Colors()->Elements()) {
        (void)attributes.Colors()->SetValue(element, Vec4(0.5f, 0, 1, 1));
    }

    for (const uint32 triangle : mesh.Triangles()) {
        const uint32 material = mesh.TriangleCentroid(triangle).x > 1.0 ? 2 : 0;
        (void)attributes.MaterialIds()->Set(triangle, material);
    }

    Array<ProceduralMeshSection> sections(allocator);
    REQUIRE(sections.TryEmplaceBack(allocator));
    REQUIRE(BuildProceduralSections(mesh, sections));
    REQUIRE(sections.Size() == 3 && sections[1].vertices.IsEmpty() &&
            sections[1].indices.IsEmpty());
    for (const uint32 index : {0u, 2u}) {
        const ProceduralMeshSection& section = sections[index];
        REQUIRE(section.vertices.Size() == 4 && section.indices.Size() == 6);
        CHECK(section.visible && !section.collisionEnabled);
        for (const ProceduralMeshVertex& vertex : section.vertices) {
            CHECK((vertex.position.x >= 1.0f) == (index == 2) || vertex.position.x == 1.0f);
            CHECK(vertex.normal == Vec3(0, 0, 1));
            CHECK(vertex.tangent.direction == Vec3(1, 0, 0) && !vertex.tangent.flipBitangent);
            CHECK(vertex.uv0 == Vec2(vertex.position.x, vertex.position.y));
            CHECK(vertex.uv3 == Vec2(vertex.position.x + 3.0f, vertex.position.y));
            // 선형 0.5는 sRGB로 188이다.
            CHECK((vertex.color == Color(188, 0, 255, 255)));
        }

        // 앞면이 그대로 +Z다.
        for (usize first = 0; first < section.indices.Size(); first += 3) {
            const Vec3 a = section.vertices[section.indices[first]].position;
            const Vec3 b = section.vertices[section.indices[first + 1]].position;
            const Vec3 c = section.vertices[section.indices[first + 2]].position;
            CHECK(Cross(c - a, b - a).z > 0.5f);
        }
    }
}

TEST(BuildProceduralSections_UsesFaceNormalsWithoutNormals) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.SetPosition(3, Vec3d(1, 1, 1)) == MeshEditStatus::Ok);
    Array<ProceduralMeshSection> sections(allocator);
    REQUIRE(BuildProceduralSections(mesh, sections));
    REQUIRE(sections.Size() == 1 && sections[0].vertices.Size() == 6);
    for (uint32 triangle = 0; triangle < 2; ++triangle) {
        const Vec3 face(mesh.TriangleNormal(triangle));
        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 index = sections[0].indices[triangle * 3 + corner];
            const ProceduralMeshVertex& vertex = sections[0].vertices[index];
            CHECK(vertex.position == Vec3(mesh.Position(mesh.TriangleVertices(triangle)[corner])));
            CHECK(vertex.normal.Equals(face, 1.0e-6f));
            CHECK(math::Abs(Dot(vertex.tangent.direction, face)) < 1.0e-6f);
            CHECK(math::Abs(vertex.tangent.direction.Length() - 1.0f) < 1.0e-6f);
            CHECK((vertex.color == Color(255, 255, 255, 255) && vertex.uv0 == Vec2()));
        }
    }

    // 한 삼각형만 법선이 있으면 나머지만 면의 법선을 쓴다.
    REQUIRE(ComputeVertexNormals(mesh));
    REQUIRE(mesh.Attributes().Normals()->UnsetTriangle(1) == MeshEditStatus::Ok);
    REQUIRE(BuildProceduralSections(mesh, sections) && sections[0].vertices.Size() == 6);
    CHECK(sections[0].vertices[sections[0].indices[3]].normal.Equals(Vec3(mesh.TriangleNormal(1)),
                                                                     1.0e-6f));
}

// 길이가 0인 법선은 없는 법선과 같다. 정점 하나로 붙어 있어도 삼각형마다 자기 면의 법선을 쓴다.
TEST(BuildProceduralSections_ZeroNormalsAreMissing) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.SetPosition(3, Vec3d(1, 1, 1)) == MeshEditStatus::Ok);
    REQUIRE(mesh.Attributes().EnableNormals() && mesh.Attributes().Normals()->CreatePerVertex());
    Array<ProceduralMeshSection> sections(allocator);
    REQUIRE(BuildProceduralSections(mesh, sections) && sections[0].vertices.Size() == 6);
    for (usize index = 0; index < 6; ++index) {
        const Vec3 face(mesh.TriangleNormal(static_cast<uint32>(index / 3)));
        CHECK(sections[0].vertices[sections[0].indices[index]].normal.Equals(face, 1.0e-6f));
    }
}

TEST(BuildProceduralSections_KeepsTangentSeams) {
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
    Array<ProceduralMeshSection> sections(allocator);
    REQUIRE(BuildProceduralSections(mesh, sections) && sections[0].vertices.Size() == 8);
    for (usize index = 0; index < sections[0].indices.Size(); ++index) {
        const ProceduralMeshVertex& vertex = sections[0].vertices[sections[0].indices[index]];
        const bool mirrored = index < 6;
        CHECK(vertex.tangent.flipBitangent == mirrored);
        CHECK(vertex.tangent.direction == Vec3(mirrored ? -1.0f : 1.0f, 0, 0));
    }
}

TEST(BuildProceduralSections_FailuresChangeNothing) {
    SystemAllocator system;
    DynamicMesh mesh(system);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.Attributes().EnableMaterialIds());
    REQUIRE(mesh.Attributes().MaterialIds()->Set(1, 65535) == MeshEditStatus::Ok);
    Array<ProceduralMeshSection> kept(system);
    REQUIRE(kept.TryEmplaceBack(system));
    CHECK(BuildProceduralSections(mesh, kept).Error() == ErrorCode::CapacityExceeded);
    REQUIRE(mesh.Attributes().MaterialIds()->Set(1, 1) == MeshEditStatus::Ok);
    REQUIRE(mesh.SetPosition(3, Vec3d(0, -1.0e300, 0)) == MeshEditStatus::Ok);
    CHECK(BuildProceduralSections(mesh, kept).Error() == ErrorCode::Overflow && kept.Size() == 1);
    REQUIRE(mesh.SetPosition(3, Vec3d(1, 1, 0)) == MeshEditStatus::Ok);
    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 64 && !finished; ++attempt) {
        test::NFailAllocator allocator(system);
        Array<ProceduralMeshSection> sections(allocator);
        REQUIRE(sections.TryEmplaceBack(allocator));
        allocator.FailOnAttempt(attempt);
        const auto built = BuildProceduralSections(mesh, sections);
        allocator.DisableFailure();
        finished = built.IsOk();
        failures += finished ? 0 : 1;
        CHECK(sections.Size() == (finished ? 2u : 1u));
        CHECK(finished || built.Error() == ErrorCode::OutOfMemory);
    }

    CHECK(finished && failures >= 6);
    const DynamicMesh empty(system);
    CHECK(BuildProceduralSections(empty, kept) && kept.IsEmpty());
}

} // namespace procedural_sections_tests_file
