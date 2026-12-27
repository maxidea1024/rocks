#include "../../IkRig/Tests/IkRigTestSupport.h"
#include "RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/AdditivePoseStepDefinition.generated.h>
#include <PoseRetarget/AlignPoleStepDefinition.generated.h>
#include <PoseRetarget/BlendToSourceGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainGoalStepDefinition.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/CopySourcePoseStepDefinition.generated.h>
#include <PoseRetarget/FilterBoneStepDefinition.generated.h>
#include <PoseRetarget/FloorGoalStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/OffsetGoalStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PinBoneStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetarget/ScaleGoalStepDefinition.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.generated.h>
#include <PoseRetarget/StretchChainStepDefinition.generated.h>
#include <PoseRetarget/StrideWarpGoalStepDefinition.generated.h>
#include <PoseRetarget/WeaponGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <TestSupport/Test.h>

// 프로필을 켠 실행 사본의 시험이다(Docs/Design/PoseRetarget 5.2·5.6절).
namespace rocks {

namespace retarget_profile_tests_file {

using namespace retarget_test;
using ik_test::RigWarnings;
using pose_retarget_fixture::TestLiftGoalStepDefinition;
using pose_retarget_fixture::TestLiftStepDefinition;
using All = AllRetargetSteps;

// 프로필의 값 하나와, 같은 값을 에셋에 바로 적는 길이다.
struct ChangeCase {
    StringView step;
    StringView chain;
    StringView field;
    StringView value;
    void (*set)(const All& steps, Name name) noexcept;
    // set에 줄 이름이다.
    StringView name = {};
};

// 켠 프로필이 어느 것이고 마지막이 어느 것인지 보는 장면이다. 프로필 i는 step "P<i>"의 LOD와 step
// "Last"의 LOD를 i로 바꾼다.
class OrderScene : public RetargetProfileScene {
public:
    static constexpr uint32 ProfileCount = 8;
    static constexpr int32 Off = -1;

    enum Number : uint32 {
        Base,
        Middle,
        Top,
        Other,
        LoopA,
        LoopB,
        Self,
        Lost,
    };

    OrderScene() noexcept {
        constexpr StringView Names[ProfileCount][2] = {
            {"Base", ""},       {"Middle", "Base"}, {"Top", "Middle"}, {"Other", ""},
            {"LoopA", "LoopB"}, {"LoopB", "LoopA"}, {"Self", "Self"},  {"Lost", "Missing"},
        };
        for (uint32 index = 0; index <= ProfileCount; ++index) {
            auto* const step = AddStep<TestLiftStepDefinition>();
            if (!ready) {
                return;
            }

            StringBuilder<8> name(env.allocator);
            name.AppendFormat("P{}", index);
            step->bone = Intern("head");
            step->name = Intern(index == ProfileCount ? StringView("Last") : name.View());
        }

        for (uint32 index = 0; index < ProfileCount; ++index) {
            (void)AddProfile(Names[index][0], Names[index][1]);
            StringBuilder<8> name(env.allocator);
            StringBuilder<8> value(env.allocator);
            name.AppendFormat("P{}", index);
            value.AppendFormat("{}", index);
            Override(index, name.View(), "", "lodLimit", value.View());
            Override(index, "Last", "", "lodLimit", value.View());
        }
    }

