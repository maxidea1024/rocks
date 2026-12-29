#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/AdditivePoseStep.h"
#include "RetargetBoneScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 적어 둔 pose의 차이를 더하는 step이다(Docs/Design/PoseRetarget 4.3절).
namespace rocks::retarget_additive_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
constexpr double Turned = 0.8;

struct AdditiveScene : BoneScene {
    explicit AdditiveScene(uint64 seed) noexcept : BoneScene(seed), pose(allocator) {
        settings.pose = Intern("relaxed");
        pose.name = settings.pose;
    }

    void AddRotation(StringView bone, const Quatd& rotation) noexcept {
        ready = ready && pose.rotations.TryPushBack({Intern(bone), rotation}).IsOk();
    }

    bool BindPose() noexcept {
        AddBoneStep(AdditivePoseStep::Make(settings, pose, allocator));
        return BindBones();
    }

    AdditivePoseSettings settings;
    RetargetPose pose;
};

Vec3d AxisOf(usize index) noexcept {
    return index == 0 ? Vec3d::UnitX() : index == 1 ? Vec3d::UnitY() : Vec3d::UnitZ();
}

} // namespace

// 본마다 부모에서 본 회전 뒤에 적은 회전을 세기만큼 돌리고, 골반은 메시에서 옮긴다. 적은 차례는
// 상관없다.
TEST(RetargetAdditive_AddsThePose) {
    constexpr StringView Bones[] = {"finger_l", "upperarm_l", "spine_1"};
    for (const float alpha : {1.0f, 0.5f, 3.0f}) {
        AdditiveScene scene(1200);
        scene.settings.alpha = alpha;
        scene.pose.pelvisOffset = Vec3(1, -2, 6);
        for (usize index = 0; index < 3; ++index) {
            scene.AddRotation(Bones[index], Quatd::FromUnitAxisAngle(AxisOf(index), Turned));
        }

        REQUIRE(scene.BindPose());
        CHECK(scene.binding->Issues().IsEmpty());
        scene.PoseSource();
        CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
        // 세기는 1을 넘지 않는다. 절반은 각의 절반이다.
        const double weight = alpha == 0.5f ? 0.5 : 1.0;
        Array<Transform3d> expected(scene.allocator);
        for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
            Transform3d own = scene.before[bone];
            if (scene.target.parents[bone] >= 0) {
                const usize parent = static_cast<usize>(scene.target.parents[bone]);
                own = Transform3d::MultiplyDiscardShear(
                    own.RelativeToDiscardShear(scene.before[parent]), expected[parent]);
            }

            if (bone == scene.target.Find("pelvis")) {
                own.translation += Vec3d(1, -2, 6) * weight;
            }

            for (usize index = 0; index < 3; ++index) {
                if (bone == scene.target.Find(Bones[index])) {
                    own.rotation =
                        own.rotation * Quatd::FromUnitAxisAngle(AxisOf(index), Turned * weight);
                }
            }

            REQUIRE(expected.TryPushBack(own).IsOk());
        }

        CHECK(NearPose(expected.View(), scene.result.View(), 3.0e-3, 2.0e-4));
    }
}

// 세기는 회전을 정규화한 선형 보간으로 섞는다. 많이 돌리면 각에 비례하지 않는다.
TEST(RetargetAdditive_BlendsLikeUe) {
    constexpr double Angle = 2.6;
    constexpr double Weight = 0.25;
    AdditiveScene scene(1207);
    scene.settings.alpha = static_cast<float>(Weight);
    scene.AddRotation("hand_l", Quatd::FromUnitAxisAngle(Vec3d::UnitY(), Angle));
    REQUIRE(scene.BindPose());
    scene.PoseSource();
    (void)scene.RunBones();
    const double blended = 2.0 * math::Atan2(Weight * math::Sin(Angle * 0.5),
                                             1.0 - Weight + Weight * math::Cos(Angle * 0.5));
    CHECK(math::Abs(blended - Angle * Weight) > 0.05);
    CHECK(ik_test::NearRotation(scene.Before("hand_l").rotation *
                                    Quatd::FromUnitAxisAngle(Vec3d::UnitY(), blended),
                                scene.After("hand_l").rotation, 1.0e-4));
}

