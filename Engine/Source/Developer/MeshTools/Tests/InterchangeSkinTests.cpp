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
