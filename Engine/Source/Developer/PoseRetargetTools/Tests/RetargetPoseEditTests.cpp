#include "../../../Runtime/PoseRetarget/Tests/RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetTools/RetargetPoseEdit.h>
#include <TestSupport/Test.h>

// 리타깃 pose를 고치는 함수의 시험이다(Docs/Design/PoseRetarget 7.3절).
namespace rocks {
namespace retarget_pose_edit_tests_file {

using retarget_test::RetargetProfileScene;
constexpr RetargetSide Target = RetargetSide::Target;

Quatd Turn(double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), degrees * math::Pi<double> / 180.0);
}

// 회전이 적힌 본이 names와 차례까지 같은지다.
bool HasBones(RetargetProfileScene& scene, Name pose,
              std::initializer_list<StringView> names) noexcept {
    const RetargetPose* const found = FindRetargetPose(scene.Retarget(), Target, pose);
    if (found == nullptr || found->rotations.Size() != names.size()) {
        return false;
    }

    usize index = 0;
    for (const StringView name : names) {
        if (found->rotations[index].bone != scene.Intern(name)) {
            return false;
        }

        ++index;
    }

    return true;
}

} // namespace retarget_pose_edit_tests_file

using namespace retarget_pose_edit_tests_file;

TEST(RetargetPoseEdit_AddsAndSelectsPoses) {
    RetargetProfileScene scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    NamePool& names = scene.body.names;
    auto first = AddRetargetPose(retarget, Target, "APose", names);
    REQUIRE(first);
    CHECK(first.Value() == scene.Intern("APose") && retarget.targetPose == first.Value());
    auto second = AddRetargetPose(retarget, Target, "apose", names);
    REQUIRE(second);
    CHECK(second.Value() == scene.Intern("apose_1") && retarget.targetPose == second.Value());
    CHECK(retarget.targetPoses.Size() == 2 && retarget.sourcePoses.IsEmpty());
    CHECK(retarget.sourcePose.IsNone());

    // 쪽이 다르면 이름이 겹치지 않는다.
    auto source = AddRetargetPose(retarget, RetargetSide::Source, "APose", names);
    REQUIRE(source);
    CHECK(source.Value() == first.Value() && retarget.sourcePose == first.Value());
    CHECK(!AddRetargetPose(retarget, Target, "", names));
    CHECK(retarget.targetPoses.Size() == 2);
}

TEST(RetargetPoseEdit_DuplicatesValues) {
    RetargetProfileScene scene;
    scene.AddPose(Target, "APose", "arm_l", 5.0f);
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    NamePool& names = scene.body.names;
    const Name from = scene.Intern("APose");
    auto made = DuplicateRetargetPose(retarget, Target, from, "APose", names);
    REQUIRE(made);
    const RetargetPose* const original = FindRetargetPose(retarget, Target, from);
    RetargetPose* const copy = FindRetargetPose(retarget, Target, made.Value());
    REQUIRE(original != nullptr && copy != nullptr && original != copy);
    CHECK(made.Value() == scene.Intern("APose_1") && retarget.targetPose == made.Value());
    CHECK(copy->pelvisOffset == original->pelvisOffset);
    REQUIRE(copy->rotations.Size() == 1 && original->rotations.Size() == 1);
    CHECK(copy->rotations[0].bone == original->rotations[0].bone);
    CHECK(copy->rotations[0].rotation == original->rotations[0].rotation);

    // 사본을 고쳐도 처음 것은 그대로다.
    copy->rotations.Clear();
    CHECK(original->rotations.Size() == 1);

    // 기준 pose의 사본은 빈 pose다.
    auto empty = DuplicateRetargetPose(retarget, Target, Name{}, "Empty", names);
    REQUIRE(empty);
    CHECK(HasBones(scene, empty.Value(), {}));
    auto missing = DuplicateRetargetPose(retarget, Target, scene.Intern("Missing"), "New", names);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(retarget.targetPoses.Size() == 3 && retarget.targetPose == empty.Value());
}

