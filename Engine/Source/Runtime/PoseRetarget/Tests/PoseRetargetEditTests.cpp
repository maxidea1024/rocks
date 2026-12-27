#include "RetargetAllSteps.h"

#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/AlignPoleStepDefinition.generated.h>
#include <PoseRetarget/BlendToSourceGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.h>
#include <PoseRetarget/FloorGoalStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/OffsetGoalStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetEdit.h>
#include <PoseRetarget/RetargetChainEdit.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.h>
#include <PoseRetarget/ScaleGoalStepDefinition.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.generated.h>
#include <PoseRetarget/StretchChainStepDefinition.generated.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.generated.h>
#include <PoseRetarget/WeaponGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 리타깃 에셋을 고치는 함수의 시험이다(Docs/Design/PoseRetarget 5.1·5.6절).
namespace rocks {

namespace pose_retarget_edit_tests_file {

using namespace retarget_test;
using pose_retarget_fixture::TestLiftStepDefinition;
using All = AllRetargetSteps;
using Match = RetargetChainMatch;
using MapRows = RetargetChainMapRows;
using NameList = std::initializer_list<StringView>;

// 기본 생성할 수 없고 옮기기만 되는 줄이다.
struct ListRow {
    explicit ListRow(Allocator& allocator) noexcept : values(allocator) {
    }

    Name chain;
    Array<int32> values;
};

// 에셋 하나를 고치는 시험의 장면이다. 두 rig에는 spine, head, arm_l, arm_r, leg_l, leg_r가 있고
// 대상의 팔다리에는 목표가 있다.
class EditScene : public RetargetAssetScene {
public:
    ObjectHandle Asset() const noexcept {
        return assets[RetargetPackage];
    }

    // side의 rig의 사슬을 names로 바꾼다.
    void SetChains(RetargetSide side, NameList names) noexcept {
        Array<IkRigChain>& chains = Rig(side).chains;
        chains.Clear();
        for (const StringView name : names) {
            IkRigChain chain;
            chain.name = Intern(name);
            ready = ready && chains.TryPushBack(chain).IsOk();
        }
    }

    void SetMap(std::initializer_list<StringView[2]> rows) noexcept {
        Array<RetargetChainMap>& map = Retarget().chainMap;
        map.Clear();
        for (const auto& row : rows) {
            ready = ready && map.TryPushBack({Intern(row[0]), Intern(row[1])}).IsOk();
        }
    }

    // 짝이 rows(대상, 원본)와 차례까지 같은지다.
    bool HasMap(std::initializer_list<StringView[2]> rows) noexcept {
        const Array<RetargetChainMap>& map = Retarget().chainMap;
        usize index = 0;
        for (const auto& row : rows) {
            if (index >= map.Size() || map[index].targetChain != Intern(row[0]) ||
                map[index].sourceChain != Intern(row[1])) {
                return false;
            }

            ++index;
        }

        return index == map.Size();
    }

    ErrorCode Map(Match match, MapRows rows) noexcept {
        auto mapped = MapRetargetChains(registry, access, Asset(), match, rows);
        return mapped ? ErrorCode::None : mapped.Error();
    }

    ErrorCode FillAll() noexcept {
        auto filled = FillRetargetSteps(registry, access, Asset());
        return filled ? ErrorCode::None : filled.Error();
    }

    ErrorCode Fill(ObjectHandle step) noexcept {
        auto filled = FillRetargetStep(registry, access, Asset(), step);
        return filled ? ErrorCode::None : filled.Error();
    }

    ErrorCode Rename(RetargetSide side, StringView from, StringView to) noexcept {
        auto renamed =
            RenameRetargetChain(registry, access, Asset(), side, Intern(from), Intern(to));
        return renamed ? ErrorCode::None : renamed.Error();
    }

    // 목록의 사슬이 names와 차례까지 같은지다.
    template <class T>
    bool HasRows(const Array<T>& rows, NameList names) noexcept {
        usize index = 0;
        for (const StringView name : names) {
            if (index >= rows.Size() || rows[index].chain != Intern(name)) {
                return false;
            }

            ++index;
        }

        return index == rows.Size();
    }

