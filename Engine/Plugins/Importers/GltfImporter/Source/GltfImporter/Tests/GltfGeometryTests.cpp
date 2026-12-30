#include "../Private/GltfMeshReader.h"

#include <Core/Memory/SystemAllocator.h>
#include <MeshSource/MeshSourceValidation.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace {

Result<void> Read(const char* text, mesh_import::InterchangeMesh& mesh) {
    const AssetImportSource file{
        "source", {}, {reinterpret_cast<const uint8*>(text), StringView(text).ByteCount()}};
    return mesh_import::ReadGltf({&file, 1}, mesh);
}

bool Near(const Vec3& a, const Vec3& b, float tolerance = 1.0e-5f) {
    return (a - b).Length() < tolerance;
}

uint32 Corner(const MeshSource& source, StringView name) {
    return source.FindAttribute(MeshElement::Corner, name);
}

// 왼손 좌표의 반시계 앞면이 저장된 법선과 같은 쪽을 보는지 확인한다.
bool FacesMatchNormals(const MeshSource& source) {
    const uint32 normal = Corner(source, MeshAttributeName::Normal);
    const auto positions = source.Positions();
    const auto vertices = source.CornerVertices();
    for (const auto& triangle : source.TriangleCorners()) {
        const Vec3 a = positions[vertices[triangle.corners[0]]];
        const Vec3 b = positions[vertices[triangle.corners[1]]];
        const Vec3 c = positions[vertices[triangle.corners[2]]];
        if (Dot(Cross(c - a, b - a), source.GetVec3(normal, 0, triangle.corners[0])) <= 0) {
            return false;
        }
    }

    return true;
}

} // namespace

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
    CHECK(mesh.source.Positions()[1] == Vec3(100, 0, 0));
    CHECK(mesh.source.Positions()[2] == Vec3(0, 0, 100));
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
    // 원본 X축 배율 49의 역수는 엔진 X축에 남고, 동차 좌표는 정확히 1이어야 한다.
    CHECK(math::Abs(mesh.bones[1].referencePose.ToMatrix().At(0, 0) - 1.0 / 49.0) < 1.0e-6);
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

// UE GLTFCore ConvertVec3·ConvertTangent와 같은 축·부호이고, 색은 메시 빌드의 sRGB 인코딩을
// 상쇄한다.
TEST(GltfGeometry_MatchesUnrealAxesTangentSignAndColor) {
    constexpr char input[] =
        R"fixture({
    "asset": {"version": "2.0"},
    "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 36},
        {"buffer": 0, "byteOffset": 72, "byteLength": 48},
        {"buffer": 0, "byteOffset": 120, "byteLength": 36}
    ],
    "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [1, 2, 3], "max": [2, 3, 3]},
        {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
        {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC4"},
        {"bufferView": 3, "componentType": 5126, "count": 3, "type": "VEC3"}
    ],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TANGENT": 2, "COLOR_0": 3}}]}],
    "nodes": [{"mesh": 0}],
    "scenes": [{"nodes": [0]}],
    "scene": 0,
    "buffers": [{"byteLength": 156, "uri": "data:application/octet-stream;base64,AACAPwAAAEAAAEBAAAAAQAAAAEAAAEBAAACAPwAAQEAAAEBAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AACAPwAAAAAAAAAAAACAPwAAgD8AAAAAAAAAAAAAgD8AAIA/AAAAAAAAAAAAAIC/AAAAPwAAgD8AAAAAAAAAPwAAgD8AAAAAAAAAPwAAgD8AAAAA"}]
})fixture";
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    REQUIRE(Read(input, mesh));
    REQUIRE(ValidateMeshSource(mesh.source));

    const MeshSource& source = mesh.source;
    CHECK(source.Positions()[0] == Vec3(100, 300, 200));
    CHECK(source.GetVec3(Corner(source, MeshAttributeName::Normal), 0, 0) == Vec3(0, 1, 0));
    CHECK(source.GetVec3(Corner(source, MeshAttributeName::Tangent), 0, 0) == Vec3(1, 0, 0));
    const uint32 sign = Corner(source, MeshAttributeName::BinormalSign);
    CHECK(source.GetFloat(sign, 0, 0) == 1.0f);
    CHECK(source.GetFloat(sign, 0, 2) == -1.0f);
    CHECK(FacesMatchNormals(source));

    const Vec4 color = source.GetVec4(Corner(source, MeshAttributeName::Color), 0, 0);
    CHECK(LinearColor(color.x, color.y, color.z, color.w).ToSRGB() == Color(128, 255, 0, 255));
    CHECK(!mesh.missingTangents && !mesh.generatedNormals);
    CHECK(!mesh.discardedAttributes);
}