// 기준 pose를 고른 채 고치면 pose가 생긴다. 있는 "Default Pose"를 덮어쓰면 앞에 맞춘 값을 잃는다.
TEST(RetargetPoseEdit_MakesAPoseToEdit) {
    RetargetProfileScene scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    NamePool& names = scene.body.names;
    auto first = EditableRetargetPose(retarget, Target, names);
    REQUIRE(first);
    CHECK(first.Value() == scene.Intern("Default Pose") && retarget.targetPose == first.Value());
    auto again = EditableRetargetPose(retarget, Target, names);
    REQUIRE(again);
    CHECK(again.Value() == first.Value() && retarget.targetPoses.Size() == 1);

    retarget.targetPose = Name{};
    auto next = EditableRetargetPose(retarget, Target, names);
    REQUIRE(next);
    CHECK(next.Value() == scene.Intern("Default Pose_1") && retarget.targetPoses.Size() == 2);

    // 없는 pose를 고른 에셋도 기준 pose로 보인다.
    retarget.targetPose = scene.Intern("Missing");
    auto third = EditableRetargetPose(retarget, Target, names);
    REQUIRE(third);
    CHECK(retarget.targetPoses.Size() == 3 && retarget.targetPose == third.Value());
}

TEST(RetargetPoseEdit_RemovesPoses) {
    RetargetProfileScene scene;
    scene.AddPose(Target, "First", "arm_l", 5.0f);
    scene.AddPose(Target, "Second", "arm_l", 6.0f);
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    const Name first = scene.Intern("First");
    const Name second = scene.Intern("Second");
    retarget.targetPose = second;
    CHECK(RemoveRetargetPose(retarget, Target, first));
    CHECK(retarget.targetPoses.Size() == 1 && retarget.targetPose == second);
    CHECK(!RemoveRetargetPose(retarget, Target, first));
    CHECK(!RemoveRetargetPose(retarget, Target, Name{}));
    CHECK(RemoveRetargetPose(retarget, Target, second));
    CHECK(retarget.targetPoses.IsEmpty() && retarget.targetPose.IsNone());
}

TEST(RetargetPoseEdit_WritesRotationsInTheOrderOfTheBones) {
    RetargetProfileScene scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    auto made = AddRetargetPose(retarget, Target, "APose", scene.body.names);
    REQUIRE(made);
    const Name pose = made.Value();
    const Name order[] = {scene.Intern("pelvis"), scene.Intern("spine"), scene.Intern("arm"),
                          scene.Intern("hand")};
    const auto turn = [&](StringView bone, const Quatd& rotation) noexcept {
        return SetRetargetBoneRotation(retarget, Target, pose, scene.Intern(bone), rotation, order);
    };
    // 뼈대에 없는 본은 다른 메시의 것이다. 지우지 않고 끝에 둔다.
    auto changed = turn("tail", Turn(10.0));
    CHECK(changed && changed.Value());
    CHECK(turn("arm", Turn(20.0)) && turn("pelvis", Turn(30.0)) && turn("hand", Turn(40.0)));
    CHECK(HasBones(scene, pose, {"pelvis", "arm", "hand", "tail"}));

    // 같은 값은 바뀐 것이 아니다. 길이가 1이 아니어도 회전은 같다.
    const RetargetPose* const edited = FindRetargetPose(retarget, Target, pose);
    REQUIRE(edited != nullptr);
    const Quatd written = edited->rotations[1].rotation;
    auto same = turn("arm", written);
    CHECK(same && !same.Value());
    const Quatd longer(written.x * 4.0, written.y * 4.0, written.z * 4.0, written.w * 4.0);
    CHECK(turn("arm", longer));
    CHECK(edited->rotations[1].rotation.Equals(written, 1.0e-12));

    // 제자리로 돌려놓으면 줄이 사라진다. 부호만 다른 단위 회전도 제자리다.
    auto removed = turn("arm", Turn(0.04));
    CHECK(removed && removed.Value());
    CHECK(HasBones(scene, pose, {"pelvis", "hand", "tail"}));
    removed = turn("hand", Quatd(0.0, 0.0, 0.0, -1.0));
    CHECK(removed && removed.Value());
    removed = turn("hand", Quatd::Identity());
    CHECK(removed && !removed.Value());
    CHECK(turn("spine", Turn(0.06)));
    CHECK(HasBones(scene, pose, {"pelvis", "spine", "tail"}));
}

