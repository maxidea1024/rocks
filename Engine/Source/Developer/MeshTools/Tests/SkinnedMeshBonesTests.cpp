// LOD에서 본 빼기 시험이다(Docs/Design/MeshAnimationAssets 6.8.2·6.8.5절): 조상으로 옮기기와
// 합치기, 자식 함께 빼기, 루트·없는 이름, 프로필, 필요 본, 다른 곳에서 쓰는 본, 오류.
#include <Base/InitializerList.h>
#include <MeshTools/SkinnedMeshBones.h>
#include <TestSupport/Test.h>

#include "SkinGridTestSupport.h"
#include "SkinnedMeshTestSupport.h"

using namespace rocks;

namespace skinned_mesh_bones_tests_file {

namespace {

namespace grid = rocks::skin_grid_test;

// 본 5개다: b0(루트) ← b1 ← b2, b1 ← b3, b0 ← b4.
struct Rig {
    Rig() noexcept : bones(fixture.allocator), mesh(fixture.allocator) {
        ready = fixture.ready;
        for (const int32 parent : {NoParentBone, 0, 1, 1, 0}) {
            ready = ready &&
                    skinned_mesh_test::AddBone(fixture.names, bones, parent, Transform::Identity());
        }

        ready = ready && grid::MakeSkinGrid(grid::SkinGrid{}, mesh) && mesh.boneMap.Size() == 5;
    }

    Name BoneName(uint32 bone) const noexcept {
        return bones.bones[bone].name;
    }

    skinned_mesh_test::SkinFixture fixture;
    BoneHierarchy bones;
    SkinnedMeshBuildResult mesh;
    bool ready = false;
};

// 정점의 영향에서 본의 가중치 합이다.
uint32 WeightOf(const SkinnedMeshBuildResult& skin, const Array<BoneInfluence>& all, uint32 vertex,
                uint32 bone) noexcept {
    uint32 weight = 0;
    for (uint32 slot = 0; slot < skin.influencesPerVertex; ++slot) {
        const BoneInfluence influence = grid::InfluenceAt(skin, all, vertex, slot);
        weight += influence.boneIndex == bone ? influence.weight : 0;
    }

    return weight;
}

bool HasBones(const Array<uint16>& list, Span<const uint16> wanted) noexcept {
    return list.Size() == wanted.Size() &&
           platform::MemoryEquals(list.Data(), wanted.Data(), wanted.Size() * sizeof(uint16));
}

} // namespace

TEST(SkinnedMeshBones_MovesWeightsToTheNearestKeptAncestor) {
    Rig rig;
    REQUIRE(rig.ready);
    SkinnedMeshBuildResult before(rig.fixture.allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, before));
    // b1을 빼면 자식 b2·b3도 빠지고 모두 루트로 간다.
    const Name removed[] = {rig.BoneName(1)};
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, removed, {}, rig.mesh).IsOk());
    CHECK(grid::IsConsistent(rig.mesh));
    const uint16 left[] = {0, 4};
    CHECK(HasBones(rig.mesh.boneMap, left));
    CHECK(HasBones(rig.mesh.requiredBones, left));
    for (uint32 vertex = 0; vertex < before.mesh.VertexCount(); ++vertex) {
        CHECK(WeightOf(rig.mesh, rig.mesh.influences, vertex, 4) ==
              WeightOf(before, before.influences, vertex, 4));
        CHECK(WeightOf(rig.mesh, rig.mesh.influences, vertex, 0) ==
              before.weightTotal - WeightOf(before, before.influences, vertex, 4));
        CHECK(WeightOf(rig.mesh, rig.mesh.profiles[0].influences, vertex, 4) ==
              WeightOf(before, before.profiles[0].influences, vertex, 4));
    }

    // 나머지는 그대로다.
    CHECK(grid::SameShape(rig.mesh.mesh, before.mesh));
    CHECK(rig.mesh.inverseBindMatrices.Size() == before.inverseBindMatrices.Size());
    REQUIRE(rig.mesh.morphTargets.Size() == 2);
    CHECK(grid::SameArray(rig.mesh.morphTargets[1].deltas, before.morphTargets[1].deltas));
}

