// 굽는 pose 읽기 시험이다(Docs/Design/MeshAnimationAssets 6.8.7절): 첫 프레임 값과 리타깃, 두
// 클립의 차례, 스켈레톤이 다른 클립, 클립을 열지 않는 때, 클립을 함께 쓰는 LOD, 오류.
#include "SkeletalMeshBakeScene.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <MeshTools/SkeletalMeshBakePose.h>

using namespace rocks;
namespace skeletal_mesh_bake_pose_tests_file {

namespace {

using namespace rocks::test::skeletal_mesh_bake_test;

constexpr uint64 MeshSeed = 31;

// 줄인 LOD들이 있는 메시와 그 스켈레톤이다.
struct PoseScene {
    explicit PoseScene(BoneTranslationRetarget mode = BoneTranslationRetarget::Animation) noexcept
        : assets(scene), poses(scene.allocator) {
        ready = scene.ready && MakeReduced(scene, MeshSeed);
        skeleton = ready ? assets.AddSkeleton(SkeletonSeed, mode) : ObjectHandle{};
        ready = ready && !skeleton.IsNull() && assets.UseSkeleton(skeleton);
    }

    Result<void> Read(bool open = true, uint32 lod = MeshNoIndex) noexcept {
        const ObjectAccessContext access = scene.EditorAccess();
        SkeletalMeshBakePoseInput input;
        input.registry = scene.editor.Get();
        input.access = &access;
        input.mesh = scene.mesh;
        input.asset = scene.asset;
        input.package = scene.package.Handle();
        input.bulk = open ? &scene.sourceBulk : nullptr;
        input.dependencies = open ? &assets : nullptr;
        input.lod = lod;
        failure = AssetDiagnostic{};
        return ReadSkeletalMeshBakePoses(input, poses, &failure);
    }

    // LOD lod의 pose가 메시의 기준 pose에서 본 moved의 이동만 to로 바꾼 값인지다. 다른 본은 bit까지
    // 같아야 한다.
    bool Moves(uint32 lod, uint32 moved, const Vec3d& to) noexcept {
        const Span<const Transform> pose = poses.PoseOf(lod);
        return pose.Size() == SheetBones && scene.Edit([&](SkeletalMesh& value) noexcept {
            for (uint32 bone = 0; bone < SheetBones; ++bone) {
                Transform expected = value.bones.referencePose[bone];
                if (bone == moved) {
                    expected.translation = to;
                }

                if (!animation_test::SameTransform(pose[bone], expected)) {
                    return false;
                }
            }

            return true;
        });
    }