// 법선이 없는 primitive만 평면 법선을 얻고, 옆 primitive가 가진 법선은 그대로 남는다.
TEST(GltfGeometry_MissingNormalsBecomeFlatPerPrimitive) {
    constexpr char input[] =
        R"fixture({
    "asset": {"version": "2.0"},
    "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 36},
        {"buffer": 0, "byteOffset": 72, "byteLength": 48},
        {"buffer": 0, "byteOffset": 120, "byteLength": 12}
    ],
    "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
        {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
        {"bufferView": 2, "componentType": 5126, "count": 4, "type": "VEC3", "min": [0, 0, 0], "max": [0, 1, 1]},
        {"bufferView": 3, "componentType": 5123, "count": 6, "type": "SCALAR"}
    ],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}}, {"attributes": {"POSITION": 2}, "indices": 3}]}],
    "nodes": [{"mesh": 0}],
    "scenes": [{"nodes": [0]}],
    "scene": 0,
    "buffers": [{"byteLength": 132, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAmpkZPwAAAADNzEw/mpkZPwAAAADNzEw/mpkZPwAAAADNzEw/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAgD8AAIA/AAAAAAAAgD8AAAAAAAABAAIAAAACAAMA"}]
})fixture";
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    REQUIRE(Read(input, mesh));
    REQUIRE(ValidateMeshSource(mesh.source));

    const MeshSource& source = mesh.source;
    const uint32 normal = Corner(source, MeshAttributeName::Normal);
    REQUIRE(source.Count(MeshElement::Vertex) == 7);
    REQUIRE(source.Count(MeshElement::Corner) == 9);
    for (uint32 corner = 0; corner < 3; ++corner) {
        CHECK(Near(source.GetVec3(normal, 0, corner), Vec3(0.6f, 0.8f, 0)));
    }

    for (uint32 corner = 3; corner < 9; ++corner) {
        CHECK(Near(source.GetVec3(normal, 0, corner), Vec3(-1, 0, 0)));
    }

    CHECK(FacesMatchNormals(source));
    CHECK(mesh.missingTangents && mesh.generatedNormals);
}

// 부모 이동과 거울 배율이 정점에 구워지고, 면·법선·종법선 부호가 서로 맞게 뒤집힌다.
TEST(GltfGeometry_BakesMirroredNodeTransform) {
    constexpr char input[] =
        R"fixture({
    "asset": {"version": "2.0"},
    "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 36},
        {"buffer": 0, "byteOffset": 72, "byteLength": 48}
    ],
    "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
        {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
        {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC4"}
    ],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TANGENT": 2}}]}],
    "nodes": [
        {"name": "Parent", "translation": [0, 2, 0], "children": [1]},
        {"mesh": 0, "scale": [-2, 1, 1]}
    ],
    "scenes": [{"nodes": [0]}],
    "scene": 0,
    "buffers": [{"byteLength": 120, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AACAPwAAAAAAAAAAAACAPwAAgD8AAAAAAAAAAAAAgD8AAIA/AAAAAAAAAAAAAIA/"}]
})fixture";
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    REQUIRE(Read(input, mesh));
    REQUIRE(ValidateMeshSource(mesh.source));

    const MeshSource& source = mesh.source;
    CHECK(source.Positions()[0] == Vec3(0, 0, 200));
    CHECK(source.Positions()[1] == Vec3(-200, 0, 200));
    CHECK(source.Positions()[2] == Vec3(0, 0, 300));
    CHECK(Near(source.GetVec3(Corner(source, MeshAttributeName::Normal), 0, 0), Vec3(0, 1, 0)));
    CHECK(Near(source.GetVec3(Corner(source, MeshAttributeName::Tangent), 0, 0), Vec3(-1, 0, 0)));
    CHECK(source.GetFloat(Corner(source, MeshAttributeName::BinormalSign), 0, 0) == -1.0f);
    CHECK(FacesMatchNormals(source));
    CHECK(!mesh.discardedAttributes);
}