    bool IsStepName(StringView base, StringView expected) noexcept {
        auto name = UniqueRetargetStepName(registry, access, Asset(), base);
        return name && name.Value() == Intern(expected);
    }
};

// 모든 step의 목록을 비운다.
void ClearRows(const All& steps) noexcept {
    steps.chains->settings.chains.Clear();
    steps.stretch->settings.chains.Clear();
    steps.pole->settings.chains.Clear();
    steps.ik->settings.chains.Clear();
    steps.goal->settings.chains.Clear();
    steps.blend->settings.chains.Clear();
    steps.offset->settings.chains.Clear();
    steps.scale->settings.chains.Clear();
    steps.stride->settings.chains.Clear();
    steps.plant->settings.chains.Clear();
    steps.floor->settings.chains.Clear();
    steps.floor->settings.toes.Clear();
}

} // namespace pose_retarget_edit_tests_file

using namespace pose_retarget_edit_tests_file;

TEST(PoseRetargetEdit_MapsChainsOfTheSameName) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"Tail", "ARM_L", "leg"});
    scene.SetChains(RetargetSide::Target, {"arm_l", "leg_l", "tail"});
    scene.SetMap({{"leg_l", "leg"}});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SameName, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"arm_l", "ARM_L"}, {"leg_l", "leg"}, {"tail", "Tail"}})));

    // 모든 줄을 정하면 이름이 같은 것이 없는 줄은 빈다.
    CHECK(scene.Map(Match::SameName, MapRows::All) == ErrorCode::None);
    CHECK((scene.HasMap({{"arm_l", "ARM_L"}, {"leg_l", ""}, {"tail", "Tail"}})));
}

TEST(PoseRetargetEdit_MapsChainsOfSimilarNames) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"Spine", "LeftArm", "RightArm", "LeftLeg", "RightLeg"});
    scene.SetChains(RetargetSide::Target, {"rightleg_ik", "leftarm", "spine_01", "RightArmTwist"});
    scene.SetMap({});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"rightleg_ik", "RightLeg"},
                         {"leftarm", "LeftArm"},
                         {"spine_01", "Spine"},
                         {"RightArmTwist", "RightArm"}})));
}

TEST(PoseRetargetEdit_TakesTheFirstOfEquallySimilarNames) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"arm_b", "arm_c", "arm_d"});
    scene.SetChains(RetargetSide::Target, {"arm_a"});
    scene.SetMap({});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::All) == ErrorCode::None);
    CHECK((scene.HasMap({{"arm_a", "arm_b"}})));
}

// 거리가 길이의 합의 0.8배인 짝은 없다. 같은 길이의 다른 이름도 0.5다. 그래서 문턱은 길이가 많이
// 다를 때만 걸린다: 1 − 9 / 11 = 0.18, 1 − 7 / 9 = 0.22.
TEST(PoseRetargetEdit_SkipsNamesThatAreNotSimilar) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"abcdefghij"});
    scene.SetChains(RetargetSide::Target, {"a", "x", "abc"});
    scene.SetMap({{"x", "abcdefghij"}});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"a", ""}, {"x", "abcdefghij"}, {"abc", "abcdefghij"}})));

    scene.SetChains(RetargetSide::Source, {"abcdefgh"});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"a", "abcdefgh"}, {"x", ""}, {"abc", "abcdefgh"}})));
}

// 비슷한 것이 없으면 손으로 고른 짝을 둔다. 원본 rig에 없는 짝은 지운다.
TEST(PoseRetargetEdit_KeepsThePairWhenNothingIsSimilar) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"abcdefghij", "klmnopqrst"});
    scene.SetChains(RetargetSide::Target, {"x", "y"});
    scene.SetMap({{"y", "gone"}, {"x", "klmnopqrst"}});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::SimilarName, MapRows::All) == ErrorCode::None);
    CHECK((scene.HasMap({{"x", "klmnopqrst"}, {"y", ""}})));
}

TEST(PoseRetargetEdit_MatchesTheRowsToTheRig) {
    EditScene scene;
    scene.SetChains(RetargetSide::Source, {"arm", "leg", "arm"});
    scene.SetChains(RetargetSide::Target, {"head", "arm", "", "leg", "ARM"});
    scene.SetMap({{"leg", "gone"}, {"tail", "leg"}, {"arm", "leg"}, {"", "arm"}, {"arm", "arm"}});
    REQUIRE(scene.ready);
    CHECK(scene.Map(Match::None, MapRows::Unmapped) == ErrorCode::None);
    CHECK((scene.HasMap({{"head", ""}, {"arm", "leg"}, {"leg", ""}})));

    CHECK(scene.Map(Match::None, MapRows::All) == ErrorCode::None);
    CHECK((scene.HasMap({{"head", ""}, {"arm", ""}, {"leg", ""}})));
}

