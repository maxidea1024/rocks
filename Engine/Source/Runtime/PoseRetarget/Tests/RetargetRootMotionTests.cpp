#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/RootMotionStep.h"
#include "RetargetBoneScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 대상의 루트를 정하는 step이다(Docs/Design/PoseRetarget 4.4절).
namespace rocks::retarget_root_motion_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();

// 루트 아래에 골반 말고도 사슬(tail)과 사슬이 아닌 본(ik_root, ik_hand)이 있다.
struct RootScene : BoneScene {
    explicit RootScene(uint64 seed) noexcept : BoneScene(seed) {
        for (TestSkeleton* const skeleton : {&source, &target}) {
            skeleton->reference[0] = Transform3f(
                Quat(Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 3.0 * random.NextDouble01())),
                Vec3(ik_test::RandomVector(random, 8.0)), Vec3::One());
            const uint32 tail = skeleton->Add("tail_0", 0, Vec3(-10, 0, 80));
            (void)skeleton->Add("tail_1", static_cast<int32>(tail), Vec3(-15, 2, -5));
            const uint32 ik = skeleton->Add("ik_root", 0, Vec3(1, 2, 3));
            (void)skeleton->Add("ik_hand", static_cast<int32>(ik), Vec3(30, 0, 90));
        }

        for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
            AddChain(side, "tail", "tail_0", "tail_1");
        }

        Map("tail", "tail");
    }

    bool BindRoot() noexcept {
        AddBoneStep(RootMotionStep::Make(settings, allocator));
        return BindBones();
    }

    void PoseRoot() noexcept {
        PoseSource();
        source.pose[0].translation += Vec3(ik_test::RandomVector(random, 60.0));
        source.Turn(0, ik_test::RandomRotation(random));
    }

    // 4.4절의 식을 그대로 쓴 것이다.
    Transform3d Expected() noexcept {
        const Transform3d rootRest = binding->Target().PoseComponent(target.Find("root"));
        const Transform3d sourceRest = binding->Source().PoseComponent(source.Find("root"));
        const Transform3d pelvisRest = binding->Target().PoseComponent(target.Find("pelvis"));
        const Transform3d sourceRoot = SourceNow()[source.Find("root")];
        const Transform3d pelvis = Before("pelvis");
        const Vec3d scale = binding->PelvisScale();
        Vec3d position;
        Quatd rotation;
        if (settings.motion == RootMotionSource::CopySourceRoot) {
            position =
                rootRest.translation + (sourceRoot.translation - sourceRest.translation) * scale;
            rotation = sourceRoot.rotation * sourceRest.rotation.Conjugate() * rootRest.rotation;
        } else {
            const Quatd turn = settings.turnsWithPelvis
                                   ? pelvis.rotation * pelvisRest.rotation.Conjugate()
                                   : Quatd::Identity();
            position = pelvis.translation;
            if (settings.keepsPelvisOffset) {
                position += turn.RotateVector(rootRest.translation - pelvisRest.translation);
            }

            rotation = turn * rootRest.rotation;
            position.z = rootRest.translation.z +
                         (sourceRoot.translation.z - sourceRest.translation.z) * scale.z;
        }

        if (settings.height == RootHeightSource::Ground) {
            position.z = 0.0;
        }

        return Transform3d(settings.globalRotationOffset * rotation,
                           settings.globalRotationOffset.RotateVector(position) +
                               Vec3d(settings.globalOffset),
                           Vec3d::One());
    }

    RootMotionStepSettings settings;
};

} // namespace

TEST(RetargetRootMotion_PlacesTheRoot) {
    uint32 scaled = 0;
    for (uint32 round = 0; round < 96; ++round) {
        RootScene scene(13000 + round);
        RootMotionStepSettings& settings = scene.settings;
        settings.motion = round % 2 == 0 ? RootMotionSource::CopySourceRoot
                                         : RootMotionSource::FollowTargetPelvis;
        settings.height =
            round / 2 % 2 == 0 ? RootHeightSource::CopySource : RootHeightSource::Ground;
        settings.turnsWithPelvis = round / 4 % 2 == 0;
        settings.keepsPelvisOffset = round / 8 % 2 == 0;
        settings.movesOtherChildren = round / 16 % 2 == 0;
        if (round % 3 != 0) {
            settings.globalOffset = Vec3(ik_test::RandomVector(scene.random, 20.0));
            settings.globalRotationOffset = ik_test::RandomRotation(scene.random);
        }

        if (round % 5 == 0) {
            scene.TurnRetargetPoses();
        }

        REQUIRE(scene.BindRoot());
        CHECK(scene.binding->Issues().IsEmpty());
        CHECK(scene.binding->Steps().Size() == 4);
        scene.PoseRoot();
        CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
        const Transform3d expected = scene.Expected();
        CHECK(ik_test::NearPoint(expected.translation, scene.After("root").translation, 2.0e-3));
        CHECK(ik_test::NearRotation(expected.rotation, scene.After("root").rotation, 1.0e-4));
        // 골반과 사슬은 제자리다.
        for (const StringView still : {"pelvis", "hand_l", "toe_r", "head", "tail_0", "tail_1"}) {
            CHECK(scene.IsStill(still));
        }

        CHECK(scene.FollowsParent("ik_hand"));
        CHECK(scene.settings.movesOtherChildren ? scene.FollowsParent("ik_root")
                                                : scene.IsStill("ik_root"));
        scaled += Distance(scene.binding->PelvisScale(), Vec3d::One()) > 0.1 ? 1 : 0;
    }

    CHECK(scaled > 40);
}