    // made에서 켜진 프로필이 active뿐이고 마지막이 last인지다.
    bool Has(const SharedPtr<const RetargetTemplate>& made, std::initializer_list<uint32> active,
             int32 last) noexcept {
        if (made.Get() == nullptr || made->steps.Size() != ProfileCount + 1) {
            return false;
        }

        for (uint32 index = 0; index < ProfileCount; ++index) {
            int32 wanted = Off;
            for (const uint32 one : active) {
                wanted = one == index ? static_cast<int32>(index) : wanted;
            }

            if (made->steps[index].lodLimit != wanted) {
                return false;
            }
        }

        return made->steps[ProfileCount].lodLimit == last;
    }
};

} // namespace retarget_profile_tests_file

using namespace retarget_profile_tests_file;

// 프로필로 바꾼 결과가 에셋에 그 값을 바로 적은 결과와 bit까지 같다. 에셋은 그대로다.
TEST(RetargetProfile_MatchesValuesWrittenInTheAsset) {
    const ChangeCase cases[] = {
        {"Pelvis", "", "settings.localOffset.x", "7",
         [](const All& all, Name) noexcept { all.pelvis->settings.localOffset.x = 7.0f; }},
        {"Chains", "arm_l", "rotationMode", "CopyLocal",
         [](const All& all, Name) noexcept {
             all.chains->settings.chains[1].rotationMode = RetargetRotationMode::CopyLocal;
         }},
        {"Chains", "leg_r", "isEnabled", "false",
         [](const All& all, Name) noexcept { all.chains->settings.chains[4].isEnabled = false; }},
        {"Stretch", "spine", "lengthScale", "1.5",
         [](const All& all, Name) noexcept { all.stretch->settings.chains[0].lengthScale = 1.5f; }},
        {"Pole", "ARM_L", "angleOffset", "-30",
         [](const All& all, Name) noexcept { all.pole->settings.chains[0].angleOffset = -30.0f; }},
        {"IK", "arm_l", "isEnabled", "false",
         [](const All& all, Name) noexcept { all.ik->settings.chains[0].isEnabled = false; }},
        {"Pin", "", "settings.pins[0].to", "head",
         [](const All& all, Name name) noexcept { all.pin->settings.pins[0].to = name; }, "head"},
        {"Copy", "", "settings.startBone", "clavicle_l",
         [](const All& all, Name name) noexcept { all.copy->settings.startBone = name; },
         "clavicle_l"},
        {"Filter", "", "isEnabled", "false",
         [](const All& all, Name) noexcept { all.filter->isEnabled = false; }},
        {"Additive", "", "settings.alpha", "1",
         [](const All& all, Name) noexcept { all.additive->settings.alpha = 1.0f; }},
        {"Root", "", "settings.globalOffset.y", "9",
         [](const All& all, Name) noexcept { all.root->settings.globalOffset.y = 9.0f; }},
        {"Goal", "arm_l", "offset.z", "12",
         [](const All& all, Name) noexcept { all.goal->settings.chains[0].offset.z = 12.0f; }},
        {"Blend", "arm_l", "blendToSource", "0.7",
         [](const All& all, Name) noexcept { all.blend->settings.chains[0].blendToSource = 0.7f; }},
        {"Offset", "", "isEnabled", "false",
         [](const All& all, Name) noexcept { all.offset->isEnabled = false; }},
        {"Scale", "leg_l", "scaleHorizontal", "0.2",
         [](const All& all, Name) noexcept {
             all.scale->settings.chains[0].scaleHorizontal = 0.2f;
         }},
        {"Weapon", "", "settings.leftHandAlpha", "1",
         [](const All& all, Name) noexcept { all.weapon->settings.leftHandAlpha = 1.0f; }},
        {"Stride", "", "settings.directionSource", "Goals",
         [](const All& all, Name) noexcept {
             all.stride->settings.directionSource = StrideDirectionSource::Goals;
         }},
        {"Plant", "leg_l", "speedCurve", "speed_other",
         [](const All& all, Name name) noexcept {
             all.plant->settings.chains[0].speedCurve = name;
         },
         "speed_other"},
        {"Floor", "leg_r", "foot.toe", "20",
         [](const All& all, Name) noexcept { all.floor->settings.chains[0].foot.toe = 20.0f; }},
    };
    for (const ChangeCase& one : cases) {
        RetargetProfileScene scene;
        const All steps(scene);
        REQUIRE(steps.ready);
        scene.NameSteps(steps);
        // 목표 step이 옮기는 손이라야 그 목표를 끈 것이 보인다.
        steps.ik->settings.chains[0].chain = scene.Intern("arm_l");
        const uint32 profile = scene.AddProfile("Changed");
        scene.Override(profile, one.step, one.chain, one.field, one.value);
        REQUIRE(scene.ready);
        CHECK(scene.Issues().IsEmpty());
        const Array<Transform3f> before = scene.Play(scene.Build());
        const Array<Transform3f> changed = scene.Play(scene.BuildWith({"Changed"}));
        CHECK(!changed.IsEmpty() && !SamePoses(before, changed));
        CHECK(SamePoses(before, scene.Play(scene.Build())));
        one.set(steps, scene.Intern(one.name));
        CHECK(SamePoses(scene.Play(scene.Build()), changed));
        CHECK(scene.ready);
    }
}

// parent가 먼저이고, 이미 켠 것은 다시 켜지 않고, 같은 칸은 뒤의 것이 이긴다.
TEST(RetargetProfile_ActivatesParentsFirstAndOnce) {
    using Order = OrderScene;
    Order scene;
    REQUIRE(scene.ready);
    CHECK(scene.Has(scene.BuildWith({}), {}, Order::Off));
    CHECK(scene.Has(scene.BuildWith({"Base"}), {Order::Base}, Order::Base));
    CHECK(
        scene.Has(scene.BuildWith({"Top"}), {Order::Base, Order::Middle, Order::Top}, Order::Top));
    CHECK(scene.Has(scene.BuildWith({"Top", "Base"}), {Order::Base, Order::Middle, Order::Top},
                    Order::Top));
    CHECK(scene.Has(scene.BuildWith({"Base", "Middle"}), {Order::Base, Order::Middle},
                    Order::Middle));
    CHECK(scene.Has(scene.BuildWith({"Other", "Middle"}),
                    {Order::Base, Order::Middle, Order::Other}, Order::Middle));
    CHECK(scene.Has(scene.BuildWith({"Middle", "Other"}),
                    {Order::Base, Order::Middle, Order::Other}, Order::Other));
    CHECK(scene.Has(scene.BuildWith({"Other", "Base", "OTHER"}), {Order::Base, Order::Other},
                    Order::Base));

    // 돌아오는 parent와 없는 parent에서는 거기서 멈춘다.
    CHECK(scene.Has(scene.BuildWith({"LoopA"}), {Order::LoopA, Order::LoopB}, Order::LoopA));
    CHECK(scene.Has(scene.BuildWith({"LoopB"}), {Order::LoopA, Order::LoopB}, Order::LoopB));
    CHECK(scene.Has(scene.BuildWith({"Self"}), {Order::Self}, Order::Self));
    CHECK(scene.Has(scene.BuildWith({"Lost"}), {Order::Lost}, Order::Lost));
    CHECK(scene.ready);
}

// 고르지 않으면 기본으로 켜는 것을 목록의 차례대로 켠다. 고르면 기본은 보지 않는다.
TEST(RetargetProfile_ActivatesTheDefaultsInOrder) {
    using Order = OrderScene;
    Order scene;
    REQUIRE(scene.ready);
    CHECK(scene.Has(scene.Build(), {}, Order::Off));
    scene.Profile(Order::Other).isActiveByDefault = true;
    CHECK(scene.Has(scene.Build(), {Order::Other}, Order::Other));
    scene.Profile(Order::Middle).isActiveByDefault = true;
    CHECK(scene.Has(scene.Build(), {Order::Base, Order::Middle, Order::Other}, Order::Other));
    CHECK(scene.Has(scene.BuildWith({}), {}, Order::Off));
    CHECK(scene.Has(scene.BuildWith({"Lost"}), {Order::Lost}, Order::Lost));

    // 이름이 겹치면 이름으로는 앞의 것을 켠다. 이름이 없어도 기본으로는 켜진다.
    scene.Profile(Order::Lost).name = scene.Intern("Base");
    CHECK(scene.Has(scene.BuildWith({"Base"}), {Order::Base}, Order::Base));
    scene.Profile(Order::Lost).name = Name{};
    scene.Profile(Order::Lost).isActiveByDefault = true;
    CHECK(scene.Has(scene.Build(), {Order::Base, Order::Middle, Order::Other, Order::Lost},
                    Order::Lost));
    CHECK(scene.ready);
}

// 사본은 켠 프로필의 이름을 켠 차례로 갖는다.
TEST(RetargetProfile_TheTemplateNamesItsProfiles) {
    using Order = OrderScene;
    Order scene;
    REQUIRE(scene.ready);
    const auto names = [&](const SharedPtr<const RetargetTemplate>& made,
                           std::initializer_list<StringView> wanted) noexcept {
        if (made.Get() == nullptr || made->profiles.Size() != wanted.size()) {
            return false;
        }

        usize index = 0;
        for (const StringView name : wanted) {
            if (made->profiles[index++] != scene.Intern(name)) {
                return false;
            }
        }

        return true;
    };
    CHECK(names(scene.BuildWith({}), {}));
    CHECK(names(scene.BuildWith({"Other", "Top"}), {"Other", "Base", "Middle", "Top"}));
    CHECK(names(scene.BuildWith({"Top", "Base"}), {"Base", "Middle", "Top"}));
    scene.Profile(Order::Other).isActiveByDefault = true;
    CHECK(names(scene.Build(), {"Other"}));
    CHECK(scene.ready);
}

// 켠 프로필이 하나도 값을 적지 않은 step은 에셋의 값 그대로이고, 이름이 겹친 step은 모두 바뀐다.
TEST(RetargetProfile_ChangesTheStepsOfTheName) {
    RetargetProfileScene scene;
    TestLiftStepDefinition* lifts[4];
    for (auto*& lift : lifts) {
        lift = scene.AddStep<TestLiftStepDefinition>();
        REQUIRE(scene.ready);
        lift->bone = scene.Intern("head");
    }

    lifts[0]->name = lifts[1]->name = scene.Intern("Lift");
    lifts[2]->name = scene.Intern("Other");
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "lift", "", "lodLimit", "1");
    scene.Override(profile, "", "", "lodLimit", "2");
    REQUIRE(scene.ready);
    const auto made = scene.BuildWith({"Near"});
    REQUIRE(made.Get() != nullptr && made->steps.Size() == 4);
    CHECK(made->steps[0].lodLimit == 1 && made->steps[1].lodLimit == 1);
    CHECK(made->steps[2].lodLimit == EveryRetargetLod);
    CHECK(made->steps[3].lodLimit == EveryRetargetLod);
}

