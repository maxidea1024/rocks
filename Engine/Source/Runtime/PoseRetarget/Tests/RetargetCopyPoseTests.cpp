#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/CopySourcePoseStep.h"
#include "RetargetBoneScene.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 이름이 같은 본에 원본의 pose를 복사하는 step이다(Docs/Design/PoseRetarget 4.3절).
namespace rocks::retarget_copy_pose_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

struct CopyScene : BoneScene {
    explicit CopyScene(uint64 seed, const BodyShape& from = {}, const BodyShape& to = {}) noexcept
        : BoneScene(seed, from, to), settings(allocator) {
    }

    bool BindCopy() noexcept {
        AddBoneStep(CopySourcePoseStep::Make(settings, allocator));
        return BindBones();
    }

    void Exclude(StringView bone) noexcept {
        ready = ready && settings.excludedBones.TryPushBack(Intern(bone)).IsOk();
    }

    int32 SourceOf(Name name) const noexcept {
        for (uint32 bone = 0; bone < source.Count(); ++bone) {
            if (source.boneNames[bone] == name) {
                return static_cast<int32>(bone);
            }
        }

        return -1;
    }

    // 위쪽(자신도)에 이름이 name인 본이 있는지다.
    bool IsUnder(uint32 bone, Name name) const noexcept {
        for (int32 above = static_cast<int32>(bone); above >= 0;
             above = target.parents[static_cast<usize>(above)]) {
            if (target.boneNames[static_cast<usize>(above)] == name) {
                return true;
            }
        }

        return false;
    }

    // 옮길 본은 이름이 같은 본이 원본에 있는 가장 가까운 조상에서 본 변환이 원본과 같다. 나머지는
    // 부모에서 본 변환이 그대로다.
    Array<Transform3d> Expected() noexcept {
        const Array<Transform3d> now = SourceNow();
        Array<Transform3d> made(allocator);
        for (uint32 bone = 0; bone < target.Count(); ++bone) {
            const int32 parent = target.parents[bone];
            const auto of = [](Span<const Transform3d> pose, int32 index) noexcept {
                return index < 0 ? Transform3d::Identity() : pose[static_cast<usize>(index)];
            };
            Transform3d own = before[bone].RelativeToDiscardShear(of(before.View(), parent));
            bool copies = settings.startBone == Name{} || IsUnder(bone, settings.startBone);
            for (const Name name : settings.excludedBones) {
                copies = copies && !IsUnder(bone, name);
            }

            const int32 from = SourceOf(target.boneNames[bone]);
            if (copies && from >= 0) {
                int32 anchor = parent;
                while (anchor >= 0 && SourceOf(target.boneNames[static_cast<usize>(anchor)]) < 0) {
                    anchor = target.parents[static_cast<usize>(anchor)];
                }

                const int32 sourceAnchor =
                    anchor < 0 ? -1 : SourceOf(target.boneNames[static_cast<usize>(anchor)]);
                own = of(now.View(), from).RelativeToDiscardShear(of(now.View(), sourceAnchor));
                ready = ready && made.TryPushBack(Transform3d::MultiplyDiscardShear(
                                                      own, of(made.View(), anchor)))
                                     .IsOk();
                continue;
            }

            ready =
                ready &&
                made.TryPushBack(Transform3d::MultiplyDiscardShear(own, of(made.View(), parent)))
                    .IsOk();
        }

        return made;
    }

    CopySourcePoseSettings settings;
};

} // namespace

// 뼈대가 같으면 원본의 pose가 그대로 나온다.
TEST(RetargetCopyPose_CopiesTheSamePose) {
    RetargetScene scene;
    RandomStream random(1000);
    RandomStream same = random;
    FillBody(scene.source, {.axes = &random});
    FillBody(scene.target, {.axes = &same});
    AddBodyChains(scene, {}, {});
    const CopySourcePoseSettings settings(scene.allocator);
    auto step = CopySourcePoseStep::Make(settings, scene.allocator);
    REQUIRE(step.IsOk());
    scene.AddStep(Move(step.Value()));
    REQUIRE(scene.Bind());
    CHECK(scene.binding->Issues().IsEmpty());
    for (uint32 frame = 0; frame < 10; ++frame) {
        scene.source.ResetPose();
        PoseBody(scene.source, random, 2.0, 30.0);
        scene.source.pose[0].translation = Vec3(5, 6, 7);
        scene.source.pose[4].translation *= 1.4f;
        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        CHECK(NearPose(scene.source.ComponentOf(scene.source.pose.View()).View(),
                       scene.result.View(), 1.0e-3, 1.0e-4));
    }
}

