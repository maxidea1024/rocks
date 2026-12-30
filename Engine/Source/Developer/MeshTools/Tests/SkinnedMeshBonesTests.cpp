// LOD에서 본 빼기 시험이다(Docs/Design/MeshAnimationAssets 6.8.2·6.8.5절): 조상으로 옮기기와
// 합치기, 자식 함께 빼기, 루트·없는 이름, 프로필, 필요 본, 다른 곳에서 쓰는 본, 오류. 뺀 본의 pose
// 굽기(6.8.7절)도 본다: 위치·방향·쌍법선 부호, 남는 본, 기준 pose와 같은 pose, 오류.
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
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

SkinnedMeshBoneRemoval Removal(Span<const Name> removed, Span<const Transform> pose = {},
                               Span<const uint16> others = {}) noexcept {
    SkinnedMeshBoneRemoval removal;
    removal.bonesToRemove = removed;
    removal.requiredByOthers = others;
    removal.bakePose = pose;
    return removal;
}

bool Near(const Vec3& a, const Vec3& b) noexcept {
    constexpr float Tolerance = 1.0e-3f;
    return math::Abs(a.x - b.x) <= Tolerance && math::Abs(a.y - b.y) <= Tolerance &&
           math::Abs(a.z - b.z) <= Tolerance;
}

bool Same(const Vec3& a, const Vec3& b) noexcept {
    return platform::MemoryEquals(&a, &b, sizeof(Vec3));
}

// bounds의 상자가 정점 위치를 꼭 맞게 감싸는지다.
bool BoundsFit(const StaticMeshBuildResult& mesh) noexcept {
    Vec3 low = mesh.positions[0];
    Vec3 high = mesh.positions[0];
    for (const Vec3& position : mesh.positions) {
        low = Vec3(math::Min(low.x, position.x), math::Min(low.y, position.y),
                   math::Min(low.z, position.z));
        high = Vec3(math::Max(high.x, position.x), math::Max(high.y, position.y),
                    math::Max(high.z, position.z));
    }

    return Near(Vec3(mesh.bounds.boxMin), low) && Near(Vec3(mesh.bounds.boxMax), high) &&
           mesh.bounds.sphereRadius > 0.0;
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
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed), rig.mesh).IsOk());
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
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed), rig.mesh).IsOk());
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
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed), rig.mesh).IsOk());
    CHECK(grid::SameSkins(rig.mesh, before));
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal({}), rig.mesh).IsOk());
    CHECK(grid::SameSkins(rig.mesh, before));
}

TEST(SkinnedMeshBones_KeepsBonesOthersRead) {
    Rig rig;
    REQUIRE(rig.ready);
    const Name removed[] = {rig.BoneName(1), rig.BoneName(4)};
    const uint16 cloth[] = {3};
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed, {}, cloth), rig.mesh).IsOk());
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
        REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed), mesh).IsOk());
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
        auto result = RemoveSkinnedMeshBones(rig.bones, Removal(removed, {}, others), rig.mesh);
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

// b1과 그 자식 b2·b3을 빼며 b1은 z축으로 90도 돌고 x로 100, b2는 z로 10 옮긴 pose를 굽는다. b3의
// 값은 기준 pose지만 부모를 따라 움직인다. 정점은 뺀 본의 몫만큼 옮겨진다. 남는 본의 값은 보지
// 않는다.
TEST(SkinnedMeshBones_BakesThePoseOfRemovedBones) {
    Rig rig;
    REQUIRE(rig.ready);
    SkinnedMeshBuildResult before(rig.fixture.allocator);
    SkinnedMeshBuildResult plain(rig.fixture.allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, before) &&
            grid::MakeSkinGrid(grid::SkinGrid{}, plain));
    const Name removed[] = {rig.BoneName(1)};
    constexpr double HalfRoot = 0.70710678118654752440;
    constexpr double Lift = 10.0;
    Transform pose[5];
    pose[0].translation = Vec3d(0.0, 0.0, 700.0);
    pose[1].rotation = Quatd(0.0, 0.0, HalfRoot, HalfRoot);
    pose[1].translation = Vec3d(100.0, 0.0, 0.0);
    pose[2].translation = Vec3d(0.0, 0.0, Lift);
    pose[4].translation = Vec3d(900.0, 0.0, 0.0);
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed), plain).IsOk());
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed, pose), rig.mesh).IsOk());
    CHECK(grid::IsConsistent(rig.mesh));
    // 영향·프로필·bone map·morph는 굽지 않은 결과와 같다.
    CHECK(grid::SameSkins(rig.mesh, plain));
    CHECK(grid::SameShape(plain.mesh, before.mesh));
    CHECK(grid::SameArray(rig.mesh.mesh.indices, before.mesh.indices));
    uint32 wrong = 0;
    for (uint32 vertex = 0; vertex < before.mesh.VertexCount(); ++vertex) {
        const float total = static_cast<float>(before.weightTotal);
        const float lifted =
            static_cast<float>(WeightOf(before, before.influences, vertex, 2)) / total;
        const float turned =
            lifted + static_cast<float>(WeightOf(before, before.influences, vertex, 1) +
                                        WeightOf(before, before.influences, vertex, 3)) /
                         total;
        const Vec3& from = before.mesh.positions[vertex];
        const Vec3 to(from.x + (100.0f - from.y - from.x) * turned,
                      from.y + (from.x - from.y) * turned,
                      from.z + static_cast<float>(Lift) * lifted);
        const float length = math::Sqrt((1.0f - turned) * (1.0f - turned) + turned * turned);
        const Vec3 tangent((1.0f - turned) / length, turned / length, 0.0f);
        wrong += Near(rig.mesh.mesh.positions[vertex], to) &&
                         Near(rig.mesh.mesh.normals[vertex], Vec3(0.0f, 0.0f, 1.0f)) &&
                         Near(rig.mesh.mesh.tangents[vertex], tangent) &&
                         rig.mesh.mesh.binormalSigns[vertex] == 1.0f
                     ? 0
                     : 1;
    }

    CHECK(wrong == 0u);
    CHECK(BoundsFit(rig.mesh.mesh));
}