TEST(RetargetProfile_TurnsStepsOnAndOff) {
    RetargetProfileScene scene;
    auto* const lift = scene.AddStep<TestLiftStepDefinition>();
    auto* const ik = scene.AddStep<IkRetargetStepDefinition>();
    REQUIRE(scene.ready);
    auto* const goal = scene.AddGoalStep<TestLiftGoalStepDefinition>(1);
    REQUIRE(scene.ready);
    lift->bone = scene.Intern("head");
    lift->name = scene.Intern("Lift");
    lift->isEnabled = false;
    ik->name = scene.Intern("IK");
    goal->name = scene.Intern("Goal");
    goal->isEnabled = false;
    scene.Override(scene.AddProfile("On"), "Lift", "", "isEnabled", "true");
    scene.Override(scene.AddProfile("Off"), "IK", "", "isEnabled", "false");
    scene.Override(scene.AddProfile("Goal"), "Goal", "", "isEnabled", "true");
    REQUIRE(scene.ready);
    const auto base = scene.BuildWith({});
    REQUIRE(base.Get() != nullptr && base->steps.Size() == 1 && base->steps[0].index == 1);
    const auto on = scene.BuildWith({"On"});
    REQUIRE(on.Get() != nullptr && on->steps.Size() == 2 && on->steps[0].index == 0);
    const auto both = scene.BuildWith({"On", "Off"});
    REQUIRE(both.Get() != nullptr && both->steps.Size() == 1 && both->steps[0].index == 0);
    const auto withGoal = scene.BuildWith({"Goal"});
    CHECK(!SamePoses(scene.Play(base), scene.Play(withGoal)));

    // 켠 값은 프로필의 다른 값과 함께 쓴다. 다른 모듈의 step도 같다.
    scene.Override(0, "Lift", "", "height", "25");
    const Array<Transform3f> high = scene.Play(scene.BuildWith({"On"}));
    CHECK(!SamePoses(scene.Play(on), high));
    lift->isEnabled = true;
    lift->height = 25.0f;
    CHECK(SamePoses(scene.Play(scene.BuildWith({})), high));
    CHECK(scene.ready);
}

