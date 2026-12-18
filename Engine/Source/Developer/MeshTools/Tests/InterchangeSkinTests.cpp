#include <MeshTools/Import/InterchangeMesh.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

TEST(InterchangeSkin_RejectsProjectiveAndSingularBindMatrices) {
    Mat4d projective = Mat4d::Identity();
    projective.At(3, 3) = 0.9999;
    CHECK(!mesh_import::TryInverseBindTransform(projective));

    Mat4d singular = Mat4d::Identity();
    singular.At(1, 1) = 0.0;
    CHECK(!mesh_import::TryInverseBindTransform(singular));
}

TEST(InterchangeSkin_OnlyApproximatesSmallBindAxisErrors) {
    SystemAllocator allocator;
    mesh_import::InterchangeMesh mesh(allocator);
    Mat4d local = Mat4d::Identity();
    local.At(0, 1) = 2.0e-5;
    REQUIRE(mesh.AddBone("Root", NoParentBone, local));

    local.At(0, 1) = 0.01;
    auto result = mesh.AddBone("Shear", 0, local);
    CHECK(!result && result.Error() == ErrorCode::Unsupported);
    CHECK(mesh.bones.Size() == 1);
}

// 새 임포트의 라이트맵 결과 채널(Docs/Design/Ignis 14.7.3절): UV 속성 없음 → 1, 채널 n → n, 최대
// 채널 수 → 1.
TEST(InterchangeMesh_LightmapChannelIsFirstFree) {
    SystemAllocator allocator;
    MeshSource none(allocator);
    CHECK(mesh_import::InterchangeLightmapChannel(none) == 1);

    const uint8 counts[] = {1, 3, static_cast<uint8>(MeshMaxTexCoords - 1),
                            static_cast<uint8>(MeshMaxTexCoords)};
    const int32 expected[] = {1, 3, static_cast<int32>(MeshMaxTexCoords - 1), 1};
    for (usize index = 0; index < 4; ++index) {
        MeshSource mesh(allocator);
        REQUIRE(mesh.AddAttribute(MeshElement::Corner, MeshAttributeName::TexCoord,
                                  MeshValueType::Vec2, counts[index]));
        CHECK(mesh_import::InterchangeLightmapChannel(mesh) == expected[index]);
    }
}