TEST(PoseRetargetEdit_MapNeedsBothRigs) {
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        EditScene scene;
        scene.SetMap({{"tail", "gone"}});
        scene.SetRig(side, {});
        REQUIRE(scene.ready);
        CHECK(scene.Map(Match::SameName, MapRows::All) == ErrorCode::NotReady);
        CHECK((scene.HasMap({{"tail", "gone"}})));
    }
}

TEST(PoseRetargetEdit_RefusesOtherObjects) {
    EditScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle rig = scene.assets[RetargetAssetScene::SourcePackage];
    CHECK(!MapRetargetChains(scene.registry, scene.access, rig, Match::None, MapRows::All));
    CHECK(!FillRetargetSteps(scene.registry, scene.access, rig));
    CHECK(!FillRetargetStep(scene.registry, scene.access, rig, {}));
    CHECK(!AddDefaultRetargetSteps(scene.registry, scene.access, rig));
    CHECK(!UniqueRetargetStepName(scene.registry, scene.access, rig, "IK"));
    CHECK(!RenameRetargetChain(scene.registry, scene.access, rig, RetargetSide::Source,
                               scene.Intern("a"), scene.Intern("b")));
}

TEST(PoseRetargetEdit_FillsEveryStep) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    ClearRows(steps);
    // 오른팔은 목표가 있지만 짝이 없다.
    scene.SetMap({{"spine", "spine"}, {"arm_l", "arm_l"}, {"leg_l", "leg_l"}, {"leg_r", "arm_r"}});
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);

    const NameList all = {"spine", "head", "arm_l", "arm_r", "leg_l", "leg_r"};
    CHECK(scene.HasRows(steps.chains->settings.chains, all));
    CHECK(scene.HasRows(steps.stretch->settings.chains, all));
    CHECK(scene.HasRows(steps.pole->settings.chains, all));

    const NameList withGoal = {"arm_l", "arm_r", "leg_l", "leg_r"};
    CHECK(scene.HasRows(steps.ik->settings.chains, withGoal));
    CHECK(scene.HasRows(steps.blend->settings.chains, withGoal));
    CHECK(scene.HasRows(steps.offset->settings.chains, withGoal));
    CHECK(scene.HasRows(steps.scale->settings.chains, withGoal));
    CHECK(scene.HasRows(steps.floor->settings.chains, withGoal));
    CHECK(steps.floor->settings.toes.IsEmpty());

    const NameList mapped = {"arm_l", "leg_l", "leg_r"};
    CHECK(scene.HasRows(steps.goal->settings.chains, mapped));
    CHECK(scene.HasRows(steps.stride->settings.chains, mapped));
    CHECK(scene.HasRows(steps.plant->settings.chains, mapped));
    CHECK(scene.Issues().IsEmpty());
}

TEST(PoseRetargetEdit_KeepsTheRowsThatFit) {
    EditScene scene;
    auto* const chains = scene.AddStep<ChainRetargetStepDefinition>();
    REQUIRE(scene.ready);
    Array<RetargetChainSettings>& rows = chains->settings.chains;
    float alpha = 0.0f;
    for (const StringView name : {"leg_l", "tail", "spine", "", "LEG_L"}) {
        RetargetChainSettings row;
        row.chain = scene.Intern(name);
        row.rotationAlpha = alpha += 0.1f;
        REQUIRE(rows.TryPushBack(row).IsOk());
    }

    CHECK(scene.FillAll() == ErrorCode::None);
    REQUIRE((scene.HasRows(rows, {"leg_l", "spine", "head", "arm_l", "arm_r", "leg_r"})));
    CHECK(rows[0].rotationAlpha == 0.1f);
    CHECK(rows[1].rotationAlpha == 0.1f + 0.1f + 0.1f);
    CHECK(rows[2].rotationAlpha == RetargetChainSettings{}.rotationAlpha);
}

