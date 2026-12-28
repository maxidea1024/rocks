#include "ClipRetargetScene.h"

#include <Animation/AnimationClip.h>
#include <Base/InitializerList.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <TestSupport/Test.h>

// 가산 클립의 계산과, 빼도 되는 본의 시험이다(Docs/Design/PoseRetarget 6.2절).
namespace rocks::test {
namespace clip_retarget_additive_tests_file {

using namespace clip_retarget_test;
using namespace retarget_test;

constexpr uint64 Seed = 0x41444449;
constexpr double PoseAngle = 0.6;
constexpr double PoseDistance = 12.0;
constexpr float PositionTolerance = 5.0e-3f;
constexpr float RotationTolerance = 1.0e-6f;
constexpr float ScaleTolerance = 2.0e-5f;

bool NearLocal(const Transform3f& left, const Transform3f& right) noexcept {
    return (left.translation - right.translation).GetAbs().MaxComponent() <= PositionTolerance &&
           math::Abs(Dot(left.rotation, right.rotation)) >= 1.0f - RotationTolerance &&
           (left.scale - right.scale).GetAbs().MaxComponent() <= ScaleTolerance;
}

// 다른 본의 수다.
usize CountMoved(Span<const Transform3f> left, Span<const Transform3f> right) noexcept {
    usize count = 0;
    for (usize bone = 0; bone < left.Size(); ++bone) {
        count += NearLocal(left[bone], right[bone]) ? 0 : 1;
    }

    return count;
}

// 원본은 T자이고, 대상은 팔을 내린 절반 크기의 사람이다. 대상 메시는 뼈대보다 작다.
struct AdditiveScene {
    explicit AdditiveScene(bool isSameBody = false) noexcept : scene(body) {
        const BodyShape source;
        const BodyShape target = isSameBody ? source : BodyShape{.size = 0.5f, .armDrop = 0.7};
        FillBody(body.source, source);
        FillBody(body.target, target);
        AddBodyChains(body, source, target);
        body.AddPelvis();
        body.AddChains();
        scene.FillMeshes();
        if (scene.ready && !isSameBody) {
            for (Transform& reference : scene.targetMesh.skeleton.bones.referencePose) {
                reference.translation *= 1.25;
            }
        }

        scene.Build(body.retarget);
    }

    // 가산의 계산이 보는 pose다. 트랙이 없는 본은 대상 뼈대의 기준이다.
    Array<Transform3f> AdditiveLocal(const RetargetedClip& clip, uint32 key) noexcept {
        return scene.TargetLocal(clip, key, scene.rig->Target().SkeletonReferenceLocal());
    }

    void AddRandomKeys(uint32 count) noexcept {
        RandomStream random(Seed);
        for (uint32 key = 0; key < count; ++key) {
            body.source.ResetPose();
            PoseBody(body.source, random, PoseAngle, PoseDistance);
            scene.AddKey();
        }
    }

    RetargetScene body;
    ClipRetargetScene scene;
};

} // namespace clip_retarget_additive_tests_file

// 뼈대의 기준과 차이가 없는 가산 클립은 자세와 비율이 다른 몸에서도 차이가 없다.
TEST(RetargetClip_KeepsAStillReferenceAdditiveStill) {
    using namespace clip_retarget_additive_tests_file;
    for (const AdditiveType type : {AdditiveType::LocalSpace, AdditiveType::MeshSpaceRotation}) {
        AdditiveScene still;
        ClipRetargetScene& scene = still.scene;
        scene.AddKey();
        scene.AddKey();
        scene.additiveType = type;
        scene.additiveBasePose = AdditiveBasePose::RefPose;
        const RetargetedClip every = scene.Retarget(false);
        const RetargetedClip moved = scene.Retarget(true);
        REQUIRE(scene.ready);
        const Span<const Transform3f> reference = scene.rig->Target().SkeletonReferenceLocal();
        CHECK(every.source.tracks.Size() == still.body.target.Count());
        CHECK(CountMoved(still.AdditiveLocal(every, 1).View(), reference) == 0);
        CHECK(moved.source.tracks.IsEmpty());

        // 기준이 클립이면 옮긴 pose를 그대로 적는다. 몸이 다르므로 뼈대의 기준과 다르다.
        scene.additiveBasePose = AdditiveBasePose::Frame;
        const RetargetedClip plain = scene.Retarget(false);
        REQUIRE(scene.ready);
        CHECK(CountMoved(still.AdditiveLocal(plain, 1).View(), reference) != 0);
    }
}

// 같은 몸으로 옮기면 뼈대의 기준과의 차이가 원본과 같다.
TEST(RetargetClip_KeepsTheDifferenceFromTheReference) {
    using namespace clip_retarget_additive_tests_file;
    constexpr uint32 Keys = 6;
    for (const AdditiveType type : {AdditiveType::LocalSpace, AdditiveType::MeshSpaceRotation}) {
        AdditiveScene same(true);
        ClipRetargetScene& scene = same.scene;
        // 사슬에 없는 목과 손가락은 옮기지 않으므로 돌리지 않는다.
        const uint32 forearm = same.body.source.Find("lowerarm_l");
        const uint32 pelvis = same.body.source.Find("pelvis");
        for (uint32 key = 0; key < Keys; ++key) {
            scene.AddKey();
            same.body.source.Turn(forearm, Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.2));
            same.body.source.pose[pelvis].translation.z -= 2.0f;
        }

        scene.additiveType = type;
        scene.additiveBasePose = AdditiveBasePose::RefPose;
        const RetargetedClip clip = scene.Retarget(true);
        REQUIRE(scene.ready);
        CHECK(clip.source.tracks.Size() == 2);
        const uint32 bones = same.body.source.Count();
        for (uint32 key = 0; key < Keys; ++key) {
            CHECK(CountMoved(same.AdditiveLocal(clip, key).View(),
                             scene.poses.View().Slice(key * bones, bones)) == 0);
        }
    }
}