TEST(RetargetProfile_ChangesTheRetargetPoses) {
    RetargetProfileScene scene;
    REQUIRE(scene.ready);
    PoseRetarget& retarget = scene.Retarget();
    for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
        // 이름이 없는 pose는 아무도 부르지 못한다.
        scene.AddPose(side, "", "head", 3.0f);
        scene.AddPose(side, "Usual", "head", 1.0f);
        scene.AddPose(side, "Bent", "head", 2.0f);
    }

    const Name usual = retarget.sourcePose = retarget.targetPose = scene.Intern("Usual");
    const Name bent = scene.Intern("Bent");
    RetargetProfile& source = scene.Profile(scene.AddProfile("Source"));
    source.changesSourcePose = true;
    source.sourcePose = source.targetPose = bent;
    RetargetProfile& target = scene.Profile(scene.AddProfile("Target"));
    target.changesTargetPose = true;
    target.sourcePose = target.targetPose = bent;
    RetargetProfile& plain = scene.Profile(scene.AddProfile("Plain"));
    plain.changesSourcePose = plain.changesTargetPose = true;
    RetargetProfile& lost = scene.Profile(scene.AddProfile("Lost"));
    lost.changesSourcePose = lost.changesTargetPose = true;
    lost.sourcePose = lost.targetPose = scene.Intern("Missing");
    REQUIRE(scene.ready);
    const struct {
        StringView profiles[2];
        Name source;
        Name target;
    } cases[] = {
        {{"Source", "Source"}, bent, usual},
        {{"Target", "Target"}, usual, bent},
        {{"Source", "Target"}, bent, bent},
        // 이름을 비우면 기준 pose이고, 없는 pose면 바꾸지 않는다.
        {{"Source", "Plain"}, Name{}, Name{}},
        {{"Plain", "Target"}, Name{}, bent},
        {{"Lost", "Lost"}, usual, usual},
        {{"Source", "Lost"}, bent, usual},
    };
    for (const auto& one : cases) {
        const auto made = scene.BuildWith({one.profiles[0], one.profiles[1]});
        REQUIRE(made.Get() != nullptr);
        CHECK(made->source.pose.name == one.source);
        CHECK(made->target.pose.name == one.target);
        CHECK(made->source.pose.pelvisOffset.z ==
              (one.source == bent ? 2.0f : (one.source == usual ? 1.0f : 0.0f)));
    }

    CHECK(scene.ready);
}

