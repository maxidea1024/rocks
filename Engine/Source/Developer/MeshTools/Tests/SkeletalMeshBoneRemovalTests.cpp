// LOD마다 뺄 본 목록 시험이다(Docs/Design/MeshEditor 19.8절): 가중치가 있는 본 찾기(프로필, 0인
// 가중치, 틀린 번호), 쓰이지 않는 본(조상·천·뿌리), 목록에 더하기.
#include "SkeletalMeshReductionScene.h"

#include <Base/InitializerList.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.h>
#include <MeshTools/SkeletalMeshBoneRemoval.h>

using namespace rocks;

namespace skeletal_mesh_bone_removal_tests_file {

namespace {

using namespace rocks::skinned_mesh_test;
using namespace rocks::test::skeletal_mesh_reduction_test;

// 본 여섯이다: b0(뿌리) ← b1 ← b2 ← b3, b1 ← b4, b0 ← b5. LOD는 셋이다.
struct BoneScene : CookScene {
    BoneScene() noexcept {
        ready = ready && MakeReduced(*this, 9100) && Edit([this](SkeletalMesh& value) noexcept {
                    return AddBone(names, value.bones, 1, animation_test::PoseFor(4)) &&
                           AddBone(names, value.bones, 0, animation_test::PoseFor(5));
                });
    }
};

// 이름들이 본 번호 expected의 것과 차례까지 같은지다.
bool AreBones(const SkeletalMesh& mesh, const Array<Name>& names,
              Span<const usize> expected) noexcept {
    bool same = names.Size() == expected.Size();
    for (usize index = 0; same && index < expected.Size(); ++index) {
        same = names[index] == mesh.bones.bones[expected[index]].name;
    }

    return same;
}

template <class Fn>
bool WithMesh(BoneScene& scene, Fn&& fn) noexcept {
    return scene.Edit([&](SkeletalMesh& mesh) noexcept {
        fn(mesh);
        return true;
    });
}

} // namespace

// 기본 가중치와 프로필의 본을 함께 찾는다. 가중치가 0인 영향은 세지 않고, 앞 결과에 더한다.
TEST(SkeletalMeshBoneRemoval_MarksWeightedBones) {
    SkinFixture fixture;
    REQUIRE(fixture.ready);
    MeshSource mesh(fixture.allocator);
    REQUIRE(BuildGrid(mesh, 3, 10.0f));
    REQUIRE(RigidWeights(mesh, 2) != MeshNoAttribute);
    const uint32 profile = AddWeights(mesh, "SkinWeights-Low");
    REQUIRE(profile != MeshNoAttribute);
    const BoneInfluence mixed[] = {{4, BoneWeightTotal}, {1, 0}};
    REQUIRE(SetWeights(mesh, profile, 5, mixed));

    Array<uint8> used(fixture.allocator);
    REQUIRE(used.TryResize(6));
    used[5] = 1;
    REQUIRE(MarkWeightedBones(mesh, used));
    const uint8 expected[] = {0, 0, 1, 0, 1, 1};
    for (usize bone = 0; bone < 6; ++bone) {
        CHECK(used[bone] == expected[bone]);
    }

    Array<uint8> few(fixture.allocator);
    REQUIRE(few.TryResize(4));
    const auto marked = MarkWeightedBones(mesh, few);
    CHECK(!marked && marked.Error() == ErrorCode::CorruptData);
}

// 쓰는 본의 조상과 뿌리는 남는다. 천이 쓰는 본과 기준 본도 쓰는 본이다.
TEST(SkeletalMeshBoneRemoval_FindsUnusedBones) {
    BoneScene scene;
    REQUIRE(scene.ready);
    REQUIRE(WithMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        REQUIRE(mesh.bones.bones.Size() == 6u);
        const auto unused = [&](Span<const uint8> used, Span<const usize> expected) noexcept {
            Array<Name> names(scene.allocator);
            CHECK(AppendUnusedBones(mesh, used, names).IsOk());
            CHECK(AreBones(mesh, names, expected));
        };
        const uint8 none[6] = {};
        const usize allButRoot[] = {1, 2, 3, 4, 5};
        unused(none, allButRoot);
        const uint8 second[] = {0, 0, 1, 0, 0, 0};
        const usize aroundSecond[] = {3, 4, 5};
        unused(second, aroundSecond);

        REQUIRE(scene.editor->AddElement(scene.EditorAccess(), scene.mesh, mesh.clothing));
        REQUIRE(mesh.clothing[0].usedBoneNames.TryPushBack(mesh.bones.bones[4].name));
        mesh.clothing[0].referenceBoneIndex = 5;
        const usize withCloth[] = {3};
        unused(second, withCloth);
        const uint8 all[] = {1, 1, 1, 1, 1, 1};
        unused(all, {});

        Array<Name> names(scene.allocator);
        const auto few = AppendUnusedBones(mesh, Span<const uint8>(all, 5), names);
        CHECK(!few && few.Error() == ErrorCode::InvalidArgument);
        mesh.bones.bones[2].parentIndex = 4;
        const auto order = AppendUnusedBones(mesh, all, names);
        CHECK(!order && order.Error() == ErrorCode::InvalidArgument && names.IsEmpty());
        mesh.bones.bones[2].parentIndex = 1;
    }));
}

// 고른 LOD에만, 또는 뒤 LOD 모두에 더한다. 뿌리, 모르는 이름, 이미 있는 이름은 건너뛴다.
TEST(SkeletalMeshBoneRemoval_AddsToLods) {
    BoneScene scene;
    REQUIRE(scene.ready);
    REQUIRE(WithMesh(scene, [&](SkeletalMesh& mesh) noexcept {
        const auto unknown = scene.names.TryIntern("nobody");
        REQUIRE(unknown);
        const Name names[] = {mesh.bones.bones[3].name, mesh.bones.bones[0].name, unknown.Value(),
                              mesh.bones.bones[5].name, mesh.bones.bones[3].name};
        auto added = AddBonesToRemove(mesh, names, 1, false);
        REQUIRE(added);
        CHECK(added.Value());
        const usize picked[] = {3, 5};
        CHECK(mesh.sourceLods[0].bonesToRemove.IsEmpty());
        CHECK(AreBones(mesh, mesh.sourceLods[1].bonesToRemove, picked));
        CHECK(mesh.sourceLods[2].bonesToRemove.IsEmpty());

        added = AddBonesToRemove(mesh, names, 1, false);
        CHECK(added && !added.Value());
        added = AddBonesToRemove(mesh, Span<const Name>(names, 1), 0, true);
        CHECK(added && added.Value());
        const usize one[] = {3};
        CHECK(AreBones(mesh, mesh.sourceLods[0].bonesToRemove, one));
        CHECK(AreBones(mesh, mesh.sourceLods[1].bonesToRemove, picked));
        CHECK(AreBones(mesh, mesh.sourceLods[2].bonesToRemove, one));
        added = AddBonesToRemove(mesh, Span<const Name>(names + 1, 2), 0, true);
        CHECK(added && !added.Value());

        added = AddBonesToRemove(mesh, names, 3, true);
        CHECK(!added && added.Error() == ErrorCode::InvalidArgument);
    }));
}

} // namespace skeletal_mesh_bone_removal_tests_file