// 뺀 본에 붙지 않은 정점은 bit까지 그대로다. 남는 본(b1·b2)의 pose는 쓰지 않는다.
TEST(SkinnedMeshBones_BakesOnlyVerticesOfRemovedBones) {
    Rig rig;
    REQUIRE(rig.ready);
    SkinnedMeshBuildResult before(rig.fixture.allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, before));
    const Name removed[] = {rig.BoneName(3)};
    Transform pose[5];
    pose[1].translation = Vec3d(300.0, 0.0, 0.0);
    pose[2].translation = Vec3d(0.0, 300.0, 0.0);
    pose[3].translation = Vec3d(0.0, 0.0, 50.0);
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed, pose), rig.mesh).IsOk());
    uint32 moved = 0;
    uint32 wrong = 0;
    for (uint32 vertex = 0; vertex < before.mesh.VertexCount(); ++vertex) {
        const uint32 weight = WeightOf(before, before.influences, vertex, 3);
        const Vec3& from = before.mesh.positions[vertex];
        const Vec3& to = rig.mesh.mesh.positions[vertex];
        if (weight == 0) {
            wrong += Same(from, to) ? 0 : 1;
            continue;
        }

        ++moved;
        const float share = static_cast<float>(weight) / static_cast<float>(before.weightTotal);
        wrong += Near(to, Vec3(from.x, from.y, from.z + 50.0f * share)) ? 0 : 1;
    }

    CHECK(moved != 0u && moved < before.mesh.VertexCount() && wrong == 0u);
    CHECK(BoundsFit(rig.mesh.mesh));
}

// 뒤집힌 본에 붙은 정점은 tangent와 함께 쌍법선 부호가 바뀐다. 방향이 0이 되면 원래 방향이고 부호도
// 원래 값이다.
TEST(SkinnedMeshBones_BakesMirroredBases) {
    for (const double scale : {-1.0, 0.0}) {
        Rig rig;
        REQUIRE(rig.ready);
        grid::SkinGrid rigid;
        rigid.bones = 5;
        rigid.influences = 1;
        SkinnedMeshBuildResult mesh(rig.fixture.allocator);
        REQUIRE(grid::MakeSkinGrid(rigid, mesh) && mesh.boneMap.Size() == 5);
        // 격자의 부호는 모두 +1이다. 0으로 눌러도 원래 부호가 남는지 보려고 뒤집어 둔다.
        const float original = scale == 0.0 ? -1.0f : 1.0f;
        for (float& sign : mesh.mesh.binormalSigns) {
            sign = original;
        }

        const Name removed[] = {rig.BoneName(3)};
        Transform pose[5];
        pose[3].scale = Vec3d(scale, 1.0, 1.0);
        REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed, pose), mesh).IsOk());
        uint32 mirrored = 0;
        uint32 wrong = 0;
        for (uint32 vertex = 0; vertex < mesh.mesh.VertexCount(); ++vertex) {
            const uint32 column = vertex % (rigid.cells + 1);
            const bool own = grid::BoneOfColumn(rigid, column) == 3;
            mirrored += own ? 1 : 0;
            const float x = static_cast<float>(column) * grid::CellSize;
            const Vec3 tangent(own && scale < 0.0 ? -1.0f : 1.0f, 0.0f, 0.0f);
            const bool sign =
                mesh.mesh.binormalSigns[vertex] == (own && scale < 0.0 ? -original : original);
            const float expected = own ? x * static_cast<float>(scale) : x;
            wrong += Near(mesh.mesh.tangents[vertex], tangent) && sign &&
                             Near(mesh.mesh.normals[vertex], Vec3(0.0f, 0.0f, 1.0f)) &&
                             math::Abs(mesh.mesh.positions[vertex].x - expected) <= 1.0e-3f
                         ? 0
                         : 1;
        }

        CHECK(mirrored != 0u && wrong == 0u);
    }
}

