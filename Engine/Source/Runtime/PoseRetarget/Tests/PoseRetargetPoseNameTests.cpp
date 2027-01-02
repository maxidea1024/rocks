#include "RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Core/Text/NameText.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/AdditivePoseStepDefinition.generated.h>
#include <PoseRetarget/AdditivePoseStepDefinition.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetEdit.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <TestSupport/Test.h>

// 리타깃 pose의 이름을 바꾸고, 쓰는 곳을 찾는 시험이다(Docs/Design/PoseRetarget 7.3절).
namespace rocks {
namespace pose_retarget_pose_name_tests_file {

using namespace retarget_test;
using pose_retarget_fixture::TestLiftStepDefinition;

// 대상에 Bent와 Straight, 원본에 Bent가 있다. step 둘(Add, Lift)이 대상의 pose를 적는다.
class PoseNameScene : public RetargetProfileScene {
public:
    PoseNameScene() noexcept {
        AddPose(RetargetSide::Target, "Bent", "arm_l", 1.0f);
        AddPose(RetargetSide::Target, "Straight", "arm_l", 2.0f);
        AddPose(RetargetSide::Source, "Bent", "arm_l", 3.0f);
        additive = AddStep<AdditivePoseStepDefinition>();
        lift = AddStep<TestLiftStepDefinition>();
        ready = ready && additive != nullptr && lift != nullptr;
        if (!ready) {
            return;
        }

        additive->name = Intern("Add");
        lift->name = Intern("Lift");
    }

    ErrorCode RenamePose(RetargetSide side, StringView from, StringView to) noexcept {
        auto renamed =
            RenameRetargetPose(registry, access, Asset(), side, Intern(from), Intern(to));
        return renamed ? ErrorCode::None : renamed.Error();
    }

    Name PoseName(RetargetSide side, usize pose) noexcept {
        PoseRetarget& retarget = Retarget();
        return (side == RetargetSide::Source ? retarget.sourcePoses : retarget.targetPoses)[pose]
            .name;
    }

    AdditivePoseStepDefinition* additive = nullptr;
    TestLiftStepDefinition* lift = nullptr;
};

} // namespace pose_retarget_pose_name_tests_file

using namespace pose_retarget_pose_name_tests_file;

// 이름을 쓰는 곳이 하나라도 남으면 그 step이나 프로필은 말없이 pose를 잃는다.
TEST(PoseRetargetPoseName_RenameFollowsEveryUse) {
    PoseNameScene scene;
    REQUIRE(scene.ready);
    const Name bent = scene.Intern("Bent");
    const Name folded = scene.Intern("Folded");
    scene.Retarget().targetPose = bent;
    scene.Retarget().sourcePose = bent;
    scene.additive->settings.pose = bent;
    scene.lift->settings.poseName = bent;
    const uint32 first = scene.AddProfile("First");
    const uint32 second = scene.AddProfile("Second");
    scene.Override(first, "Add", "", "settings.pose", "Bent");
    scene.Override(first, "lift", "", "settings.poseName", "BENT");
    // 같은 글자를 적었지만 pose의 이름이 아니다.
    scene.Override(first, "Lift", "", "settings.note", "Bent");
    scene.Override(first, "Lift", "arm_l", "settings.poseName", "Bent");
    scene.Override(first, "Add", "", "settings.pose", "Straight");
    REQUIRE(scene.ready);
    scene.Profile(first).targetPose = bent;
    scene.Profile(second).targetPose = scene.Intern("Straight");
    scene.Profile(second).sourcePose = bent;

    REQUIRE(scene.RenamePose(RetargetSide::Target, "Bent", "Folded") == ErrorCode::None);
    CHECK(scene.PoseName(RetargetSide::Target, 0) == folded);
    CHECK(scene.Retarget().targetPose == folded);
    CHECK(scene.additive->settings.pose == folded && scene.lift->settings.poseName == folded);
    CHECK(scene.Profile(first).targetPose == folded);
    CHECK(scene.Profile(second).targetPose == scene.Intern("Straight"));
    const Array<RetargetOverride>& changes = scene.Profile(first).overrides;
    REQUIRE(changes.Size() == 5);
    CHECK(changes[0].value.View() == "Folded" && changes[1].value.View() == "Folded");
    CHECK(changes[2].value.View() == "Bent" && changes[3].value.View() == "Bent");
    CHECK(changes[4].value.View() == "Straight");

    // 원본 쪽은 같은 이름이어도 그대로다.
    CHECK(scene.PoseName(RetargetSide::Source, 0) == bent && scene.Retarget().sourcePose == bent);
    CHECK(scene.Profile(second).sourcePose == bent);
}

TEST(PoseRetargetPoseName_SourceRenameLeavesTheSteps) {
    PoseNameScene scene;
    REQUIRE(scene.ready);
    const Name bent = scene.Intern("Bent");
    scene.Retarget().targetPose = bent;
    scene.Retarget().sourcePose = bent;
    scene.additive->settings.pose = bent;
    REQUIRE(scene.RenamePose(RetargetSide::Source, "Bent", "Folded") == ErrorCode::None);
    CHECK(scene.Retarget().sourcePose == scene.Intern("Folded"));
    CHECK(scene.Retarget().targetPose == bent && scene.additive->settings.pose == bent);
    CHECK(scene.PoseName(RetargetSide::Target, 0) == bent);
}

TEST(PoseRetargetPoseName_RefusesWrongNames) {
    PoseNameScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.RenamePose(RetargetSide::Target, "", "New") == ErrorCode::InvalidArgument);
    CHECK(scene.RenamePose(RetargetSide::Target, "Bent", "") == ErrorCode::InvalidArgument);
    CHECK(scene.RenamePose(RetargetSide::Target, "Missing", "New") == ErrorCode::NotFound);
    CHECK(scene.RenamePose(RetargetSide::Target, "Bent", "straight") == ErrorCode::AlreadyExists);
    CHECK(scene.PoseName(RetargetSide::Target, 0) == scene.Intern("Bent"));

