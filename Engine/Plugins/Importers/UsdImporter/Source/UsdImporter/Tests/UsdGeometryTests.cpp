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
    REQUIRE(mesh_import::ReadUsd({&file, 1}, mesh));
    REQUIRE(ValidateMeshSource(mesh.source));
    CHECK(mesh.source.Positions()[1] == Vec3(100, 0, 0));
    CHECK(mesh.source.Positions()[3] == Vec3(0, 0, 100));
    CHECK(mesh.source.Count(MeshElement::Triangle) == 2);
}

// Z 위 원본은 UE USDTypesConversion과 같이 Y만 뒤집는다. 법선도 같은 기저를 쓴다.
TEST(UsdGeometry_ZUpMirrorsOnlyY) {
    constexpr char input[] = R"fixture(#usda 1.0
(metersPerUnit = 0.01 upAxis = "Z")
def Mesh "Panel" {
    int[] faceVertexCounts = [3]
    int[] faceVertexIndices = [0,1,2]
    point3f[] points = [(1,2,3),(2,2,3),(1,2,4)]
    normal3f[] normals = [(0,-1,0),(0,-1,0),(0,-1,0)] (interpolation = "vertex")
    uniform token subdivisionScheme = "none"
})fixture";
    const AssetImportSource file{
        "source", {}, {reinterpret_cast<const uint8*>(input), sizeof(input) - 1}};
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    REQUIRE(mesh_import::ReadUsd({&file, 1}, mesh));
    CHECK(mesh.source.Positions()[0] == Vec3(1, -2, 3));
    const uint32 normal = mesh.source.FindAttribute(MeshElement::Corner, MeshAttributeName::Normal);
    REQUIRE(normal != MeshNoAttribute);
    CHECK(mesh.source.GetVec3(normal, 0, 0) == Vec3(0, 1, 0));

    // 왼손 좌표의 반시계 앞면이 법선과 같은 쪽을 본다.
    const auto corners = mesh.source.TriangleCorners()[0].corners;
    const auto vertices = mesh.source.CornerVertices();
    const auto positions = mesh.source.Positions();
    const Vec3 a = positions[vertices[corners[0]]];
    const Vec3 b = positions[vertices[corners[1]]];
    const Vec3 c = positions[vertices[corners[2]]];
    CHECK(Dot(Cross(c - a, b - a), mesh.source.GetVec3(normal, 0, corners[0])) > 0);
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

TEST(UsdGeometry_FaceVaryingIndicesPreserveTheUvSeamAndMaterialGroups) {
    constexpr char input[] = R"fixture(#usda 1.0
def Mesh "Panel" {
    point3f[] points = [(0,0,0),(1,0,0),(1,1,0),(0,1,0)]
    int[] faceVertexCounts = [3,3]
    int[] faceVertexIndices = [0,1,2,0,2,3]
    texCoord2f[] primvars:st = [(0,0),(1,0),(1,1),(0,1),(.25,.75)] (interpolation = "faceVarying")
    int[] primvars:st:indices = [0,1,2,4,2,3]
    def GeomSubset "Second" {
        uniform token familyName = "materialBind"
        int[] indices = [1]
        rel material:binding = </Paint>
    }
}
def Material "Paint" {}
)fixture";
    AssetImportSource file{
        "source", {}, {reinterpret_cast<const uint8*>(input), sizeof(input) - 1}};
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    REQUIRE(mesh_import::ReadUsd({&file, 1}, mesh));
    REQUIRE(ValidateMeshSource(mesh.source));

    auto uv = mesh.source.FindAttribute(MeshElement::Corner, MeshAttributeName::TexCoord);
    REQUIRE(uv != MeshNoAttribute);
    REQUIRE(mesh.source.CornerVertices().Size() == 6);
    CHECK(mesh.source.CornerVertices()[0] == mesh.source.CornerVertices()[3]);
    CHECK(mesh.source.GetVec2(uv, 0, 0) == Vec2(0, 1));
    CHECK(mesh.source.GetVec2(uv, 0, 3) == Vec2(.25f, .25f));
    REQUIRE(mesh.source.PolygonGroups().Size() == 2);
    CHECK(mesh.source.PolygonGroups()[0] != mesh.source.PolygonGroups()[1]);
}