// 기준 pose와 같은 pose, 뺄 본이 없는 때의 pose는 정점과 bounds를 건드리지 않는다.
TEST(SkinnedMeshBones_KeepsBitsForTheReferencePose) {
    Rig rig;
    REQUIRE(rig.ready);
    SkinnedMeshBuildResult plain(rig.fixture.allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, plain));
    const Name removed[] = {rig.BoneName(1)};
    Transform pose[5];
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed), plain).IsOk());
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed, pose), rig.mesh).IsOk());
    CHECK(grid::SameSkins(rig.mesh, plain) && grid::SameShape(rig.mesh.mesh, plain.mesh));
    CHECK(rig.mesh.mesh.bounds.sphereRadius == plain.mesh.bounds.sphereRadius);

    SkinnedMeshBuildResult untouched(rig.fixture.allocator);
    SkinnedMeshBuildResult before(rig.fixture.allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, untouched) &&
            grid::MakeSkinGrid(grid::SkinGrid{}, before));
    const Name root[] = {rig.BoneName(0)};
    pose[1].translation = Vec3d(0.0, 0.0, 90.0);
    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(root, pose), untouched).IsOk());
    CHECK(grid::SameSkins(untouched, before) && grid::SameShape(untouched.mesh, before.mesh));
}

// 굽기만 하면 정점만 움직이고, 이어서 본을 빼면 한 번에 한 것과 같다. pose가 없거나 뺄 본이 없으면
// 그대로다.
TEST(SkinnedMeshBones_BakesBeforeRemoving) {
    Rig rig;
    REQUIRE(rig.ready);
    SkinnedMeshBuildResult before(rig.fixture.allocator);
    SkinnedMeshBuildResult together(rig.fixture.allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, before) &&
            grid::MakeSkinGrid(grid::SkinGrid{}, together));
    const Name removed[] = {rig.BoneName(1)};
    const Name root[] = {rig.BoneName(0)};
    Transform pose[5];
    pose[1].translation = Vec3d(5.0, 0.0, 40.0);
    REQUIRE(BakeSkinnedMeshBones(rig.bones, Removal(root, pose), rig.mesh).IsOk() &&
            BakeSkinnedMeshBones(rig.bones, Removal(removed), rig.mesh).IsOk());
    CHECK(grid::SameSkins(rig.mesh, before) && grid::SameShape(rig.mesh.mesh, before.mesh));

    REQUIRE(BakeSkinnedMeshBones(rig.bones, Removal(removed, pose), rig.mesh).IsOk());
    CHECK(grid::SameSkins(rig.mesh, before) && !grid::SameShape(rig.mesh.mesh, before.mesh));
    CHECK(grid::SameArray(rig.mesh.requiredBones, before.requiredBones));
    CHECK(BoundsFit(rig.mesh.mesh));

    REQUIRE(RemoveSkinnedMeshBones(rig.bones, Removal(removed), rig.mesh).IsOk() &&
            RemoveSkinnedMeshBones(rig.bones, Removal(removed, pose), together).IsOk());
    CHECK(grid::SameSkins(rig.mesh, together) && grid::SameShape(rig.mesh.mesh, together.mesh));
}

TEST(SkinnedMeshBones_RejectsBadPose) {
    Rig rig;
    REQUIRE(rig.ready);
    SkinnedMeshBuildResult before(rig.fixture.allocator);
    REQUIRE(grid::MakeSkinGrid(grid::SkinGrid{}, before));
    const Name removed[] = {rig.BoneName(1)};
    Transform pose[6];
    const auto rejects = [&](usize count) noexcept {
        auto result = RemoveSkinnedMeshBones(
            rig.bones, Removal(removed, Span<const Transform>(pose, count)), rig.mesh);
        return !result && result.Error() == ErrorCode::InvalidArgument &&
               grid::SameSkins(rig.mesh, before) && grid::SameShape(rig.mesh.mesh, before.mesh);
    };
    CHECK(rejects(4) && rejects(6));
    pose[4].translation.x = static_cast<double>(platform::PlatformMath::QuietNaN<float>());
    CHECK(rejects(5));
    pose[4].translation.x = 0.0;
    // 구운 위치가 float에 들지 않는다.
    pose[1].translation.x = 1.0e300;
    CHECK(rejects(5));
    pose[1].translation.x = 1.0;
    // inverse-bind가 본마다 있지 않다.
    REQUIRE(rig.mesh.inverseBindMatrices.TryResize(4));
    CHECK(rejects(5));
    REQUIRE(rig.mesh.inverseBindMatrices.TryPushBack(Mat4d::Identity()));
    CHECK(!rejects(5));
}

} // namespace skinned_mesh_bones_tests_file