    // 대소문자만 바꾸는 것은 자기 이름이다. 저장하는 글자가 바뀐다.
    CHECK(scene.RenamePose(RetargetSide::Target, "Bent", "BENT") == ErrorCode::None);
    CHECK(IsSameNameText(scene.PoseName(RetargetSide::Target, 0), scene.Intern("BENT")));
}

// 이름이 겹친 에셋에서는 앞의 pose가 쓰인다. 바꾸는 것도 앞의 것이고 쓰는 곳은 그것을 따라간다.
TEST(PoseRetargetPoseName_RenamesTheFirstOfTheSameName) {
    PoseNameScene scene;
    scene.AddPose(RetargetSide::Source, "Other", "arm_l", 4.0f);
    REQUIRE(scene.ready);
    scene.Retarget().sourcePoses[1].name = scene.Intern("Bent");
    scene.Retarget().sourcePose = scene.Intern("Bent");
    REQUIRE(scene.RenamePose(RetargetSide::Source, "Bent", "Folded") == ErrorCode::None);
    CHECK(scene.PoseName(RetargetSide::Source, 0) == scene.Intern("Folded"));
    CHECK(scene.PoseName(RetargetSide::Source, 1) == scene.Intern("Bent"));
    CHECK(scene.Retarget().sourcePose == scene.Intern("Folded"));
}

TEST(PoseRetargetPoseName_FindsTheUsers) {
    PoseNameScene scene;
    REQUIRE(scene.ready);
    const Name bent = scene.Intern("Bent");
    scene.lift->settings.poseName = bent;
    const uint32 poses = scene.AddProfile("Poses");
    const uint32 values = scene.AddProfile("Values");
    const uint32 off = scene.AddProfile("Off");
    scene.Override(values, "Add", "", "settings.pose", "bent");
    REQUIRE(scene.ready);
    scene.Profile(poses).changesTargetPose = true;
    scene.Profile(poses).targetPose = bent;
    // 바꾸지 않는 프로필에 남은 이름은 쓰이지 않는다.
    scene.Profile(off).targetPose = bent;

    auto users = FindRetargetPoseUsers(scene.registry, scene.access, scene.Asset(),
                                       RetargetSide::Target, bent);
    REQUIRE(users);
    CHECK(!users.Value().isSelected);
    REQUIRE(users.Value().steps.Size() == 1 && users.Value().profiles.Size() == 2);
    CHECK(users.Value().steps[0] == scene.lift->name);
    CHECK(users.Value().profiles[0] == scene.Intern("Poses"));
    CHECK(users.Value().profiles[1] == scene.Intern("Values"));

    scene.Retarget().sourcePose = bent;
    users = FindRetargetPoseUsers(scene.registry, scene.access, scene.Asset(), RetargetSide::Source,
                                  bent);
    REQUIRE(users);
    CHECK(users.Value().isSelected);
    CHECK(users.Value().steps.IsEmpty() && users.Value().profiles.IsEmpty());
    CHECK(!FindRetargetPoseUsers(scene.registry, scene.access, scene.Asset(), RetargetSide::Source,
                                 Name{}));
}

} // namespace rocks
