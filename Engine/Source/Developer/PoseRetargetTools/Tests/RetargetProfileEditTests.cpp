#include "../../../Runtime/PoseRetarget/Tests/RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Core/Text/NameText.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetargetTools/RetargetGameValueEdit.h>
#include <PoseRetargetTools/RetargetProfileEdit.h>
#include <TestSupport/Test.h>

// 리타깃의 프로필과 게임 값을 고치는 함수의 시험이다(Docs/Design/PoseRetarget 7.13절).
namespace rocks {
namespace retarget_profile_edit_tests_file {

using retarget_test::RetargetProfileScene;

// A 아래에 B, B 아래에 C가 있고 D는 따로다.
class ProfileTree : public RetargetProfileScene {
public:
    ProfileTree() noexcept {
        (void)AddProfile("A");
        (void)AddProfile("B", "A");
        (void)AddProfile("C", "B");
        (void)AddProfile("D");
    }

    // 프로필이 listed(이름, 부모)와 차례까지 같은지다.
    bool IsTree(std::initializer_list<StringView[2]> listed) noexcept {
        const Array<RetargetProfile>& profiles = Retarget().profiles;
        usize index = 0;
        for (const auto& row : listed) {
            const Name parent = row[1].IsEmpty() ? Name{} : Intern(row[1]);
            if (index >= profiles.Size() || profiles[index].name != Intern(row[0]) ||
                profiles[index].parent != parent) {
                return false;
            }

            ++index;
        }

        return index == profiles.Size();
    }

    ErrorCode Move(usize profile, StringView parent, usize before) noexcept {
        auto moved = MoveRetargetProfile(Retarget(), profile,
                                         parent.IsEmpty() ? Name{} : Intern(parent), before);
        return moved ? ErrorCode::None : moved.Error();
    }
};

} // namespace retarget_profile_edit_tests_file

using namespace retarget_profile_edit_tests_file;

TEST(RetargetProfileEdit_AddsProfiles) {
    RetargetProfileScene scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    NamePool& names = scene.body.names;
    auto first = AddRetargetProfile(retarget, "Armed", Name{}, names);
    REQUIRE(first);
    auto second = AddRetargetProfile(retarget, "armed", first.Value(), names);
    REQUIRE(second);
    REQUIRE(retarget.profiles.Size() == 2);
    CHECK(second.Value() == scene.Intern("armed_1"));
    CHECK(retarget.profiles[1].parent == first.Value());
    CHECK(!retarget.profiles[1].isActiveByDefault && retarget.profiles[1].overrides.IsEmpty());
    auto missing = AddRetargetProfile(retarget, "New", scene.Intern("Missing"), names);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
    auto unnamed = AddRetargetProfile(retarget, "", Name{}, names);
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    CHECK(retarget.profiles.Size() == 2);
}

TEST(RetargetProfileEdit_DuplicatesEveryValue) {
    ProfileTree scene;
    scene.Override(1, "IK", "arm_l", "positionAlpha", "0.5");
    scene.Drive(1, "IK", "", "isEnabled", "HandIk", "Aim", "on");
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    RetargetProfile& original = retarget.profiles[1];
    original.isActiveByDefault = true;
    original.changesSourcePose = true;
    original.sourcePose = scene.Intern("From");
    original.changesTargetPose = true;
    original.targetPose = scene.Intern("To");
    auto made = DuplicateRetargetProfile(retarget, 1, scene.body.names);
    REQUIRE(made);
    CHECK(made.Value() == scene.Intern("B_1"));
    REQUIRE((scene.IsTree({{"A", ""}, {"B", "A"}, {"B_1", "A"}, {"C", "B"}, {"D", ""}})));
    const RetargetProfile& copy = retarget.profiles[2];
    CHECK(copy.changesSourcePose && copy.sourcePose == scene.Intern("From"));
    CHECK(copy.changesTargetPose && copy.targetPose == scene.Intern("To"));
    // 켠 채 복제하면 게임이 같은 값을 두 번 쓴다.
    CHECK(!copy.isActiveByDefault && retarget.profiles[1].isActiveByDefault);
    REQUIRE(copy.overrides.Size() == 2);
    CHECK(copy.overrides[0].step == scene.Intern("IK"));
    CHECK(copy.overrides[0].chain == scene.Intern("arm_l"));
    CHECK(copy.overrides[0].field.View() == "positionAlpha");
    CHECK(copy.overrides[0].value.View() == "0.5");
    CHECK(copy.overrides[1].curve == scene.Intern("HandIk"));
    CHECK(copy.overrides[1].gameValue == scene.Intern("Aim"));
    CHECK(copy.overrides[1].value.View() == "on");
    CHECK(retarget.profiles[1].overrides.Size() == 2);
    auto missing = DuplicateRetargetProfile(retarget, 5, scene.body.names);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
}

TEST(RetargetProfileEdit_RenameKeepsTheChildren) {
    ProfileTree scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    CHECK(RenameRetargetProfile(retarget, 0, scene.Intern("Root")));
    CHECK((scene.IsTree({{"Root", ""}, {"B", "Root"}, {"C", "B"}, {"D", ""}})));
    CHECK(RenameRetargetProfile(retarget, 1, scene.Intern("b")));
    CHECK(IsSameNameText(retarget.profiles[1].name, scene.Intern("b")));
    CHECK(IsSameNameText(retarget.profiles[2].parent, scene.Intern("b")));
    auto taken = RenameRetargetProfile(retarget, 1, scene.Intern("d"));
    CHECK(!taken && taken.Error() == ErrorCode::AlreadyExists);
    auto unnamed = RenameRetargetProfile(retarget, 1, Name{});
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    auto missing = RenameRetargetProfile(retarget, 4, scene.Intern("New"));
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);