// 출력 메시는 하나이므로 배치가 다른 두 번째 노드는 버리되 그 사실을 남긴다.
TEST(GltfGeometry_ReportsDifferentInstancesOfOneMesh) {
    constexpr char input[] =
        R"fixture({
    "asset": {"version": "2.0"},
    "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 36},
        {"buffer": 0, "byteOffset": 72, "byteLength": 48}
    ],
    "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
        {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
        {"bufferView": 2, "componentType": 5126, "count": 3, "type": "VEC4"}
    ],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "TANGENT": 2}}]}],
    "nodes": [
        {"mesh": 0, "translation": [1, 0, 0]},
        {"mesh": 0, "translation": [5, 0, 0]}
    ],
    "scenes": [{"nodes": [0, 1]}],
    "scene": 0,
    "buffers": [{"byteLength": 120, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AACAPwAAAAAAAAAAAACAPwAAgD8AAAAAAAAAAAAAgD8AAIA/AAAAAAAAAAAAAIA/"}]
})fixture";
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    REQUIRE(Read(input, mesh));
    REQUIRE(ValidateMeshSource(mesh.source));

    const MeshSource& source = mesh.source;
    CHECK(source.Count(MeshElement::Triangle) == 1);
    CHECK(source.Positions()[0] == Vec3(100, 0, 0));
    CHECK(mesh.discardedAttributes);
}