TEST(SkinnedMeshBones_RemovesOnlyTheListedBranch) {
    Rig rig;
    REQUIRE(rig.ready);
    SkinnedMeshBuildResult before(rig.fixture.allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, before));
    const Name removed[] = {rig.BoneName(3), rig.BoneName(3)};
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, removed, {}, rig.mesh).IsOk());
    CHECK(grid::IsConsistent(rig.mesh));
    const uint16 left[] = {0, 1, 2, 4};
    CHECK(HasBones(rig.mesh.requiredBones, left));
    for (uint32 vertex = 0; vertex < before.mesh.VertexCount(); ++vertex) {
        CHECK(WeightOf(rig.mesh, rig.mesh.influences, vertex, 1) ==
              WeightOf(before, before.influences, vertex, 1) +
                  WeightOf(before, before.influences, vertex, 3));
        CHECK(WeightOf(rig.mesh, rig.mesh.influences, vertex, 2) ==
              WeightOf(before, before.influences, vertex, 2));
    }
}

TEST(SkinnedMeshBones_SkipsTheRootAndUnknownNames) {
    Rig rig;
    REQUIRE(rig.ready);
    auto other = rig.fixture.names.TryIntern("not a bone");
    REQUIRE(other.IsOk());
    SkinnedMeshBuildResult before(rig.fixture.allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, before));
    const Name removed[] = {rig.BoneName(0), other.Value(), Name()};
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, removed, {}, rig.mesh).IsOk());
    CHECK(grid::SameSkins(rig.mesh, before));
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, {}, {}, rig.mesh).IsOk());
    CHECK(grid::SameSkins(rig.mesh, before));
}

TEST(SkinnedMeshBones_KeepsBonesOthersRead) {
    Rig rig;
    REQUIRE(rig.ready);
    const Name removed[] = {rig.BoneName(1), rig.BoneName(4)};
    const uint16 cloth[] = {3};
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, removed, cloth, rig.mesh).IsOk());
    CHECK(grid::IsConsistent(rig.mesh));
    // 정점은 b3을 쓰지 않지만 b3과 그 조상 b1은 계산한다.
    const uint16 used[] = {0};
    const uint16 required[] = {0, 1, 3};
    CHECK(HasBones(rig.mesh.boneMap, used));
    CHECK(HasBones(rig.mesh.requiredBones, required));
    CHECK(rig.mesh.influencesPerVertex == MeshCookedInfluencesLow);
}

TEST(SkinnedMeshBones_NarrowsTheInfluenceSlots) {
    Rig rig;
    REQUIRE(rig.ready);
    for (const bool high : {false, true}) {
        grid::SkinGrid wide;
        wide.bones = 1;
        wide.influences = 5;
        wide.high = high;
        SkinnedMeshBuildResult mesh(rig.fixture.allocator);
        REQUIRE(grid::MakeSkinGrid(wide, mesh));
        REQUIRE(mesh.influencesPerVertex == MeshCookedInfluencesHigh);
        const Name removed[] = {rig.BoneName(2)};
        REQUIRE(RemoveSkinnedMeshBones(rig.bones, removed, {}, mesh).IsOk());
        CHECK(grid::IsConsistent(mesh));
        CHECK(mesh.influencesPerVertex == MeshCookedInfluencesLow);
        CHECK(mesh.weightTotal == (high ? BoneWeightTotal : SkinWeightTotal8));
    }
}

TEST(SkinnedMeshBones_RejectsBadInput) {
    Rig rig;
    REQUIRE(rig.ready);
    SkinnedMeshBuildResult before(rig.fixture.allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, before));
    const Name removed[] = {rig.BoneName(1)};
    const auto rejects = [&](Span<const uint16> others) noexcept {
        auto result = RemoveSkinnedMeshBones(rig.bones, removed, others, rig.mesh);
        return !result && result.Error() == ErrorCode::InvalidArgument;
    };
    const uint16 outside[] = {5};
    CHECK(rejects(outside));
    CHECK(grid::SameSkins(rig.mesh, before));
    // 메시가 계층에 없는 본을 쓴다.
    rig.mesh.requiredBones[4] = 9;
    CHECK(rejects({}));
    rig.mesh.requiredBones[4] = 4;
    rig.mesh.boneMap[4] = 9;
    CHECK(rejects({}));
    rig.mesh.boneMap[4] = 4;
    // 부모가 뒤에 있는 계층이다.
    rig.bones.bones[1].parentIndex = 2;
    CHECK(rejects({}));
    rig.bones.bones[1].parentIndex = 0;
    rig.mesh.influences[0].weight += 1;
    CHECK(rejects({}));
    rig.mesh.influences[0].weight -= 1;
    CHECK(!rejects({}));
}

} // namespace skinned_mesh_bones_tests_file