TEST(RetargetPoseEdit_RefusesWrongRotationsAndOffsets) {
    RetargetProfileScene scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    auto made = AddRetargetPose(retarget, Target, "APose", scene.body.names);
    REQUIRE(made);
    const Name pose = made.Value();
    const Name arm = scene.Intern("arm");
    const double nan = platform::PlatformMath::QuietNaN<double>();
    for (const Quatd& wrong : {Quatd(0.0, 0.0, 0.0, 0.0), Quatd(nan, 0.0, 0.0, 1.0)}) {
        auto set = SetRetargetBoneRotation(retarget, Target, pose, arm, wrong, {});
        CHECK(!set && set.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(!SetRetargetBoneRotation(retarget, Target, pose, Name{}, Turn(10.0), {}));
    auto missing = SetRetargetBoneRotation(retarget, Target, Name{}, arm, Turn(10.0), {});
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    CHECK(HasBones(scene, pose, {}));

    auto moved = SetRetargetPelvisOffset(retarget, Target, pose, Vec3(0.0f, 0.0f, 3.0f));
    CHECK(moved && moved.Value());
    moved = SetRetargetPelvisOffset(retarget, Target, pose, Vec3(0.0f, 0.0f, 3.0f));
    CHECK(moved && !moved.Value());
    moved = SetRetargetPelvisOffset(retarget, Target, pose,
                                    Vec3(platform::PlatformMath::QuietNaN<float>(), 0.0f, 0.0f));
    CHECK(!moved && moved.Error() == ErrorCode::InvalidArgument);
    moved = SetRetargetPelvisOffset(retarget, Target, scene.Intern("Missing"), Vec3::Zero());
    CHECK(!moved && moved.Error() == ErrorCode::NotFound);
}

// 골반의 이동은 골반을 되돌릴 때만 지워진다. 팔만 되돌렸는데 키가 바뀌면 안 된다.
TEST(RetargetPoseEdit_ResetsTheChosenBones) {
    RetargetProfileScene scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    auto made = AddRetargetPose(retarget, Target, "APose", scene.body.names);
    REQUIRE(made);
    const Name pose = made.Value();
    const Name pelvis = scene.Intern("pelvis");
    const Name arm = scene.Intern("arm");
    const Name hand = scene.Intern("hand");
    const Name order[] = {pelvis, arm, hand};
    for (const Name bone : order) {
        REQUIRE(SetRetargetBoneRotation(retarget, Target, pose, bone, Turn(20.0), order));
    }

    REQUIRE(SetRetargetPelvisOffset(retarget, Target, pose, Vec3(1.0f, 2.0f, 3.0f)));
    const Name arms[] = {arm};
    CHECK(ResetRetargetPose(retarget, Target, pose, arms, pelvis));
    CHECK(HasBones(scene, pose, {"pelvis", "hand"}));
    const RetargetPose* const edited = FindRetargetPose(retarget, Target, pose);
    REQUIRE(edited != nullptr);
    CHECK(edited->pelvisOffset == Vec3(1.0f, 2.0f, 3.0f));
    CHECK(!ResetRetargetPose(retarget, Target, pose, arms, pelvis));

    const Name hips[] = {pelvis};
    CHECK(ResetRetargetPose(retarget, Target, pose, hips, pelvis));
    CHECK(HasBones(scene, pose, {"hand"}) && edited->pelvisOffset == Vec3::Zero());

    REQUIRE(SetRetargetPelvisOffset(retarget, Target, pose, Vec3(1.0f, 2.0f, 3.0f)));
    CHECK(ResetRetargetPose(retarget, Target, pose, {}, pelvis));
    CHECK(HasBones(scene, pose, {}) && edited->pelvisOffset == Vec3::Zero());
    CHECK(!ResetRetargetPose(retarget, Target, pose, {}, pelvis));
    CHECK(!ResetRetargetPose(retarget, Target, scene.Intern("Missing"), {}, pelvis));
}

} // namespace rocks
