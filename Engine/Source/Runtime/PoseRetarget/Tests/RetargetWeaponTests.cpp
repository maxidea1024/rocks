#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/WeaponGoalStep.h"
#include "RetargetIkScene.h"
#include "RetargetUeGoals.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <TestSupport/Test.h>

// 두 손의 목표를 무기에 맞추는 step이다(Docs/Design/PoseRetarget 4.2절).
namespace rocks::retarget_weapon_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

// UE 뼈대의 이름을 쓰는 무기 본을 대상에 더한 장면이다. 총의 IK 본은 루트 아래에 있고, 두 손의 IK
// 본은 그 아래에 있다.
class WeaponScene : public IkScene {
public:
    explicit WeaponScene(uint64 seed) noexcept : IkScene(seed) {
        const int32 ikRoot = static_cast<int32>(target.Add("ik_hand_root", 0, Vec3(0, 0, 50)));
        const int32 gun = static_cast<int32>(
            target.Add("ik_hand_gun", ikRoot, Vec3(20, 30, 40), Turned(), Vec3::One() * 1.5f));
        (void)target.Add("ik_hand_l", gun, Vec3(5, -20, 3), Turned());
        (void)target.Add("ik_hand_r", gun, Vec3(-2, 1, 4), Turned());
        for (const StringView side : {"l", "r"}) {
            const bool isLeft = side == StringView("l");
            const int32 hand = static_cast<int32>(target.Find(isLeft ? "hand_l" : "hand_r"));
            const int32 attach = static_cast<int32>(target.Add(
                isLeft ? "hand_attach_l" : "hand_attach_r", hand, Vec3(4, 0, 0), Turned()));
            (void)target.Add(isLeft ? "weapon_l" : "weapon_r", attach, Vec3(2, 1, 0));
        }

        settings.leftHandBone = Intern("hand_l");
        settings.rightHandBone = Intern("hand_r");
        settings.ikHandGunBone = Intern("ik_hand_gun");
        settings.leftIkHandBone = Intern("ik_hand_l");
        settings.rightIkHandBone = Intern("ik_hand_r");
        settings.leftWeaponBone = Intern("weapon_l");
        settings.rightWeaponBone = Intern("weapon_r");
        settings.leftHandAttachBone = Intern("hand_attach_l");
        settings.rightHandAttachBone = Intern("hand_attach_r");
        AddLimbGoals();
    }

    bool BindWeapon() noexcept {
        AddGoalStep(WeaponGoalStep(settings, allocator).CloneUnbound(allocator));
        return BindWithIk();
    }

    // 무기 step을 뺀 풀이의 결과를 out에 담는다. 같은 씨앗이라 나머지는 모두 같다.
    static bool RunWithoutWeapon(uint64 seed, Array<Transform3d>& out) noexcept {
        WeaponScene scene(seed);
        if (!scene.BindWithIk()) {
            return false;
        }

        scene.PoseSource();
        (void)scene.Run();
        return scene.ready && out.TryAppend(scene.result.View()).IsOk();
    }

    Vec3d Before(StringView bone) noexcept {
        return before[target.Find(bone)].translation;
    }

    const Transform3d& After(StringView bone) noexcept {
        return result[target.Find(bone)];
    }

    WeaponGoalStepSettings settings;

private:
    Quat Turned() noexcept {
        return Quat(ik_test::RandomRotation(random));
    }
};

float Random01(RandomStream& random) noexcept {
    return static_cast<float>(random.NextDouble01());
}

} // namespace

// UE FIKRetargetWeaponGoalOp::Run의 식이다. 총의 자리는 UE와 달리 지금 자리에서 alpha로 섞는다
// (1.5절).
TEST(RetargetWeapon_MovesTheGoalsToTheGun) {
    RandomStream random(31);
    for (uint64 round = 0; round < 40; ++round) {
        WeaponScene scene(400 + round);
        Array<Transform3d> plain(scene.allocator);
        REQUIRE(WeaponScene::RunWithoutWeapon(400 + round, plain));
        WeaponGoalStepSettings& settings = scene.settings;
        settings.scalesWeapon = false;
        settings.alpha = round % 3 == 0 ? 1.0f : Random01(random);
        settings.gunHandAlpha = Random01(random);
        settings.leftHandAlpha = round % 4 == 0 ? 1.0f : Random01(random);
        settings.rightHandAlpha = round % 4 == 1 ? 0.0f : Random01(random);
        REQUIRE(scene.BindWeapon());
        CHECK(scene.binding->Issues().IsEmpty());
        scene.PoseSource();
        CHECK(scene.Run().rejectedStep == RetargetResult::None);

        const double alpha = static_cast<double>(settings.alpha);
        const Vec3d between = Lerp(scene.Before("hand_l"), scene.Before("hand_r"),
                                   static_cast<double>(settings.gunHandAlpha));
        const Vec3d gun = Lerp(scene.Before("ik_hand_gun"), between, alpha);
        CHECK(ik_test::NearPoint(gun, scene.After("ik_hand_gun").translation, 1.0e-3));
        // 두 손의 IK 본은 총에 붙어 함께 옮겨 간다.
        const Vec3d shift = gun - scene.Before("ik_hand_gun");
        const struct {
            StringView hand;
            StringView ikHand;
            float alpha;
        } sides[] = {
            {"hand_l", "ik_hand_l", settings.leftHandAlpha},
            {"hand_r", "ik_hand_r", settings.rightHandAlpha},
        };
        for (const auto& side : sides) {
            const Vec3d wanted = scene.Before(side.ikHand) + shift;
            CHECK(ik_test::NearPoint(wanted, scene.After(side.ikHand).translation, 1.0e-3));
            const double weight = alpha * static_cast<double>(side.alpha);
            const Transform3d& goal = plain[scene.target.Find(side.hand)];
            CHECK(ik_test::NearPoint(Lerp(goal.translation, wanted, weight),
                                     scene.After(side.hand).translation, 2.0e-3));
            const Quatd& rotation = scene.before[scene.target.Find(side.ikHand)].rotation;
            CHECK(ik_test::NearRotation(BlendGoalLikeUe(goal.rotation, rotation, weight),
                                        scene.After(side.hand).rotation, 1.0e-4));
        }
    }
}