// 같은 메시면 원본의 루트가 그대로 나온다.
TEST(RetargetRootMotion_KeepsTheRootOfTheSameMesh) {
    RetargetScene scene;
    FillBody(scene.source, {});
    FillBody(scene.target, {});
    AddBodyChains(scene, {}, {});
    scene.AddPelvis();
    scene.AddChains();
    auto step = RootMotionStep::Make({}, scene.allocator);
    REQUIRE(step.IsOk());
    scene.AddStep(Move(step.Value()));
    REQUIRE(scene.Bind());
    RandomStream random(1400);
    PoseBody(scene.source, random, 0.8, 20.0);
    scene.source.pose[0].translation = Vec3(50, -20, 10);
    scene.source.Turn(0, ik_test::RandomRotation(random));
    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    // 사슬에 없는 본은 옮기지 않으므로 루트와 골반만 견준다.
    const Array<Transform3d> wanted = scene.source.ComponentOf(scene.source.pose.View());
    for (const StringView bone : {"root", "pelvis"}) {
        const uint32 index = scene.source.Find(bone);
        CHECK(
            ik_test::NearPoint(wanted[index].translation, scene.result[index].translation, 2.0e-3));
        CHECK(ik_test::NearRotation(wanted[index].rotation, scene.result[index].rotation, 1.0e-4));
    }
}

// 골반을 적지 않아도 사슬의 시작 본은 제자리에 둔다. 이름을 적으면 rig의 것보다 이긴다.
TEST(RetargetRootMotion_HoldsTheChainsWithoutAPelvis) {
    RootScene scene(1401);
    scene.Rig(RetargetSide::Target).pelvisBone = {};
    scene.Rig(RetargetSide::Target).rootBone = scene.Intern("nothing");
    scene.settings.targetRoot = scene.Intern("root");
    scene.Rig(RetargetSide::Source).rootBone = scene.Intern("nothing");
    scene.settings.sourceRoot = scene.Intern("root");
    REQUIRE(scene.BindRoot());
    // 골반 step만 알린다.
    CHECK(scene.binding->Issues().Size() == 1);
    CHECK(scene.binding->Issues()[0].step == 0);
    scene.PoseRoot();
    CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
    for (const StringView still : {"spine_0", "thigh_l", "thigh_r", "hand_l", "tail_0"}) {
        CHECK(scene.IsStill(still));
    }

    CHECK(scene.FollowsParent("pelvis"));
    CHECK(!scene.IsStill("pelvis"));

    // 다른 본을 골반으로 삼는다.
    RootScene named(1401);
    named.settings.motion = RootMotionSource::FollowTargetPelvis;
    named.settings.keepsPelvisOffset = false;
    named.settings.targetPelvis = named.Intern("ik_hand");
    REQUIRE(named.BindRoot());
    named.PoseRoot();
    (void)named.RunBones();
    CHECK(math::Abs(named.Before("ik_hand").translation.x - named.After("root").translation.x) <
          1.0e-3);
    CHECK(named.IsStill("ik_hand"));
}

// 루트가 사슬의 본이거나 골반이면 모든 자손이 루트를 따라간다.
TEST(RetargetRootMotion_CarriesEverythingWhenTheRootIsRetargeted) {
    RootScene scene(1402);
    scene.settings.targetPelvis = scene.Intern("root");
    scene.settings.globalOffset = Vec3(0, 0, 10);
    REQUIRE(scene.BindRoot());
    scene.PoseRoot();
    CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
    for (const StringView bone : {"pelvis", "tail_0", "ik_root", "hand_l"}) {
        CHECK(scene.FollowsParent(bone));
        CHECK(!scene.IsStill(bone));
    }
}