    CookScene scene;
    BakeAssets assets;
    SkeletalMeshBakePoses poses;
    AssetDiagnostic failure;
    ObjectHandle skeleton{};
    bool ready = false;
};

} // namespace

// 첫 프레임의 이동이다. 가산 클립도 원본 값을 그대로 쓴다. 트랙이 없는 본은 기준 pose다.
TEST(SkeletalMeshBakePose_ReadsTheFirstFrame) {
    for (const AdditiveType additive : {AdditiveType::None, AdditiveType::LocalSpace}) {
        PoseScene scene;
        REQUIRE(scene.ready);
        REQUIRE(
            scene.assets.AddClip(ClipSeed, scene.skeleton, 1, Vec3(7.0f, 8.0f, 9.0f), additive));
        REQUIRE(BakeLod(scene.scene, 1, 1, ClipSeed));
        REQUIRE(scene.Read());
        REQUIRE(scene.poses.lods.Size() == 3 && scene.poses.poses.Size() == 1);
        CHECK(scene.Moves(1, 1, Vec3d(7.0, 8.0, 9.0)));
        CHECK(scene.poses.PoseOf(0).IsEmpty() && scene.poses.PoseOf(2).IsEmpty() &&
              scene.poses.PoseOf(9).IsEmpty());
        CHECK(!scene.poses.lods[1].mismatched && scene.assets.Opens(ClipSeed) == 1u);
    }
}

// 스켈레톤이 본의 이동을 쓰지 않게 하면 재생처럼 기준 pose의 이동이다.
TEST(SkeletalMeshBakePose_AppliesRetargeting) {
    PoseScene scene(BoneTranslationRetarget::Skeleton);
    REQUIRE(scene.ready);
    REQUIRE(scene.assets.AddClip(ClipSeed, scene.skeleton, 1, Vec3(7.0f, 8.0f, 9.0f)));
    REQUIRE(BakeLod(scene.scene, 1, 1, ClipSeed));
    REQUIRE(scene.Read());
    CHECK(scene.Moves(1, 1, animation_test::PoseFor(1).translation));
}

// bakePoseOverride를 먼저 쓰고 그때 bakePose는 열지 않는다. 스켈레톤이 다르면 bakePose를 쓴다. 둘
// 다 다르면 굽지 않고 알린다.
TEST(SkeletalMeshBakePose_PrefersTheOverride) {
    struct Case {
        bool overrideMatches;
        bool baseMatches;
    };
    for (const Case& each : {Case{true, true}, Case{false, true}, Case{false, false}}) {
        PoseScene scene;
        REQUIRE(scene.ready);
        const ObjectHandle other = scene.assets.AddSkeleton(OtherSkeletonSeed);
        REQUIRE(!other.IsNull());
        REQUIRE(scene.assets.AddClip(ClipSeed, each.baseMatches ? scene.skeleton : other, 1,
                                     Vec3(1.0f, 0.0f, 0.0f)) &&
                scene.assets.AddClip(OtherClipSeed, each.overrideMatches ? scene.skeleton : other,
                                     1, Vec3(2.0f, 0.0f, 0.0f)));
        REQUIRE(BakeLod(scene.scene, 2, 1, ClipSeed, OtherClipSeed));
        REQUIRE(scene.Read());
        const bool bakes = each.overrideMatches || each.baseMatches;
        CHECK(scene.poses.lods[2].mismatched == !bakes);
        CHECK(scene.poses.PoseOf(2).IsEmpty() == !bakes);
        CHECK(!bakes || scene.Moves(2, 1, Vec3d(each.overrideMatches ? 2.0 : 1.0, 0.0, 0.0)));
        CHECK(scene.assets.Opens(OtherClipSeed) == 1u);
        CHECK(scene.assets.Opens(ClipSeed) == (each.overrideMatches ? 0u : 1u));
    }
}

// 스켈레톤이 없는 메시는 클립이 스켈레톤이 없어도 굽지 않는다.
TEST(SkeletalMeshBakePose_NeedsASkeleton) {
    PoseScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.assets.UseSkeleton(ObjectHandle{}));
    REQUIRE(scene.assets.AddClip(ClipSeed, ObjectHandle{}, 1, Vec3(1.0f, 0.0f, 0.0f)));
    REQUIRE(BakeLod(scene.scene, 1, 1, ClipSeed));
    REQUIRE(scene.Read());
    CHECK(scene.poses.lods[1].mismatched && scene.poses.PoseOf(1).IsEmpty());
}

TEST(SkeletalMeshBakePose_SharesClips) {
    PoseScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.assets.AddClip(ClipSeed, scene.skeleton, 1, Vec3(3.0f, 0.0f, 0.0f)) &&
            scene.assets.AddClip(OtherClipSeed, scene.skeleton, 2, Vec3(4.0f, 0.0f, 0.0f)));
    REQUIRE(BakeLod(scene.scene, 0, 1, OtherClipSeed) && BakeLod(scene.scene, 1, 1, ClipSeed) &&
            BakeLod(scene.scene, 2, 2, ClipSeed));
    REQUIRE(scene.Read());
    CHECK(scene.poses.poses.Size() == 2 && scene.poses.lods[1].pose == scene.poses.lods[2].pose);
    CHECK(scene.Moves(0, 2, Vec3d(4.0, 0.0, 0.0)) && scene.Moves(2, 1, Vec3d(3.0, 0.0, 0.0)));
    CHECK(scene.assets.Opens(ClipSeed) == 1u && scene.assets.Opens(OtherClipSeed) == 1u);
}

// 고른 LOD와 그것이 줄이는 앞 LOD의 클립만 연다. 다른 LOD의 클립이 없어도 읽는다.
TEST(SkeletalMeshBakePose_ReadsTheChosenLod) {
    PoseScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.assets.AddClip(ClipSeed, scene.skeleton, 1, Vec3(3.0f, 0.0f, 0.0f)) &&
            scene.assets.AddClip(OtherClipSeed, scene.skeleton, 2, Vec3(4.0f, 0.0f, 0.0f)));
    REQUIRE(BakeLod(scene.scene, 0, 1, ClipSeed) && BakeLod(scene.scene, 1, 1, OtherClipSeed) &&
            BakeLod(scene.scene, 2, 1, AbsentSeed));
    REQUIRE(scene.Read(true, 0));
    const Array<SkeletalMeshBakePoses::Lod>& lods = scene.poses.lods;
    CHECK(lods.Size() == 3 && lods[0].read && !lods[1].read && !lods[2].read);
    CHECK(scene.Moves(0, 1, Vec3d(3.0, 0.0, 0.0)) && scene.poses.PoseOf(1).IsEmpty());
    CHECK(scene.assets.Opens(OtherClipSeed) == 0u);

    REQUIRE(scene.Read(true, 1));
    CHECK(lods.Size() == 3 && lods[0].read && lods[1].read && !lods[2].read);
    CHECK(scene.Moves(0, 1, Vec3d(3.0, 0.0, 0.0)) && scene.Moves(1, 2, Vec3d(4.0, 0.0, 0.0)));

    auto broken = scene.Read(true, 2);
    CHECK(!broken && scene.failure.related == MeshId(AbsentSeed));
    auto outside = scene.Read(true, 3);
    CHECK(!outside && outside.Error() == ErrorCode::InvalidArgument);
}