// 회전·배율을 가진 상위 노드 아래의 스킨은 정점·루트 본·루트 트랙이 모두 장면에 놓인 자세로
// 들어온다. 스킨 메시 노드 자신의 이동은 glTF 규격대로 무시한다.
TEST(GltfGeometry_BakesTransformAboveSkeleton) {
    constexpr char input[] =
        R"fixture({
    "asset": {"version": "2.0"},
    "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 36},
        {"buffer": 0, "byteOffset": 72, "byteLength": 12},
        {"buffer": 0, "byteOffset": 84, "byteLength": 48},
        {"buffer": 0, "byteOffset": 132, "byteLength": 128},
        {"buffer": 0, "byteOffset": 260, "byteLength": 8},
        {"buffer": 0, "byteOffset": 268, "byteLength": 24}
    ],
    "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
        {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"},
        {"bufferView": 2, "componentType": 5121, "count": 3, "type": "VEC4"},
        {"bufferView": 3, "componentType": 5126, "count": 3, "type": "VEC4"},
        {"bufferView": 4, "componentType": 5126, "count": 2, "type": "MAT4"},
        {"bufferView": 5, "componentType": 5126, "count": 2, "type": "SCALAR", "min": [0], "max": [0.016666668]},
        {"bufferView": 6, "componentType": 5126, "count": 2, "type": "VEC3"}
    ],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1, "JOINTS_0": 2, "WEIGHTS_0": 3}}]}],
    "nodes": [
        {"mesh": 0, "skin": 0, "translation": [7, 0, 0]},
        {"name": "Armature", "translation": [0, 2, 0], "rotation": [0, 0.70710678, 0, 0.70710678], "scale": [2, 2, 2], "children": [2]},
        {"name": "Root", "children": [3]},
        {"name": "Child", "translation": [0, 1, 0]}
    ],
    "scenes": [{"nodes": [0, 1]}],
    "scene": 0,
    "skins": [{"joints": [3, 2], "inverseBindMatrices": 4}],
    "animations": [{"samplers": [{"input": 5, "output": 6}], "channels": [{"sampler": 0, "target": {"node": 2, "path": "translation"}}]}],
    "buffers": [{"byteLength": 292, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AQAAAAEAAAABAAAAAACAPwAAAAAAAAAAAAAAAAAAgD4AAEA/AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgL8AAAAAAACAPwAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAiYiIPAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAA=="}]
})fixture";
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    mesh.skinned = true;
    REQUIRE(Read(input, mesh));
    REQUIRE(ValidateMeshSource(mesh.source));

    constexpr float tolerance = 1.0e-3f;
    const MeshSource& source = mesh.source;
    CHECK(Near(source.Positions()[0], Vec3(0, 0, 200), tolerance));
    CHECK(Near(source.Positions()[1], Vec3(0, -200, 200), tolerance));
    CHECK(Near(source.Positions()[2], Vec3(0, 0, 400), tolerance));
    CHECK(Near(source.GetVec3(Corner(source, MeshAttributeName::Normal), 0, 0), Vec3(1, 0, 0)));
    CHECK(FacesMatchNormals(source));

    REQUIRE(mesh.bones.Size() == 2);
    CHECK(mesh.bones[0].name == "Root");
    const Mat4d root = mesh.bones[0].referencePose.ToMatrix();
    CHECK(Near(Vec3(root.TransformPoint(Vec3d(100, 0, 0))), Vec3(0, -200, 200), tolerance));
    const Vec3d child = mesh.bones[1].referencePose.ToMatrix().GetTranslation();
    CHECK(Near(Vec3(child), Vec3(0, 0, 100), tolerance));

    REQUIRE(mesh.clips.Size() == 1);
    REQUIRE(mesh.clips[0].tracks.Size() == 2);
    const auto& track = mesh.clips[0].tracks[0];
    REQUIRE(track.translation.Size() == 2);
    CHECK(Near(track.translation[0], Vec3(0, 0, 200), tolerance));
    CHECK(Near(track.translation[1], Vec3(0, -200, 200), tolerance));
    CHECK(Near(track.scale[0], Vec3(2, 2, 2), tolerance));
}

// 장면 밖 노드는 인스턴스가 아니고, 배율 0인 노드는 실패하지 않고 위치만 납작하게 한다.
TEST(GltfGeometry_IgnoresOrphanNodeAndAcceptsZeroScale) {
    constexpr char input[] =
        R"fixture({
    "asset": {"version": "2.0"},
    "bufferViews": [
        {"buffer": 0, "byteOffset": 0, "byteLength": 36},
        {"buffer": 0, "byteOffset": 36, "byteLength": 36}
    ],
    "accessors": [
        {"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0]},
        {"bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3"}
    ],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}}]}],
    "nodes": [
        {"mesh": 0, "translation": [9, 0, 0]},
        {"translation": [0, 0, 3], "children": [2]},
        {"mesh": 0, "scale": [1, 1, 0]}
    ],
    "scenes": [{"nodes": [1]}],
    "scene": 0,
    "buffers": [{"byteLength": 72, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/"}]
})fixture";
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    REQUIRE(Read(input, mesh));
    REQUIRE(ValidateMeshSource(mesh.source));

    const MeshSource& source = mesh.source;
    CHECK(source.Positions()[1] == Vec3(100, 300, 0));
    CHECK(source.GetVec3(Corner(source, MeshAttributeName::Normal), 0, 0) == Vec3(0, 1, 0));
    CHECK(!mesh.discardedAttributes);
}