TEST(RetargetRootMotion_SkipsBonesTheLodLeavesOut) {
    RootScene scene(1403);
    scene.settings.motion = RootMotionSource::FollowTargetPelvis;
    REQUIRE(scene.BindRoot());
    scene.PoseRoot();
    const StringView tail = "tail_0";
    CHECK(scene.RunBones({&tail, 1}).rejectedStep == RetargetResult::None);
    CHECK(
        ik_test::NearPoint(scene.Expected().translation, scene.After("root").translation, 2.0e-3));
    CHECK(scene.IsStill("hand_l"));
    // 볼 골반이 없으면 쉰다.
    const StringView pelvis = "pelvis";
    CHECK(scene.RunBones({&pelvis, 1}).rejectedStep == RetargetResult::None);
    CHECK(ik_test::NearPoint(scene.binding->Target().PoseComponent(0).translation,
                             scene.After("root").translation, 1.0e-3));
    const StringView root = "root";
    CHECK(scene.RunBones({&root, 1}).rejectedStep == RetargetResult::None);
}

TEST(RetargetRootMotion_ReportsWhatItCannotUse) {
    struct Case {
        StringView sourceRoot;
        StringView targetRoot;
        StringView targetPelvis;
        RootMotionSource motion = RootMotionSource::CopySourceRoot;
        RootHeightSource height = RootHeightSource::Ground;
        uint32 issues = 0;
        bool rests = false;
    };
    using enum RootMotionSource;
    using enum RootHeightSource;
    const Case cases[] = {
        {"wing", "root", "pelvis", CopySourceRoot, Ground, 1, true},
        {"wing", "horn", "pelvis", CopySourceRoot, Ground, 2, true},
        {"root", "root", "wing", CopySourceRoot, Ground, 1, false},
        {"root", "root", "wing", FollowTargetPelvis, Ground, 1, true},
        {"wing", "root", "pelvis", FollowTargetPelvis, CopySource, 1, true},
        // 원본을 보지 않으면 원본의 루트를 찾지 않는다.
        {"wing", "root", "pelvis", FollowTargetPelvis, Ground, 0, false},
        {"root", "VB grip", "pelvis", CopySourceRoot, Ground, 1, true},
    };
    for (const Case& one : cases) {
        RootScene scene(1404);
        (void)scene.target.AddVirtual("VB grip", 0);
        scene.settings.sourceRoot = scene.Intern(one.sourceRoot);
        scene.settings.targetRoot = scene.Intern(one.targetRoot);
        scene.settings.targetPelvis = scene.Intern(one.targetPelvis);
        scene.settings.motion = one.motion;
        scene.settings.height = one.height;
        REQUIRE(scene.BindRoot());
        CHECK(scene.binding->Issues().Size() == one.issues);
        CHECK(scene.binding->Steps().Size() == (one.rests ? 3u : 4u));
        for (const RetargetBindIssue& issue : scene.binding->Issues()) {
            CHECK(issue.isResting == one.rests);
        }

        scene.PoseRoot();
        CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
    }

    for (const bool isOffset : {false, true}) {
        RootScene scene(1405);
        if (isOffset) {
            scene.settings.globalOffset = Vec3(0, 0, NotANumber);
        } else {
            scene.settings.globalRotationOffset = Quatd(0, 0, 0, 0);
        }

        REQUIRE(scene.BindRoot());
        CHECK(scene.CountIssues(Issue::InvalidSetting, "") == 1);
        CHECK(scene.binding->Steps().Size() == 3);
    }

    // rig의 골반이 가상 본이면 골반 step이 이미 알렸다. 그 본은 옮기지 못하므로 두지 않는다.
    RootScene grip(1406);
    (void)grip.target.AddVirtual("VB grip", 0);
    grip.Rig(RetargetSide::Target).pelvisBone = grip.Intern("VB grip");
    REQUIRE(grip.BindRoot());
    CHECK(grip.binding->Issues().Size() == 1);
    CHECK(grip.binding->Issues()[0].step == 0);
    grip.PoseRoot();
    CHECK(grip.RunBones().rejectedStep == RetargetResult::None);
    CHECK(grip.IsStill("hand_l"));
}

TEST(RetargetRootMotion_FailsWithoutMemory) {
    RootScene scene(1407);
    const auto make = [&](Allocator& allocator) noexcept {
        return RootMotionStep::Make(scene.settings, allocator).Error();
    };
    test::NFailAllocator failing(scene.allocator);
    failing.FailOnAttempt(1);
    CHECK(make(failing) == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    CHECK(make(failing) == ErrorCode::None);
    CHECK(failing.Attempts() == 1);
}

} // namespace rocks::retarget_root_motion_tests_file