    // 이름이 겹치면 자식은 앞의 것의 것이다.
    retarget.profiles[3].name = scene.Intern("b");
    CHECK(RenameRetargetProfile(retarget, 3, scene.Intern("E")));
    CHECK((scene.IsTree({{"Root", ""}, {"b", "Root"}, {"C", "b"}, {"E", ""}})));
}

// 부모가 돌면 나무에서 사라진다. 자손의 옆으로 놓는 것도 자손의 부모 아래로 들어가는 것이다.
TEST(RetargetProfileEdit_RefusesParentsThatLoop) {
    ProfileTree scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    for (const StringView parent : {"A", "B", "C", "Missing"}) {
        CHECK(!CanParentRetargetProfile(retarget, 0, scene.Intern(parent)));
        CHECK(scene.Move(0, parent, EndOfRetargetProfiles) == ErrorCode::InvalidArgument);
    }

    CHECK(CanParentRetargetProfile(retarget, 0, scene.Intern("D")));
    CHECK(CanParentRetargetProfile(retarget, 2, scene.Intern("A")));
    CHECK(CanParentRetargetProfile(retarget, 2, Name{}));
    CHECK(!CanParentRetargetProfile(retarget, 4, Name{}));
    CHECK((scene.IsTree({{"A", ""}, {"B", "A"}, {"C", "B"}, {"D", ""}})));

    // 이미 도는 에셋에서도 멈추고, 부모를 비워 빠져나올 수 있다.
    retarget.profiles[0].parent = scene.Intern("B");
    CHECK(!CanParentRetargetProfile(retarget, 3, scene.Intern("A")));
    CHECK(scene.Move(0, "", 0) == ErrorCode::None);
    CHECK(CanParentRetargetProfile(retarget, 3, scene.Intern("A")));
}

TEST(RetargetProfileEdit_MovesProfiles) {
    ProfileTree scene;
    scene.Override(3, "IK", "", "isEnabled", "off");
    REQUIRE(scene.ready);
    CHECK(scene.Move(3, "A", 1) == ErrorCode::None);
    CHECK((scene.IsTree({{"A", ""}, {"D", "A"}, {"B", "A"}, {"C", "B"}})));
    // 값도 함께 간다.
    CHECK(scene.Retarget().profiles[1].overrides.Size() == 1);
    CHECK(scene.Retarget().profiles[3].overrides.IsEmpty());
    CHECK(scene.Move(1, "", EndOfRetargetProfiles) == ErrorCode::None);
    CHECK((scene.IsTree({{"A", ""}, {"B", "A"}, {"C", "B"}, {"D", ""}})));
    CHECK(scene.Move(0, "", 2) == ErrorCode::None);
    CHECK((scene.IsTree({{"B", "A"}, {"A", ""}, {"C", "B"}, {"D", ""}})));

    // 자기 앞이나 바로 뒤에 놓으면 제자리다.
    PoseRetarget& retarget = scene.Retarget();
    for (const usize before : {usize{1}, usize{2}}) {
        auto moved = MoveRetargetProfile(retarget, 1, Name{}, before);
        CHECK(moved && !moved.Value());
    }

    CHECK(scene.Move(4, "", 0) == ErrorCode::NotFound);
}