// 고르지 않았거나 읽지 못하는 rig 때문에 설정을 잃지 않는다.
TEST(PoseRetargetEdit_KeepsTheRowsWithoutARig) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.SetRig(RetargetSide::Target, {});
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK((scene.HasRows(steps.chains->settings.chains,
                         {"spine", "arm_l", "arm_r", "leg_l", "leg_r"})));
    CHECK((scene.HasRows(steps.ik->settings.chains, {"arm_r"})));

    // 목표가 하나도 없는 rig도 같다. 목표가 필요 없는 목록은 맞춘다.
    scene.SetRig(RetargetSide::Target, scene.assets[RetargetAssetScene::TargetPackage]);
    scene.SetChains(RetargetSide::Target, {"spine"});
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK((scene.HasRows(steps.chains->settings.chains, {"spine"})));
    CHECK((scene.HasRows(steps.ik->settings.chains, {"arm_r"})));
}

// 목표는 IK step의 rig에서 찾고 사슬은 대상 rig에서 찾는다.
TEST(PoseRetargetEdit_ReadsTheGoalsOfTheStepRig) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    ClearRows(steps);
    IkRigGoal goal;
    goal.name = scene.Intern("leg_r");
    REQUIRE(scene.Rig(RetargetSide::Source).goals.TryPushBack(goal).IsOk());
    scene.Link<IkRetargetStepDefinition>(scene.StepHandle(All::Ik), steps.ik->rig,
                                         scene.assets[RetargetAssetScene::SourcePackage]);
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK((scene.HasRows(steps.ik->settings.chains, {"leg_r"})));
    CHECK((scene.HasRows(steps.floor->settings.chains, {"leg_r"})));
    CHECK((scene.HasRows(steps.plant->settings.chains, {"leg_r"})));
    CHECK(steps.chains->settings.chains.Size() == 6);
}

TEST(PoseRetargetEdit_FillsOnlyTheGivenStep) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    ClearRows(steps);
    CHECK(scene.Fill(scene.StepHandle(All::Chains)) == ErrorCode::None);
    CHECK(steps.chains->settings.chains.Size() == 6);
    CHECK(steps.stretch->settings.chains.IsEmpty());

    // IK step만 채우면 그 안의 목표 step은 그대로다.
    CHECK(scene.Fill(scene.StepHandle(All::Ik)) == ErrorCode::None);
    CHECK(steps.ik->settings.chains.Size() == 4);
    CHECK(steps.offset->settings.chains.IsEmpty());

    CHECK(scene.Fill(steps.ik->goalSteps.View()[All::Offset]) == ErrorCode::None);
    CHECK(steps.offset->settings.chains.Size() == 4);
    CHECK(steps.scale->settings.chains.IsEmpty());

    CHECK(scene.Fill({}) == ErrorCode::NotFound);
    CHECK(scene.Fill(scene.Asset()) == ErrorCode::NotFound);
}

TEST(PoseRetargetEdit_FillsStepsThatAreOff) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    ClearRows(steps);
    steps.ik->isEnabled = false;
    steps.floor->isEnabled = false;
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK(steps.ik->settings.chains.Size() == 4);
    CHECK(steps.floor->settings.chains.Size() == 4);
}

// 빈 칸과 읽지 못하는 step이 앞에 있어도 뒤의 것을 채운다.
TEST(PoseRetargetEdit_SkipsStepsThatCannotBeRead) {
    EditScene scene;
    scene.AddStepHandle({});
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    scene.AddGoalStepHandle(1, {});
    auto* const floor = scene.AddGoalStep<FloorGoalStepDefinition>(1);
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK(ik->settings.chains.Size() == 4);
    CHECK(floor->settings.chains.Size() == 4);
}