// 한쪽만 있어도 돈다.
TEST(RetargetAdditive_NeedsOnlyOnePart) {
    AdditiveScene pelvis(1201);
    pelvis.pose.pelvisOffset = Vec3(0, 0, 4);
    REQUIRE(pelvis.BindPose());
    pelvis.PoseSource();
    (void)pelvis.RunBones();
    CHECK(ik_test::NearPoint(pelvis.Before("pelvis").translation + Vec3d(0, 0, 4),
                             pelvis.After("pelvis").translation, 1.0e-3));
    CHECK(pelvis.IsStill("root"));
    CHECK(pelvis.FollowsParent("thigh_l"));

    // 같은 본을 두 번 적으면 뒤의 것이다. LOD로 빠진 본은 건너뛴다.
    AdditiveScene bones(1202);
    bones.AddRotation("hand_l", Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 1.0));
    bones.AddRotation("hand_l", Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 2.0));
    REQUIRE(bones.BindPose());
    bones.PoseSource();
    (void)bones.RunBones();
    CHECK(ik_test::NearRotation(bones.Before("hand_l").rotation *
                                    Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), 2.0),
                                bones.After("hand_l").rotation, 1.0e-4));
    CHECK(bones.IsStill("lowerarm_l"));
    const StringView hand = "hand_l";
    CHECK(bones.RunBones({&hand, 1}).rejectedStep == RetargetResult::None);
    CHECK(bones.IsStill("lowerarm_l"));
}

TEST(RetargetAdditive_ReportsWhatItCannotUse) {
    AdditiveScene scene(1203);
    // 없는 본과 가상 본은 알리지 않는다. 0인 회전은 알리고 그 본만 쓰지 않는다.
    (void)scene.target.AddVirtual("VB grip", static_cast<int32>(scene.target.Find("hand_l")));
    scene.pose.pelvisOffset = Vec3(0, NotANumber, 0);
    scene.AddRotation("tail", Quatd::Identity());
    scene.AddRotation("VB grip", Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 1.0));
    scene.AddRotation("hand_l", Quatd(0, 0, 0, 0));
    scene.AddRotation("hand_r", Quatd::FromUnitAxisAngle(Vec3d::UnitX(), 1.0));
    REQUIRE(scene.BindPose());
    CHECK(scene.CountIssues(Issue::InvalidSetting, "pelvis") == 1);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "hand_l") == 1);
    CHECK(scene.binding->Issues().Size() == 2);
    scene.PoseSource();
    CHECK(scene.RunBones().rejectedStep == RetargetResult::None);
    CHECK(scene.IsStill("pelvis"));
    CHECK(scene.IsStill("hand_l"));
    CHECK(scene.FollowsParent("VB grip"));
    CHECK(!scene.IsStill("hand_r"));

    for (const float alpha : {0.0f, NotANumber}) {
        AdditiveScene off(1204);
        off.settings.alpha = alpha;
        off.pose.pelvisOffset = Vec3(0, 0, 4);
        REQUIRE(off.BindPose());
        CHECK(off.CountIssues(Issue::InvalidSetting, "") == (alpha == 0.0f ? 0u : 1u));
        CHECK(off.binding->Steps().Size() == 3);
    }

    // 더할 것이 없으면 조용히 쉰다.
    AdditiveScene empty(1205);
    REQUIRE(empty.BindPose());
    CHECK(empty.binding->Issues().IsEmpty());
    CHECK(empty.binding->Steps().Size() == 3);
}

TEST(RetargetAdditive_FailsWithoutMemory) {
    AdditiveScene scene(1206);
    scene.AddRotation("hand_l", Quatd::Identity());
    const auto make = [&](Allocator& allocator) noexcept {
        return AdditivePoseStep::Make(scene.settings, scene.pose, allocator).Error();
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

} // namespace rocks::retarget_additive_tests_file