TEST(RetargetProfileEdit_RemoveLiftsTheChildren) {
    ProfileTree scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    CHECK(RemoveRetargetProfile(retarget, 1));
    CHECK((scene.IsTree({{"A", ""}, {"C", "A"}, {"D", ""}})));
    CHECK(RemoveRetargetProfile(retarget, 0));
    CHECK((scene.IsTree({{"C", ""}, {"D", ""}})));
    CHECK(!RemoveRetargetProfile(retarget, 2));

    // 둘이 서로의 부모인 에셋에서 하나를 지우면 남은 것은 자기의 부모가 되지 않는다.
    retarget.profiles[0].parent = scene.Intern("D");
    retarget.profiles[1].parent = scene.Intern("C");
    CHECK(RemoveRetargetProfile(retarget, 1));
    CHECK((scene.IsTree({{"C", ""}})));
}

TEST(RetargetGameValueEdit_AddsAndRenames) {
    RetargetProfileScene scene;
    const uint32 profile = scene.AddProfile("Armed");
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    NamePool& names = scene.body.names;
    auto aim = AddRetargetGameValue(retarget, "Aim", RetargetGameValueKind::Number, names);
    auto second = AddRetargetGameValue(retarget, "aim", RetargetGameValueKind::Vector, names);
    REQUIRE(aim && second);
    CHECK(second.Value() == scene.Intern("aim_1"));
    CHECK(retarget.gameValues[1].kind == RetargetGameValueKind::Vector);
    CHECK(!AddRetargetGameValue(retarget, "", RetargetGameValueKind::Number, names));
    scene.Drive(profile, "IK", "", "isEnabled", "", "Aim");
    scene.Drive(profile, "IK", "", "lodLimit", "", "aim_1");
    REQUIRE(scene.ready);
    CHECK(RenameRetargetGameValue(retarget, 0, scene.Intern("Look")));
    const Array<RetargetOverride>& changes = scene.Profile(profile).overrides;
    CHECK(changes[0].gameValue == scene.Intern("Look") && changes[1].gameValue == second.Value());
    auto taken = RenameRetargetGameValue(retarget, 0, second.Value());
    CHECK(!taken && taken.Error() == ErrorCode::AlreadyExists);
    auto unnamed = RenameRetargetGameValue(retarget, 0, Name{});
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    auto missing = RenameRetargetGameValue(retarget, 2, scene.Intern("New"));
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
}

// 없는 게임 값에 이은 줄은 통째로 쓰이지 않는다. 끊지 않으면 적어 둔 value까지 잃는다.
TEST(RetargetGameValueEdit_RemoveCutsTheLinks) {
    RetargetProfileScene scene;
    const uint32 profile = scene.AddProfile("Armed");
    (void)scene.AddGameValue("Aim", RetargetGameValueKind::Number);
    (void)scene.AddGameValue("Other", RetargetGameValueKind::Number);
    scene.Drive(profile, "IK", "", "a", "", "Aim");
    scene.Drive(profile, "IK", "", "b", "", "Aim", "0.5");
    scene.Drive(profile, "IK", "", "c", "HandIk", "Aim");
    scene.Drive(profile, "IK", "", "d", "", "Other");
    scene.Drive(profile, "IK", "", "e", "", "Aim");
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    auto removed = RemoveRetargetGameValue(retarget, 0);
    REQUIRE(removed);
    CHECK(removed.Value() == 2 && retarget.gameValues.Size() == 1);
    const Array<RetargetOverride>& changes = scene.Profile(profile).overrides;
    REQUIRE(changes.Size() == 3);
    CHECK(changes[0].field.View() == "b" && changes[0].gameValue.IsNone());
    CHECK(changes[1].field.View() == "c" && changes[1].curve == scene.Intern("HandIk"));
    CHECK(changes[1].gameValue.IsNone());
    CHECK(changes[2].gameValue == scene.Intern("Other"));
    auto missing = RemoveRetargetGameValue(retarget, 1);
    CHECK(!missing && missing.Error() == ErrorCode::NotFound);
}

} // namespace rocks