TEST(RetargetWeapon_RotatesTheHandsWithTheGun) {
    WeaponScene scene(32);
    REQUIRE(scene.BindWeapon());
    scene.PoseSource();
    (void)scene.Run();
    CHECK(ik_test::NearRotation(scene.After("ik_hand_l").rotation, scene.After("hand_l").rotation,
                                1.0e-4));
    CHECK(ik_test::NearRotation(scene.After("ik_hand_r").rotation, scene.After("hand_r").rotation,
                                1.0e-4));
    CHECK(ik_test::NearPoint(scene.After("ik_hand_l").translation,
                             scene.After("hand_l").translation, 1.0e-3));
}

// 기준 크기에 곱한다. 서로 부모와 자식이어도 두 번 커지지 않는다. IK를 꺼도 한다.
TEST(RetargetWeapon_ScalesTheWeapon) {
    for (const bool isIkEnabled : {true, false}) {
        WeaponScene scene(33);
        scene.settings.weaponScale = 3.0f;
        scene.settings.alpha = 0.5f;
        scene.settings.snapsIkHandGun = false;
        REQUIRE(scene.BindWeapon());
        scene.PoseSource();
        const Array<Transform3f> component = scene.source.PoseComponent();
        RetargetInput input;
        input.source = component.View();
        input.isIkEnabled = isIkEnabled;
        // 두 번 돌려도 쌓이지 않는다.
        (void)scene.Run(input);
        (void)scene.Run(input);
        for (const StringView bone : {"weapon_l", "weapon_r", "hand_attach_l", "hand_attach_r"}) {
            CHECK(Distance(scene.After(bone).scale, Vec3d::One() * 2.0) < 1.0e-4);
        }

        CHECK(Distance(scene.After("ik_hand_gun").scale, Vec3d::One() * 3.0) < 1.0e-4);
        CHECK(Distance(scene.After("hand_l").scale, Vec3d::One()) < 1.0e-4);
        // 무기에 붙은 것도 함께 커진다.
        CHECK(math::Abs(Distance(scene.After("weapon_l").translation,
                                 scene.After("hand_attach_l").translation) -
                        2.0 * Distance(scene.Before("weapon_l"), scene.Before("hand_attach_l"))) <
              1.0e-3);
        CHECK(ik_test::NearPoint(scene.Before("ik_hand_gun"),
                                 scene.After("ik_hand_gun").translation, 1.0e-3));
    }
}

// 너무 작거나 음수인 크기는 0.01배로 본다.
TEST(RetargetWeapon_LimitsTheScale) {
    WeaponScene scene(34);
    scene.settings.weaponScale = -2.0f;
    REQUIRE(scene.BindWeapon());
    (void)scene.Run();
    CHECK(Distance(scene.After("weapon_l").scale, Vec3d::One() * 0.01) < 1.0e-6);
}

TEST(RetargetWeapon_ReportsMissingBones) {
    for (const bool reports : {true, false}) {
        WeaponScene scene(35);
        scene.settings.reportsMissingBones = reports;
        scene.settings.leftWeaponBone = scene.Intern("bow");
        scene.settings.rightWeaponBone = Name{};
        scene.settings.leftIkHandBone = scene.Intern("grip");
        REQUIRE(scene.BindWeapon());
        CHECK(scene.CountIssues(Issue::MissingBone, "bow") == (reports ? 1u : 0u));
        CHECK(scene.CountIssues(Issue::MissingBone, "grip") == (reports ? 1u : 0u));
        CHECK(scene.binding->Issues().Size() == (reports ? 2u : 0u));
        for (const RetargetBindIssue& issue : scene.binding->Issues()) {
            CHECK(!issue.isResting);
            CHECK(issue.goalStep == 0);
        }

        scene.PoseSource();
        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        CHECK(ik_test::NearPoint(scene.After("ik_hand_r").translation,
                                 scene.After("hand_r").translation, 1.0e-3));
        CHECK(Distance(scene.After("ik_hand_l").translation, scene.After("hand_l").translation) >
              0.1);
    }
}