// 없는 이름은 알리고 건너뛴다. 에셋의 잘못은 달라고 할 때만 알린다.
TEST(RetargetProfile_WarnsUnknownNames) {
    OrderScene scene;
    scene.AddStepHandle(ObjectHandle{});
    REQUIRE(scene.ready);
    scene.Profile(OrderScene::Lost).parent = Name{};
    scene.Profile(OrderScene::Self).parent = Name{};
    scene.Profile(OrderScene::LoopA).parent = Name{};
    for (const bool warnsIssues : {true, false}) {
        RigWarnings warnings;
        REQUIRE(warnings.ready);
        const auto made = scene.BuildWith({"Gone", "Base", ""}, warnsIssues);
        REQUIRE(made.Get() != nullptr);
        CHECK(scene.Has(made, {OrderScene::Base}, OrderScene::Base));
        CHECK(warnings.CountWith("there is no profile \"Gone\"") == 1);
        CHECK(warnings.CountWith("there is no profile \"None\"") == 1);
        CHECK(warnings.CountWith("the step entry is empty") == (warnsIssues ? 1 : 0));
        CHECK(warnings.Count() == (warnsIssues ? 3 : 2));
    }

    CHECK(scene.ready);
}

// 쓰지 못한 값은 건너뛰고 나머지는 쓴다.
TEST(RetargetProfile_SkipsWrongValues) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    const uint32 profile = scene.AddProfile("Wrong");
    scene.Override(profile, "Chains", "arm_l", "rotationAlpha", "high");
    scene.Override(profile, "Chains", "tail", "rotationAlpha", "0.1");
    scene.Override(profile, "Chains", "arm_l", "missing", "0.1");
    scene.Override(profile, "Chains", "", "settings.chains[9].rotationAlpha", "0.1");
    scene.Override(profile, "Chains", "arm_l", "chain", "arm_r");
    scene.Override(profile, "Chains", "arm_r", "rotationAlpha", "0.5");
    REQUIRE(scene.ready);
    const Array<Transform3f> changed = scene.Play(scene.BuildWith({"Wrong"}));
    CHECK(!SamePoses(scene.Play(scene.Build()), changed));
    steps.chains->settings.chains[2].rotationAlpha = 0.5f;
    CHECK(SamePoses(scene.Play(scene.Build()), changed));
    CHECK(scene.ready);
}

