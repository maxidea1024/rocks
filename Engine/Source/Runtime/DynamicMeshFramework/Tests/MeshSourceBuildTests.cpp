// WriteMeshSource가 만든 원본을 정적 메시로 빌드하는 시험이다(Docs/Design/DynamicMesh 5.6.2절).
#include "MeshConversionTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <DynamicMesh/MeshNormals.h>
#include <DynamicMeshFramework/MeshSourceConversion.h>
#include <MeshTools/StaticMeshBuilder.h>

using namespace rocks;

namespace mesh_source_build_tests_file {

using namespace rocks::mesh_conversion_test;

// 빌드가 접선을 코너마다 쓰므로, 코너를 나눠 쓴 원본이면 거울 UV의 한쪽이 반대쪽 접선을 받는다.
TEST(WriteMeshSource_BuildsMirroredTangents) {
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

    MeshSource source(allocator);
    REQUIRE(WriteMeshSource(mesh, {}, source));
    StaticMeshBuildInput input;
    input.source = &source;
    StaticMeshBuildResult built(allocator);
    REQUIRE(BuildStaticMeshLod(input, built));
    REQUIRE(built.indices.Size() == 12);
    for (usize first = 0; first < built.indices.Size(); first += 3) {
        float middle = 0.0f;
        for (usize corner = 0; corner < 3; ++corner) {
            middle += built.positions[built.indices[first + corner]].x / 3.0f;
        }

        for (usize corner = 0; corner < 3; ++corner) {
            const Vec3 tangent = built.tangents[built.indices[first + corner]];
            CHECK(tangent.Equals(Vec3(middle < 1.0f ? -1.0f : 1.0f, 0, 0), 1.0e-4f));
        }
    }
}

// 법선이 0인 원본의 딱딱한 모서리는 고쳐 쓴 뒤 빌드해도 각져 있다.
TEST(WriteMeshSource_BuildsHardEdges) {
    for (const bool hardFold : {false, true}) {
        SystemAllocator allocator;
        MeshSource source(allocator);
        BuildSource(source, {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {1, 1, 0}, {1, 0, 1}, {1, 1, 1}},
                    {{{0, 2, 1}}, {{1, 2, 3}}, {{1, 3, 4}}, {{4, 3, 5}}});
        REQUIRE(source.AddAttribute(MeshElement::Corner, MeshAttributeName::Normal,
                                    MeshValueType::Vec3, 1));
        const auto hard = source.AddAttribute(MeshElement::Edge, MeshAttributeName::IsHard,
                                              MeshValueType::Bool, 1);
        REQUIRE(hard);
        for (uint32 edge = 0; edge < source.Count(MeshElement::Edge); ++edge) {
            const MeshEdgeVertices ends = source.Edges()[edge];
            source.BoolValues(hard.Value(), 0)[edge] =
                hardFold && ends.first == 1 && ends.second == 3 ? 1 : 0;
        }

        DynamicMesh mesh(allocator);
        MeshReadReport report;
        REQUIRE(ReadMeshSource(source, {}, mesh, report) && WriteMeshSource(mesh, {}, source));
        StaticMeshBuildInput input;
        input.source = &source;
        StaticMeshBuildResult built(allocator);
        REQUIRE(BuildStaticMeshLod(input, built));
        REQUIRE(built.indices.Size() == 12);
        uint32 slanted = 0;
        for (const Vec3& normal : built.normals) {
            slanted += normal.z > 0.1f && normal.z < 0.9f ? 1 : 0;
        }

        CHECK((slanted == 0) == hardFold);
    }
}

} // namespace mesh_source_build_tests_file