// 비율이 뼈대와 다른 메시에서도, 본을 뺀 클립을 튼 것이 빼지 않은 것과 같다.
TEST(RetargetClip_LeavesOutOnlyWhatEveryUseFillsIn) {
    using namespace clip_retarget_additive_tests_file;
    constexpr uint32 Keys = 3;
    struct Use {
        AdditiveType type;
        AdditiveBasePose base;
    };

    const Use uses[] = {{AdditiveType::None, AdditiveBasePose::None},
                        {AdditiveType::LocalSpace, AdditiveBasePose::Frame},
                        {AdditiveType::MeshSpaceRotation, AdditiveBasePose::LocalFrame},
                        {AdditiveType::LocalSpace, AdditiveBasePose::RefPose},
                        {AdditiveType::MeshSpaceRotation, AdditiveBasePose::RefPose}};
    for (const Use& use : uses) {
        AdditiveScene other;
        ClipRetargetScene& scene = other.scene;
        const uint32 forearm = other.body.source.Find("lowerarm_l");
        for (uint32 key = 0; key < Keys; ++key) {
            scene.AddKey();
            other.body.source.Turn(forearm, Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.2));
        }

        scene.additiveType = use.type;
        scene.additiveBasePose = use.base;
        const RetargetedClip every = scene.Retarget(false);
        const RetargetedClip moved = scene.Retarget(true);
        REQUIRE(scene.ready);
        CHECK(moved.source.tracks.Size() < every.source.tracks.Size());
        CHECK(!moved.source.tracks.IsEmpty());
        for (uint32 key = 0; key < Keys; ++key) {
            CHECK(CountMoved(other.AdditiveLocal(every, key).View(),
                             other.AdditiveLocal(moved, key).View()) == 0);
            if (use.type == AdditiveType::None) {
                CHECK(CountMoved(scene.TargetLocal(every, key).View(),
                                 scene.TargetLocal(moved, key).View()) == 0);
            }
        }
    }
}

// 같은 몸에서는 어떤 pose에서나 가산으로 옮긴 트랙이 보통 클립으로 옮긴 것과 같다.
TEST(RetargetClip_KeepsRandomReferenceAdditivesOnTheSameBody) {
    using namespace clip_retarget_additive_tests_file;
    constexpr uint32 Keys = 8;
    for (const AdditiveType type : {AdditiveType::LocalSpace, AdditiveType::MeshSpaceRotation}) {
        AdditiveScene same(true);
        ClipRetargetScene& scene = same.scene;
        same.AddRandomKeys(Keys);
        const RetargetedClip plain = scene.Retarget();
        scene.additiveType = type;
        scene.additiveBasePose = AdditiveBasePose::RefPose;
        const RetargetedClip additive = scene.Retarget();
        REQUIRE(scene.ready);
        for (uint32 key = 0; key < Keys; ++key) {
            CHECK(CountMoved(same.AdditiveLocal(plain, key).View(),
                             same.AdditiveLocal(additive, key).View()) == 0);
        }
    }
}

// 이동 트랙을 쓰지 않는 본이 옮겨 가면 알린다. 가만히 있으면 알리지 않는다.
TEST(RetargetClip_ReportsTheLostTranslation) {
    using namespace clip_retarget_additive_tests_file;
    for (const bool isIgnored : {false, true}) {
        for (const float height : {0.0f, 0.05f, 10.0f}) {
            RetargetScene body;
            const BodyShape shape;
            FillBody(body.source, shape);
            FillBody(body.target, shape);
            AddBodyChains(body, shape, shape);
            body.AddPelvis();
            ClipRetargetScene scene(body);
            scene.FillMeshes();
            REQUIRE(scene.ready);
            if (isIgnored) {
                for (BoneTranslationRetarget& mode : scene.targetMesh.skeleton.retargetModes) {
                    mode = BoneTranslationRetarget::Skeleton;
                }
            }

            scene.Build(body.retarget);
            scene.AddKey();
            body.source.pose[body.source.Find("pelvis")].translation.z += height;
            scene.AddKey();
            const RetargetedClip clip = scene.Retarget(true);
            REQUIRE(scene.ready);
            const bool isLost = isIgnored && height > 1.0f;
            CHECK(clip.lostTranslation == (isLost ? body.Intern("pelvis") : Name{}));
        }
    }
}

} // namespace rocks::test