// 척추와 목의 본의 수가 다르고 비틀림 본이 한쪽에만 있다. 시작 본과 뺀 본도 바꿔 본다.
TEST(RetargetCopyPose_CopiesWhatTheMeshesShare) {
    constexpr StringView Starts[] = {"", "pelvis", "spine_1", "upperarm_l", "root"};
    for (uint64 round = 0; round < 60; ++round) {
        BodyShape from;
        BodyShape to;
        from.spineBones = 2 + static_cast<uint32>(round % 4);
        to.spineBones = 2 + static_cast<uint32>(round / 4 % 4);
        from.neckBones = static_cast<uint32>(round % 3);
        to.neckBones = static_cast<uint32>(round / 3 % 3);
        from.hasTwist = round % 2 == 0;
        to.hasTwist = round % 5 < 2;
        CopyScene scene(10000 + round, from, to);
        // 대상에만 있는 가지와, 뿌리가 다른 본이다.
        const int32 hand = static_cast<int32>(scene.target.Find("hand_r"));
        const uint32 grip = scene.target.Add("grip", hand, Vec3(3, 0, 1));
        (void)scene.target.Add("blade", static_cast<int32>(grip), Vec3(0, 20, 0));
        for (TestSkeleton* const skeleton : {&scene.source, &scene.target}) {
            (void)skeleton->Add("prop", -1, Vec3(0, skeleton == &scene.source ? 40.0f : 70.0f, 0));
        }

        // 대상에서만 받침이 있다. 둘 다 가진 조상이 없다.
        const uint32 stand = scene.target.Add("stand", -1, Vec3(30, 0, 0));
        (void)scene.target.Add("flag", static_cast<int32>(stand), Vec3(0, 0, 50));
        (void)scene.source.Add("flag", -1, Vec3(-20, 5, 60));
        const StringView start = Starts[round % 5];
        scene.settings.startBone = start.IsEmpty() ? Name{} : scene.Intern(start);
        if (round % 2 == 1) {
            scene.Exclude("lowerarm_l");
            scene.Exclude("thigh_r");
        }

        REQUIRE(scene.BindCopy());
        CHECK(scene.binding->Issues().IsEmpty());
        scene.PoseSource();
        CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
        CHECK(NearPose(scene.Expected().View(), scene.result.View(), 3.0e-3, 2.0e-4));
        CHECK(scene.ready);
    }
}

// 크기는 대상의 것이다.
TEST(RetargetCopyPose_KeepsTheTargetScale) {
    CopyScene scene(1001);
    scene.target.reference[scene.target.Find("finger_l")].scale = Vec3(2, 3, 4);
    REQUIRE(scene.BindCopy());
    scene.PoseSource();
    (void)scene.RunBones();
    CHECK(ik_test::NearPoint(Vec3d(2, 3, 4), scene.After("finger_l").scale, 1.0e-4));
}

TEST(RetargetCopyPose_SkipsBonesTheLodLeavesOut) {
    // 앞의 프레임이 남긴 값에 기대지 않게, 모두 계산한 장면과 따로 돌린다.
    CopyScene full(1002);
    CopyScene scene(1002);
    for (CopyScene* const one : {&full, &scene}) {
        REQUIRE(one->BindCopy());
        one->PoseSource();
    }

    (void)full.RunBones();
    const Span<const Transform3d> whole = full.result.View();
    const StringView gone[] = {"lowerarm_l", "foot_r"};
    CHECK(scene.RunBones(gone).rejectedStep == RetargetResult::None);
    for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
        if (scene.IsUnder(bone, scene.Intern("lowerarm_l")) ||
            scene.IsUnder(bone, scene.Intern("foot_r"))) {
            continue;
        }

        CHECK(ik_test::NearPoint(whole[bone].translation, scene.result[bone].translation, 1.0e-3));
        CHECK(ik_test::NearRotation(whole[bone].rotation, scene.result[bone].rotation, 1.0e-4));
    }
}

// 가상 본은 원본에 같은 이름이 있어도 옮기지 않는다.
TEST(RetargetCopyPose_LeavesVirtualBones) {
    CopyScene scene(1008);
    for (TestSkeleton* const skeleton : {&scene.source, &scene.target}) {
        (void)skeleton->AddVirtual("VB grip", static_cast<int32>(skeleton->Find("hand_l")));
    }

    REQUIRE(scene.BindCopy());
    CHECK(scene.binding->Issues().IsEmpty());
    scene.PoseSource();
    scene.source.pose[scene.source.Find("VB grip")].translation = Vec3(0, 30, 0);
    CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
    CHECK(scene.FollowsParent("VB grip"));
    CHECK(!scene.IsStill("hand_l"));
}

TEST(RetargetCopyPose_ReportsWhatItCannotUse) {
    CopyScene missing(1003);
    missing.settings.startBone = missing.Intern("tail");
    REQUIRE(missing.BindCopy());
    CHECK(missing.CountIssues(Issue::MissingBone, "tail") == 1);
    CHECK(missing.binding->Issues().Size() == 1);
    CHECK(missing.binding->Issues()[0].isResting);

    // 뺄 본이 없으면 그것만 알린다.
    CopyScene partial(1004);
    partial.Exclude("tail");
    REQUIRE(partial.BindCopy());
    CHECK(partial.CountIssues(Issue::MissingBone, "tail") == 1);
    CHECK(!partial.binding->Issues()[0].isResting);
    partial.PoseSource();
    (void)partial.RunBones();
    CHECK(!partial.IsStill("hand_l"));

    CopyScene alone(1005);
    const int32 hand = static_cast<int32>(alone.target.Find("hand_r"));
    (void)alone.target.Add("grip", hand, Vec3(3, 0, 1));
    alone.settings.startBone = alone.Intern("grip");
    REQUIRE(alone.BindCopy());
    CHECK(alone.CountIssues(Issue::NoSharedBones, "grip") == 1);
    CHECK(alone.binding->Issues()[0].isResting);

    // 모두 빼도 할 일이 없다.
    CopyScene none(1006);
    none.Exclude("root");
    REQUIRE(none.BindCopy());
    CHECK(none.CountIssues(Issue::NoSharedBones, "") == 1);
}

TEST(RetargetCopyPose_FailsWithoutMemory) {
    CopyScene scene(1007);
    scene.Exclude("hand_l");
    const auto make = [&](Allocator& allocator) noexcept {
        return CopySourcePoseStep::Make(scene.settings, allocator).Error();
    };
    test::NFailAllocator counted(scene.allocator);
    CHECK(make(counted) == ErrorCode::None);
    CHECK(counted.Attempts() == 2);
    for (uint64 attempt = 1; attempt <= 2; ++attempt) {
        test::NFailAllocator failing(scene.allocator);
        failing.FailOnAttempt(attempt);
        CHECK(make(failing) == ErrorCode::OutOfMemory);
    }
}

} // namespace rocks::retarget_copy_pose_tests_file