TEST(PoseRetargetEdit_FillsTheBonesOfAnEmptyWeaponStep) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    WeaponGoalStepSettings& weapon = steps.weapon->settings;
    weapon = {};
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK(weapon.leftHandBone == scene.Intern("hand_l"));
    CHECK(weapon.rightHandBone == scene.Intern("hand_r"));
    CHECK(weapon.ikHandGunBone == scene.Intern("ik_hand_gun"));
    CHECK(weapon.leftIkHandBone == scene.Intern("ik_hand_l"));
    CHECK(weapon.rightIkHandBone == scene.Intern("ik_hand_r"));
    CHECK(weapon.leftWeaponBone == scene.Intern("weapon_l"));
    CHECK(weapon.rightWeaponBone == scene.Intern("weapon_r"));
    CHECK(weapon.leftHandAttachBone == scene.Intern("hand_attach_l"));
    CHECK(weapon.rightHandAttachBone == scene.Intern("hand_attach_r"));

    // 하나라도 적었으면 나머지는 그대로다.
    weapon = {};
    weapon.rightHandAttachBone = scene.Intern("prop");
    CHECK(scene.FillAll() == ErrorCode::None);
    CHECK(weapon.rightHandAttachBone == scene.Intern("prop"));
    CHECK(weapon.leftHandBone == Name{});

    // 이름을 바꿀 때는 채우지 않는다.
    weapon = {};
    CHECK(scene.Rename(RetargetSide::Target, "spine", "back") == ErrorCode::None);
    CHECK(weapon.leftHandBone == Name{});
}

TEST(PoseRetargetEdit_RenamesTargetChainsEverywhere) {
    EditScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    lift->settings.sourceChain = scene.Intern("leg_l");
    lift->bone = scene.Intern("head");
    // 원래 있던 다섯 줄 가운데 넷째다.
    RetargetChainSettings& leg = steps.chains->settings.chains[3];
    leg.rotationAlpha = 0.25f;
    steps.stride->settings.directionChain = scene.Intern("leg_l");
    FloorToeSettings toe;
    toe.chain = scene.Intern("leg_l");
    toe.bone = scene.Intern("toe_l");
    REQUIRE(steps.floor->settings.toes.TryPushBack(toe).IsOk());
    for (IkRigChain& chain : scene.Rig(RetargetSide::Target).chains) {
        chain.name = chain.name == toe.chain ? scene.Intern("left") : chain.name;
    }

    CHECK(!scene.Issues().IsEmpty());
    CHECK(scene.Rename(RetargetSide::Target, "leg_l", "left") == ErrorCode::None);
    CHECK(scene.Issues().IsEmpty());
    const Name left = scene.Intern("left");
    CHECK(leg.chain == left);
    CHECK(leg.rotationAlpha == 0.25f);
    CHECK(steps.stride->settings.directionChain == left);
    CHECK(steps.floor->settings.toes.View().Last().chain == left);
    CHECK((scene.HasRows(steps.ik->settings.chains, {"arm_r", "arm_l", "left", "leg_r"})));
    for (const FloorGoalSettings& row : steps.floor->settings.chains) {
        CHECK(row.chain != scene.Intern("leg_l"));
    }

    CHECK(scene.Retarget().chainMap[4].targetChain == left);
    CHECK(scene.Retarget().chainMap[4].sourceChain == scene.Intern("leg_l"));
    CHECK(lift->settings.sourceChain == scene.Intern("leg_l"));
}

TEST(PoseRetargetEdit_RenamesSourceChains) {
    EditScene scene;
    auto* const chains = scene.AddStep<ChainRetargetStepDefinition>();
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    REQUIRE(scene.ready);
    CHECK(scene.FillAll() == ErrorCode::None);
    lift->settings.sourceChain = scene.Intern("leg_l");
    CHECK(scene.Rename(RetargetSide::Source, "leg_l", "left") == ErrorCode::None);
    CHECK(scene.Retarget().chainMap[4].targetChain == scene.Intern("leg_l"));
    CHECK(scene.Retarget().chainMap[4].sourceChain == scene.Intern("left"));
    CHECK(chains->settings.chains[4].chain == scene.Intern("leg_l"));
    CHECK(lift->settings.sourceChain == scene.Intern("left"));
}

// 빈 이름을 바꾸면 비워 둔 칸이 모두 채워진다.
TEST(PoseRetargetEdit_RenameNeedsTwoNames) {
    EditScene scene;
    scene.SetMap({{"arm_l", ""}});
    REQUIRE(scene.ready);
    CHECK(scene.Rename(RetargetSide::Source, "", "leg") == ErrorCode::InvalidArgument);
    CHECK(scene.Rename(RetargetSide::Target, "arm_l", "") == ErrorCode::InvalidArgument);
    CHECK((scene.HasMap({{"arm_l", ""}})));
}

