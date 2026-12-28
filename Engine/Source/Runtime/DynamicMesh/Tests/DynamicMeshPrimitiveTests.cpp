#include "DynamicMeshFailures.h"
#include "DynamicMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <DynamicMesh/MeshAttributes.h>
#include <DynamicMesh/MeshPrimitives.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 기본 도형 시험이다(Docs/Design/DynamicMesh 6.6절).
using namespace rocks;
using namespace rocks::dynamic_mesh_test;
namespace dynamic_mesh_primitive_tests_file {

constexpr float Tolerance = 1.0e-6f;

TEST(DynamicMeshPrimitive_CubeFacesPointOutward) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    REQUIRE(BuildCubeMesh(mesh, 200.0));
    CHECK(mesh.VertexCount() == 8 && mesh.TriangleCount() == 12 && mesh.EdgeCount() == 18);
    CHECK(IsSound(mesh) && mesh.IsClosed());
    CHECK(mesh.Bounds().min == Vec3d(-100.0, -100.0, -100.0));
    CHECK(mesh.Bounds().max == Vec3d(100.0, 100.0, 100.0));

    const MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.UvLayerCount() == 1 && attributes.GroupLayerCount() == 1 &&
            attributes.Normals() != nullptr && attributes.MaterialIds() != nullptr);
    CHECK(attributes.Tangents() == nullptr && attributes.Colors() == nullptr);
    uint32 groupSizes[7]{};
    for (const uint32 triangle : mesh.Triangles()) {
        const Vec3 face(mesh.TriangleNormal(triangle));
        Vec3d center;
        Vec2 uvMin(1.0f, 1.0f);
        Vec2 uvMax(0.0f, 0.0f);
        for (uint32 corner = 0; corner < 3; ++corner) {
            const uint32 vertex = mesh.TriangleVertices(triangle).ids[corner];
            center = center + mesh.Position(vertex) * (1.0 / 3.0);
            const MeshNormalOverlay& normals = *attributes.Normals();
            CHECK(normals.GetValue(normals.TriangleElements(triangle).ids[corner])
                      .Equals(face, Tolerance));
            const MeshUvOverlay& uvs = *attributes.UvLayer(0);
            const Vec2 uv = uvs.GetValue(uvs.TriangleElements(triangle).ids[corner]);
            uvMin = Vec2(math::Min(uvMin.x, uv.x), math::Min(uvMin.y, uv.y));
            uvMax = Vec2(math::Max(uvMax.x, uv.x), math::Max(uvMax.y, uv.y));
        }

        // 겉면이 바깥을 보고, 삼각형마다 UV가 면을 반씩 덮는다.
        CHECK(Dot(Vec3d(face), center) > 99.0);
        CHECK(uvMin == Vec2(0.0f, 0.0f) && uvMax == Vec2(1.0f, 1.0f));
        CHECK(attributes.MaterialIds()->Get(triangle) == 0);
        const uint32 group = attributes.GroupLayer(0)->Get(triangle);
        REQUIRE(group >= 1 && group <= 6);
        ++groupSizes[group];
    }

    for (uint32 group = 1; group <= 6; ++group) {
        CHECK(groupSizes[group] == 2);
    }
}

TEST(DynamicMeshPrimitive_CubeReplacesTheMesh) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    REQUIRE(mesh.Attributes().EnableColors());
    const uint64 version = mesh.TopologyVersion();
    REQUIRE(BuildCubeMesh(mesh));
    CHECK(mesh.TopologyVersion() > version && mesh.TriangleCount() == 12);
    CHECK(mesh.Attributes().Colors() == nullptr);
    CHECK(mesh.Bounds().max == Vec3d(50.0, 50.0, 50.0));

    for (const double size : {0.0, -1.0, platform::PlatformMath::Infinity<double>(),
                              platform::PlatformMath::QuietNaN<double>()}) {
        CHECK(BuildCubeMesh(mesh, size).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(mesh.TriangleCount() == 12);
}

TEST(DynamicMeshPrimitive_CubeFailureKeepsTheMesh) {
    CheckFailures(
        5, [](DynamicMesh& mesh) noexcept { BuildGrid(mesh, 2, 2); },
        [](DynamicMesh& mesh) noexcept {
            const auto built = BuildCubeMesh(mesh);
            return built ? ErrorCode::None : built.Error();
        });
}

TEST(DynamicMeshPrimitive_StandardLayersKeepWhatIsThere) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 1, 1);
    REQUIRE(mesh.Attributes().SetUvLayerCount(3) && mesh.Attributes().EnableColors());
    REQUIRE(EnableStandardLayers(mesh));
    const MeshAttributes& attributes = mesh.Attributes();
    CHECK(attributes.UvLayerCount() == 3 && attributes.GroupLayerCount() == 1);
    CHECK(attributes.Normals() != nullptr && attributes.MaterialIds() != nullptr);
    CHECK(attributes.Colors() != nullptr);
    const uint64 version = mesh.AttributeVersion();
    REQUIRE(EnableStandardLayers(mesh));
    CHECK(mesh.AttributeVersion() == version);
}

} // namespace dynamic_mesh_primitive_tests_file