// 뺄 본이 없거나 루트·없는 이름뿐이거나, 클립이 없거나, 만들 수 없는 LOD는 클립을 열지 않는다. 그런
// 메시는 여는 길이 없어도 읽는다.
TEST(SkeletalMeshBakePose_OpensNothingWithoutRemovedBones) {
    PoseScene scene;
    REQUIRE(scene.ready);
    const Name missing = scene.scene.names.TryIntern("NoSuchBone").Value();
    REQUIRE(BakeLod(scene.scene, 0, 1, 0) && BakeLod(scene.scene, 1, 0, AbsentSeed) &&
            BakeLod(scene.scene, 2, 1, AbsentSeed));
    REQUIRE(scene.scene.Edit([&](SkeletalMesh& value) noexcept {
        value.sourceLods[2].bonesToRemove.Clear();
        CHECK(value.sourceLods[1].bonesToRemove.TryPushBack(missing));
        for (uint32 lod = 0; lod < 3; ++lod) {
            CHECK(!SkeletalMeshLodBakesPose(value, lod));
        }

        return true;
    }));
    REQUIRE(scene.Read(false));
    CHECK(scene.poses.lods.Size() == 3 && scene.poses.poses.IsEmpty());

    // 원본이 없는 LOD 0과 그것을 줄이는 LOD는 만들지 않는다.
    REQUIRE(scene.scene.Edit([](SkeletalMesh& value) noexcept {
        CHECK(value.sourceLods[1].bonesToRemove.TryPushBack(value.bones.bones[1].name));
        CHECK(SkeletalMeshLodBakesPose(value, 1));
        value.sourceLods[0].hasSource = false;
        CHECK(!SkeletalMeshLodBakesPose(value, 1));
        return true;
    }));
    CHECK(scene.Read(false));
}

// 실패하면 앞서 읽은 값이 그대로다.
TEST(SkeletalMeshBakePose_Rejects) {
    PoseScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.assets.AddClip(ClipSeed, scene.skeleton, 1, Vec3(3.0f, 0.0f, 0.0f)));
    REQUIRE(BakeLod(scene.scene, 1, 1, ClipSeed));
    REQUIRE(scene.Read());
    const auto setClip = [&](uint64 seed, StringView path) noexcept {
        return scene.scene.Edit([&](SkeletalMesh& value) noexcept {
            return value.sourceLods[1].bakePose.TryAssign(MeshId(seed), path).IsOk();
        });
    };
    const auto fails = [&](AssetDiagnosticCode code, ErrorCode error, AssetId related,
                           bool open = true) noexcept {
        auto read = scene.Read(open);
        return !read && read.Error() == error && scene.failure.code == code &&
               scene.failure.error == error && scene.failure.asset == scene.scene.asset &&
               scene.failure.related == related && scene.Moves(1, 1, Vec3d(3.0, 0.0, 0.0));
    };
    CHECK(fails(AssetDiagnosticCode::None, ErrorCode::InvalidArgument, {}, false));
    REQUIRE(setClip(AbsentSeed, ""));
    CHECK(fails(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, MeshId(AbsentSeed)));
    REQUIRE(setClip(ClipSeed, "NoSuchObject"));
    CHECK(fails(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, MeshId(ClipSeed)));
    REQUIRE(setClip(SkeletonSeed, ""));
    CHECK(fails(AssetDiagnosticCode::MissingDependency, ErrorCode::TypeMismatch,
                MeshId(SkeletonSeed)));
    // 메시의 본 계층이 잘못되었다.
    REQUIRE(setClip(ClipSeed, ""));
    REQUIRE(scene.scene.Edit([](SkeletalMesh& value) noexcept {
        value.bones.bones[2].parentIndex = 3;
        return true;
    }));
    auto read = scene.Read();
    CHECK(!read && scene.failure.code == AssetDiagnosticCode::InvalidSkeletonData);
}

} // namespace skeletal_mesh_bake_pose_tests_file