// 손이 없거나 가상 본이면 총을 옮기지 않는다.
TEST(RetargetWeapon_KeepsTheGunWithoutBothHands) {
    WeaponScene scene(36);
    (void)scene.target.AddVirtual("virtual_hand", static_cast<int32>(scene.target.Find("hand_l")));
    scene.settings.scalesWeapon = false;
    scene.settings.leftHandBone = scene.Intern("virtual_hand");
    REQUIRE(scene.BindWeapon());
    CHECK(scene.CountIssues(Issue::VirtualBone, "virtual_hand") == 1);
    CHECK(scene.binding->Issues().Size() == 1);
    scene.PoseSource();
    (void)scene.Run();
    CHECK(ik_test::NearPoint(scene.Before("ik_hand_gun"), scene.After("ik_hand_gun").translation,
                             1.0e-3));
    CHECK(ik_test::NearPoint(scene.After("ik_hand_r").translation,
                             scene.After("hand_r").translation, 1.0e-3));
}

// 한 손이라도 계산하지 않으면 총을 옮기지 않는다. 남은 손은 총을 따라간다.
TEST(RetargetWeapon_KeepsTheGunWhenAHandIsNotEvaluated) {
    for (const bool isLeft : {true, false}) {
        WeaponScene scene(39);
        scene.settings.scalesWeapon = false;
        REQUIRE(scene.BindWeapon());
        scene.PoseSource();
        // 손의 자식은 모두 손보다 뒤에 있다.
        const uint32 hand = scene.target.Find(isLeft ? "hand_l" : "hand_r");
        Array<bool> isLeftOut(scene.allocator);
        Array<uint16> evaluated(scene.allocator);
        REQUIRE(isLeftOut.TryResize(scene.target.Count()));
        for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
            const int32 parent = scene.target.parents[bone];
            isLeftOut[bone] =
                bone == hand || (parent >= 0 && isLeftOut[static_cast<usize>(parent)]);
            if (!isLeftOut[bone]) {
                REQUIRE(evaluated.TryPushBack(static_cast<uint16>(bone)));
            }
        }

        // 계산하지 않는 본에는 앞 프레임의 값이 있다.
        const Array<Transform3f> component = scene.source.PoseComponent();
        RetargetInput input;
        input.source = component.View();
        CHECK(scene.runner.Run(input, scene.local.View(), evaluated.View()).rejectedStep ==
              RetargetResult::None);
        const Array<Transform3d> after = scene.target.ComponentOf(scene.local.View());
        CHECK(ik_test::NearPoint(scene.Before("ik_hand_gun"),
                                 after[scene.target.Find("ik_hand_gun")].translation, 1.0e-3));
        const StringView other = isLeft ? "r" : "l";
        CHECK(ik_test::NearPoint(
            after[scene.target.Find(other == StringView("r") ? "ik_hand_r" : "ik_hand_l")]
                .translation,
            after[scene.target.Find(other == StringView("r") ? "hand_r" : "hand_l")].translation,
            1.0e-3));
    }
}

TEST(RetargetWeapon_ReportsHandsWithoutGoals) {
    WeaponScene scene(37);
    scene.settings.leftHandBone = scene.Intern("finger_l");
    // 섞지 않는 손은 목표가 없어도 된다.
    scene.settings.rightHandBone = scene.Intern("finger_r");
    scene.settings.rightHandAlpha = 0.0f;
    REQUIRE(scene.BindWeapon());
    CHECK(scene.CountIssues(Issue::HandWithoutGoal, "finger_l") == 1);
    CHECK(scene.binding->Issues().Size() == 1);
    scene.PoseSource();
    (void)scene.Run();
    CHECK(ik_test::NearPoint(scene.Before("finger_r"), scene.After("ik_hand_gun").translation,
                             1.0e-3));
}

// 할 일이 없으면 쉰다. 까닭을 적지 않는다.
TEST(RetargetWeapon_RestsWithNothingToDo) {
    for (uint32 round = 0; round < 2; ++round) {
        WeaponScene scene(38);
        if (round == 0) {
            scene.settings.alpha = 0.0f;
            scene.settings.leftWeaponBone = scene.Intern("bow");
        } else {
            scene.settings = {};
        }

        REQUIRE(scene.BindWeapon());
        CHECK(scene.binding->Issues().IsEmpty());
        Array<Transform3d> plain(scene.allocator);
        REQUIRE(WeaponScene::RunWithoutWeapon(38, plain));
        scene.PoseSource();
        (void)scene.Run();
        CHECK(NearPose(plain.View(), scene.result.View(), 1.0e-6, 1.0e-3));
    }
}

} // namespace rocks::retarget_weapon_tests_file