// 사본도 원래의 rig와 목표 step을 가리킨다.
TEST(RetargetProfile_KeepsTheReferencesOfTheStep) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    scene.Override(scene.AddProfile("Less"), "IK", "arm_r", "positionAlpha", "0.5");
    const auto withIk = scene.BindTo(scene.BuildWith({"Less"}));
    REQUIRE(withIk.Get() != nullptr);
    CHECK(withIk->Steps().Size() == All::StepCount);

    // 원본 rig에는 목표가 없어 IK step이 쉰다.
    scene.Link<IkRetargetStepDefinition>(scene.StepHandle(All::Ik), steps.ik->rig,
                                         scene.assets[RetargetAssetScene::SourcePackage]);
    REQUIRE(scene.ready);
    const auto without = scene.BindTo(scene.BuildWith({"Less"}));
    REQUIRE(without.Get() != nullptr);
    CHECK(without->Steps().Size() == All::StepCount - 1);
}

// 사본은 에셋에 남지 않는다. 에셋에 같은 이름의 객체가 있어도 된다.
TEST(RetargetProfile_LeavesNothingInTheAsset) {
    OrderScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle taken = asset_test::Make<TestLiftStepDefinition>(
        scene.registry, GeneratedType<TestLiftStepDefinition>::Id(), scene.Asset(),
        "ProfileStep_0");
    REQUIRE(!taken.IsNull());
    for (uint32 time = 0; time < 2; ++time) {
        CHECK(scene.Has(scene.BuildWith({"Base"}), {OrderScene::Base}, OrderScene::Base));
        CHECK(scene.Issues().Size() == 4);
        const auto isTaken =
            scene.registry.IsNameTaken(scene.access, scene.Asset(), "ProfileStep_1");
        CHECK(isTaken && !isTaken.Value());
    }

    CHECK(scene.registry.Collect(scene.access));
    CHECK(scene.ready);
}

