#include "../Private/UsdMeshReader.h"

#include <Core/Memory/SystemAllocator.h>
#include <MeshSource/MeshSourceValidation.h>
#include <TestSupport/Test.h>

using namespace rocks;

TEST(UsdGeometry_ConvertsUnitsAxesAndTopology) {
    constexpr char input[] = R"fixture(#usda 1.0
(metersPerUnit = 1 upAxis = "Y")
def Mesh "Panel" {
    int[] faceVertexCounts = [4]
    int[] faceVertexIndices = [0,1,2,3]
    point3f[] points = [(0,0,0),(1,0,0),(1,1,0),(0,1,0)]
    uniform token subdivisionScheme = "none"
})fixture";
    AssetImportSource file{
        "source", {}, {reinterpret_cast<const uint8*>(input), sizeof(input) - 1}};
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    REQUIRE(mesh.source.AddPolygonGroup());
    REQUIRE(mesh_import::ReadUsd({&file, 1}, mesh));
    REQUIRE(ValidateMeshSource(mesh.source));
    CHECK(mesh.source.Positions()[1] == Vec3(0, 100, 0));
    CHECK(mesh.source.Count(MeshElement::Triangle) == 2);
}

// 원본 배열 순서와 다른 관절 번호, 두 본 사이 가중치와 부모 기준 바인드 위치를 함께 확인한다.
TEST(UsdGeometry_PreservesHierarchyBindAndWeights) {
    constexpr char input[] = R"fixture(#usda 1.0
(metersPerUnit = 1
 upAxis = "Y")
def SkelRoot "Rig" {
    def Skeleton "Bones" {
        uniform token[] joints = ["Root", "Root/Child"]
        uniform matrix4d[] bindTransforms = [
            ((1,0,0,0),(0,1,0,0),(0,0,1,0),(0,0,0,1)),
            ((1,0,0,0),(0,1,0,0),(0,0,1,0),(0,1,0,1))]
    }

    def Mesh "Triangle" (prepend apiSchemas = ["SkelBindingAPI"]) {
        rel skel:skeleton = </Rig/Bones>
        int[] primvars:skel:jointIndices = [0,1,0,1,0,1] (
            elementSize = 2
            interpolation = "vertex")
        float[] primvars:skel:jointWeights = [1,0,0.25,0.75,0,1] (
            elementSize = 2
            interpolation = "vertex")
int[] faceVertexCounts = [3]
        int[] faceVertexIndices = [0, 1, 2]
        point3f[] points = [(0,0,0), (1,0,0), (0,1,0)]
        uniform token subdivisionScheme = "none"
    }
}
)fixture";
    const AssetImportSource file{
        "source", {}, {reinterpret_cast<const uint8*>(input), sizeof(input) - 1}};
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    mesh.skinned = true;
    REQUIRE(mesh.source.AddPolygonGroup());
    REQUIRE(mesh_import::ReadUsd({&file, 1}, mesh));

    REQUIRE(mesh.bones.Size() == 2);
    CHECK(mesh.bones[0].name == "Root");
    CHECK(mesh.bones[1].name == "Child");
    CHECK(mesh.bones[1].parentIndex == 0);
    CHECK(mesh.bones[1].referencePose.ToMatrix().GetTranslation() == Vec3d(0, 0, 100));

    const auto key = mesh.source.FindAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights);
    REQUIRE(key != MeshNoAttribute);
    auto weights = mesh.source.Influences(key, 1);
    REQUIRE(weights.Size() == 2);
    CHECK(weights[0].boneIndex == 0);
    CHECK(weights[0].weight == 16384);
    CHECK(weights[1].boneIndex == 1);
    CHECK(weights[1].weight == 49151);
}