TEST(PoseRetargetEdit_MakesUniqueStepNames) {
    EditScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.IsStepName("IK", "IK"));
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    auto* const floor = scene.AddGoalStep<FloorGoalStepDefinition>(0);
    REQUIRE(scene.ready);
    ik->name = scene.Intern("ik");
    CHECK(scene.IsStepName("IK", "IK_1"));
    floor->name = scene.Intern("IK_1");
    CHECK(scene.IsStepName("IK", "IK_2"));
    CHECK(scene.IsStepName("IK_1", "IK_2"));
    floor->name = scene.Intern("IK_7");
    CHECK(scene.IsStepName("IK_7", "IK_8"));
    CHECK(scene.IsStepName("IK_2", "IK_2"));
    CHECK(scene.IsStepName("Floor", "Floor"));

    auto empty = UniqueRetargetStepName(scene.registry, scene.access, scene.Asset(), "");
    CHECK(!empty && empty.Error() == ErrorCode::InvalidArgument);
}

TEST(PoseRetargetEdit_AddsTheDefaultSteps) {
    EditScene scene;
    REQUIRE(scene.ready);
    // 두 번째에는 이름만 다르다.
    const struct {
        usize first;
        StringView names[4];
    } rounds[] = {
        {0, {"Pelvis", "Chains", "IK", "Root Motion"}},
        {4, {"Pelvis_1", "Chains_1", "IK_1", "Root Motion_1"}},
    };
    for (const auto& round : rounds) {
        REQUIRE(AddDefaultRetargetSteps(scene.registry, scene.access, scene.Asset()));
        const Span<const ObjectHandle> steps = scene.Retarget().steps.View();
        REQUIRE(steps.Size() == round.first + 4);
        const auto* const pelvis =
            asset_test::Pointer<PelvisRetargetStepDefinition>(scene.registry, steps[round.first]);
        const auto* const chains = asset_test::Pointer<ChainRetargetStepDefinition>(
            scene.registry, steps[round.first + 1]);
        const auto* const ik =
            asset_test::Pointer<IkRetargetStepDefinition>(scene.registry, steps[round.first + 2]);
        const auto* const root =
            asset_test::Pointer<RootMotionStepDefinition>(scene.registry, steps[round.first + 3]);
        REQUIRE(pelvis != nullptr);
        REQUIRE(chains != nullptr);
        REQUIRE(ik != nullptr);
        REQUIRE(root != nullptr);
        CHECK(pelvis->name == scene.Intern(round.names[0]));
        CHECK(chains->name == scene.Intern(round.names[1]));
        CHECK(ik->name == scene.Intern(round.names[2]));
        CHECK(root->name == scene.Intern(round.names[3]));
        CHECK(chains->settings.chains.Size() == 6);
        CHECK(ik->settings.chains.Size() == 4);
    }

    CHECK(scene.Issues().IsEmpty());
    const auto made = scene.Build();
    REQUIRE(made.Get() != nullptr);
    CHECK(scene.BindTo(made).Get() != nullptr);
}

TEST(PoseRetargetEdit_FillsRowsThatOwnMemory) {
    RetargetScene scene;
    const Name names[] = {scene.Intern("a"), scene.Intern("b")};
    RetargetChainEdit edit(RetargetChainEdit::Fill{names, {}, {}, nullptr});
    test::NFailAllocator failing(scene.allocator);
    Array<ListRow> rows(failing);
    {
        ListRow row(failing);
        row.chain = names[1];
        REQUIRE(row.values.TryPushBack(7).IsOk());
        REQUIRE(rows.TryPushBack(Move(row)).IsOk());
    }

    // 자리를 잡지 못하면 목록은 그대로다.
    failing.FailFromAttempt(1);
    auto failed = edit.Rows(rows, RetargetChainRows::All);
    CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    failing.DisableFailure();
    REQUIRE(rows.Size() == 1);
    CHECK(rows[0].values.Size() == 1);

    REQUIRE(edit.Rows(rows, RetargetChainRows::All));
    REQUIRE(rows.Size() == 2);
    CHECK(rows[0].chain == names[1]);
    REQUIRE(rows[0].values.Size() == 1);
    CHECK(rows[0].values[0] == 7);
    CHECK(rows[1].chain == names[0]);
    CHECK(rows[1].values.IsEmpty());

    // 이름 저장소가 없으면 이름을 만들지 못한다.
    CHECK(edit.IsFilling());
    auto name = edit.Intern("hand_l");
    CHECK(!name && name.Error() == ErrorCode::NotReady);
}

} // namespace rocks