// 지운 목표 step을 가리키는 step은 사본을 만들지 못해 에셋의 값으로 만든다.
TEST(RetargetProfile_KeepsTheAssetValuesWhenTheStepCannotBeCopied) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    const uint32 profile = scene.AddProfile("Near");
    scene.Override(profile, "IK", "", "lodLimit", "1");
    scene.Override(profile, "Pole", "", "lodLimit", "2");
    REQUIRE(scene.ready);
    REQUIRE(scene.registry.Discard(scene.access, steps.ik->goalSteps.View()[All::Offset]));
    const auto made = scene.BuildWith({"Near"});
    REQUIRE(made.Get() != nullptr && made->steps.Size() == All::StepCount);
    CHECK(made->steps[All::Ik].lodLimit == EveryRetargetLod);
    CHECK(made->steps[All::Pole].lodLimit == 2);

    // 검사를 부르지 않아도 알린다.
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    REQUIRE(scene.BuildWith({"Near"}, false).Get() != nullptr);
    CHECK(warnings.Count() == 1);
    CHECK(warnings.CountWith("the step can't be copied, so the profiles don't change it") == 1);
    CHECK(warnings.CountWith("(steps[4])") == 1);
    CHECK(scene.ready);
}

// step과 그 안의 목표 step을 함께 바꾸면 사본 둘이 함께 산다. 쿠킹한 에셋에서도 같다.
TEST(RetargetProfile_ChangesAStepAndItsGoalStep) {
    for (const PackageKind kind : {PackageKind::Editor, PackageKind::Cooked}) {
        RetargetProfileScene scene(kind);
        const All steps(scene);
        REQUIRE(steps.ready);
        scene.NameSteps(steps);
        const uint32 profile = scene.AddProfile("Both");
        scene.Override(profile, "IK", "", "lodLimit", "3");
        scene.Override(profile, "Goal", "arm_l", "offset.z", "12");
        scene.Override(profile, "Offset", "leg_r", "globalOffset.z", "9");
        REQUIRE(scene.ready);
        const auto made = scene.BuildWith({"Both"});
        REQUIRE(made.Get() != nullptr && made->steps.Size() == All::StepCount);
        CHECK(made->steps[All::Ik].lodLimit == 3);
        const Array<Transform3f> changed = scene.Play(made);
        steps.goal->settings.chains[0].offset.z = 12.0f;
        steps.offset->settings.chains[0].globalOffset.z = 9.0f;
        CHECK(SamePoses(scene.Play(scene.Build()), changed));
        CHECK(scene.ready);
    }
}

// 회전은 네 성분을 적는다. 길이는 step이 맞춘다.
TEST(RetargetProfile_ChangesRotationsByComponent) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    const uint32 profile = scene.AddProfile("Turned");
    scene.Override(profile, "Pelvis", "", "settings.localRotationOffset.z", "2");
    scene.Override(profile, "Pelvis", "", "settings.localRotationOffset.w", "2");
    REQUIRE(scene.ready);
    CHECK(scene.Issues().IsEmpty());
    const Array<Transform3f> changed = scene.Play(scene.BuildWith({"Turned"}));
    CHECK(!SamePoses(scene.Play(scene.Build()), changed));
    steps.pelvis->settings.localRotationOffset = Quatd(0.0, 0.0, 2.0, 2.0);
    CHECK(SamePoses(scene.Play(scene.Build()), changed));
    CHECK(scene.ready);
}

// 경고에는 에셋의 이름이 있다. 이름이 없으면 에셋의 id다.
TEST(RetargetProfile_NamesTheAssetInWarnings) {
    RetargetProfileScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle named = asset_test::Make<PoseRetarget>(
        scene.registry, GeneratedType<PoseRetarget>::Id(), scene.Asset(), "Named");
    REQUIRE(!named.IsNull());
    RigWarnings warnings;
    REQUIRE(warnings.ready);
    REQUIRE(scene.BuildWith({"Gone"}).Get() != nullptr);
    CHECK(warnings.CountWith("Pose Retarget (5e570000-") == 1);
    CHECK(!BuildRetargetTemplate(scene.registry, scene.access, named, scene.env.allocator));
    CHECK(warnings.CountWith("Pose Retarget (Named): no IK Rig is set") == 2);
}

} // namespace rocks
