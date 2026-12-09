#include "../Private/GltfMeshReader.h"

#include <Core/Memory/SystemAllocator.h>
#include <MeshSource/MeshSourceValidation.h>
#include <TestSupport/Test.h>

using namespace rocks;

TEST(GltfGeometry_ConvertsUnitsAxesAndTopology) {
    constexpr char input[] =
        R"fixture({
    "asset": {"version": "2.0"},
    "buffers": [{"uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAA", "byteLength": 36}],
    "bufferViews": [{"buffer": 0, "byteLength": 36}],
    "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}]
})fixture";
    AssetImportSource file{
        "source", {}, {reinterpret_cast<const uint8*>(input), sizeof(input) - 1}};
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    REQUIRE(mesh_import::ReadGltf({&file, 1}, mesh));
    REQUIRE(ValidateMeshSource(mesh.source));
    CHECK(mesh.source.Positions()[1] == Vec3(0, 100, 0));
    CHECK(mesh.source.Count(MeshElement::Triangle) == 1);
}

// 원본 배열 순서와 다른 관절 번호, 두 본 사이 가중치와 부모 기준 바인드 위치를 함께 확인한다.
TEST(GltfGeometry_PreservesHierarchyBindAndWeights) {
    constexpr char input[] =
        R"fixture({
    "asset": {"version": "2.0"},
    "bufferViews": [
        {"buffer": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 12},
        {"buffer": 0, "byteOffset": 48, "byteLength": 48},
        {"buffer": 0, "byteOffset": 96, "byteLength": 128}
    ],
    "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
        {"bufferView": 1, "componentType": 5121, "count": 3, "type": "VEC4"},
        {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC4"},
        {"bufferView": 3, "componentType": 5126, "count": 2, "type": "MAT4"}
    ],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "JOINTS_0": 1, "WEIGHTS_0": 2}}]}],
    "nodes": [
        {"mesh": 0, "skin": 0},
        {"name": "Root", "children": [2]},
        {"name": "Child", "translation": [0, 1, 0]}
    ],
    "scenes": [{"nodes": [0, 1]}],
    "scene": 0,
    "skins": [{"joints": [2, 1], "inverseBindMatrices": 3}],
    "buffers": [{"byteLength": 224, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAQAAAAEAAAABAAAAAACAPwAAAAAAAAAAAAAAAAAAgD4AAEA/AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAABEQgAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgL8AAAAAAACAPwAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8="}]
})fixture";
    const AssetImportSource file{
        "source", {}, {reinterpret_cast<const uint8*>(input), sizeof(input) - 1}};
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    mesh.skinned = true;
    REQUIRE(mesh_import::ReadGltf({&file, 1}, mesh));

    REQUIRE(mesh.bones.Size() == 2);
    CHECK(mesh.bones[0].name == "Root");
    CHECK(mesh.bones[1].name == "Child");
    CHECK(mesh.bones[1].parentIndex == 0);
    // 원본 X축 배율 49의 역수는 엔진 Y축에 남고, 동차 좌표는 정확히 1이어야 한다.
    CHECK(math::Abs(mesh.bones[1].referencePose.ToMatrix().At(1, 1) - 1.0 / 49.0) < 1.0e-6);
    const Vec3d translation = mesh.bones[1].referencePose.ToMatrix().GetTranslation();
    CHECK(translation.x == 0.0);
    CHECK(translation.y == 0.0);
    CHECK(math::Abs(translation.z - 100.0) < 1.0e-8);

    const auto key = mesh.source.FindAttribute(MeshElement::Vertex, MeshAttributeName::SkinWeights);
    REQUIRE(key != MeshNoAttribute);
    auto weights = mesh.source.Influences(key, 1);
    REQUIRE(weights.Size() == 2);
    CHECK(weights[0].boneIndex == 0);
    CHECK(weights[0].weight == 16384);
    CHECK(weights[1].boneIndex == 1);
    CHECK(weights[1].weight == 49151);
}
