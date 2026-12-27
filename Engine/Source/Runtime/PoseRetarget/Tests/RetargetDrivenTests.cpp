#include "RetargetProfileScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <IkRig/IkRig.generated.h>
#include <Platform/PlatformMath.h>
#include <Platform/Thread.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/FilterBoneStepDefinition.generated.h>
#include <PoseRetarget/FloorGoalStepDefinition.generated.h>
#include <PoseRetarget/IkRetargetStepDefinition.generated.h>
#include <PoseRetarget/OffsetGoalSettings.generated.h>
#include <PoseRetarget/PelvisRetargetSettings.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>
#include <PoseRetarget/PoseRetargetBuild.h>
#include <PoseRetarget/RetargetDrivenCopy.h>
#include <PoseRetarget/RetargetGoalStepDefinition.generated.h>
#include <PoseRetarget/RetargetRunInfo.h>
#include <PoseRetarget/RetargetRunner.h>
#include <PoseRetarget/RetargetStepDefinition.generated.h>
#include <PoseRetarget/RetargetStepDrivers.h>
#include <PoseRetarget/RetargetStepWork.h>
#include <PoseRetarget/RootMotionStepDefinition.generated.h>
#include <PoseRetarget/SpeedPlantGoalStepDefinition.generated.h>
#include <PoseRetarget/StretchChainStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftGoalStepDefinition.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.generated.h>
#include <PoseRetargetTestFixtures/TestLiftStepDefinition.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 매 프레임 바뀌는 값의 규칙의 시험이다(Docs/Design/PoseRetarget 5.2·5.6절). 칸마다의 결과는
// RetargetDrivenSweepTests.cpp가 본다.
namespace rocks {

namespace retarget_driven_tests_file {

using namespace retarget_test;
using pose_retarget_fixture::TestLiftGoalStepDefinition;
using pose_retarget_fixture::TestLiftStepDefinition;
using All = AllRetargetSteps;
using Kind = RetargetGameValueKind;
using Bound = SharedPtr<const RetargetBinding>;

// 한 프레임의 결과다.
struct Lifted {
    // 리타깃 pose에서 머리가 옮겨 간 만큼이다.
    Vec3d moved;
    Name missing;
};

// 머리를 옮기는 step 하나("Lift")뿐인 장면이다. 원본은 움직이지 않는다. 프로필 "Driven"이 있다.
class LiftScene : public RetargetProfileScene {
public:
    static constexpr uint32 Driven = 0;

    LiftScene() noexcept : lift(AddStep<TestLiftStepDefinition>()) {
        if (!ready) {
            return;
        }

        lift->name = Intern("Lift");
        lift->bone = Intern("head");
        lift->height = 10.0f;
        (void)AddProfile("Driven");
    }

    Bound BindWith(std::initializer_list<StringView> profiles) noexcept {
        const auto made = BuildWith(profiles);
        return made.Get() != nullptr ? BindTo(made) : Bound();
    }

    Lifted Run(RetargetRunner& runner, Span<const RetargetCurve> curves = {},
               Span<const RetargetGameValue> gameValues = {}, uint32 lod = 0) noexcept {
        Array<Transform3f> local(env.allocator);
        const Array<Transform3f> component = body.source.PoseComponent();
        ready = ready && local.TryResize(body.target.Count()).IsOk();
        if (!ready) {
            return {};
        }

        RetargetInput input;
        input.source = component.View();
        input.curves = curves;
        input.gameValues = gameValues;
        input.lod = lod;
        const RetargetResult result = runner.Run(input, local.View());
        ready = result.rejectedStep == RetargetResult::None;
        const uint32 head = body.target.Find("head");
        const Array<Transform3d> after = body.target.ComponentOf(local.View());
        const Array<Transform3d> before = body.target.ComponentOf(body.target.reference.View());
        return {after[head].translation - before[head].translation, result.missingGameValue};
    }

    // 새 runner로 한 프레임을 돌린다.
    Lifted RunWith(std::initializer_list<StringView> profiles,
                   Span<const RetargetCurve> curves = {},
                   Span<const RetargetGameValue> gameValues = {}, uint32 lod = 0) noexcept {
        RetargetRunner runner(env.allocator);
        const Bound bound = BindWith(profiles);
        ready = ready && bound.Get() != nullptr && runner.Bind(bound).IsOk();
        return ready ? Run(runner, curves, gameValues, lod) : Lifted{};
    }

    RetargetCurve Curve(StringView name, float value) noexcept {
        return {Intern(name), value};
    }

    TestLiftStepDefinition* lift;
};

bool Near(const Vec3d& left, const Vec3d& right) noexcept {
    return Distance(left, right) < 1.0e-3;
}

bool IsHeight(const Lifted& lifted, double height) noexcept {
    return Near(lifted.moved, Vec3d(0, 0, height));
}

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();

// 최소를 올리면 최대도 오르는 설정이다. 한 칸이 다른 칸을 바꾸므로 앞 프레임의 값이 남기 쉽다.
class DrivenRange final : public RetargetDrivenSettings {
public:
    explicit DrivenRange(Allocator& allocator) noexcept : RetargetDrivenSettings(allocator) {
    }

    float minimum = 1.0f;
    float maximum = 2.0f;

protected:
    RetargetDrivenPlace Find(Name chain, StringView field) noexcept override {
        return chain == Name{} && field == "minimum" ? RetargetDrivenPlace::Of(minimum)
                                                     : RetargetDrivenPlace{};
    }

    void Restore() noexcept override {
        minimum = 1.0f;
        maximum = 2.0f;
    }

    bool Prepare() noexcept override {
        maximum = math::Max(maximum, minimum);
        return minimum >= 0.0f;
    }
};

// 높이를 올리면 옆으로도 옮기는 설정이다.
bool PrepareOffset(OffsetGoalSettings& settings) noexcept {
    settings.globalOffset.x = math::Max(settings.globalOffset.x, settings.globalOffset.z);
    return true;
}

bool PreparePelvisOffset(PelvisRetargetSettings& settings) noexcept {
    settings.globalOffset.x = math::Max(settings.globalOffset.x, settings.globalOffset.z);
    return settings.globalOffset.z >= 0.0f;
}

} // namespace retarget_driven_tests_file

using namespace retarget_driven_tests_file;

// 커브, 게임 값, 적힌 값의 차례다. 쓸 수 없는 값은 없는 것이다.
TEST(RetargetDriven_TakesTheFirstUsableValue) {
    LiftScene scene;
    REQUIRE(scene.ready);
    const Name aim = scene.AddGameValue("aim", Kind::Number);
    scene.Drive(LiftScene::Driven, "Lift", "", "height", "lift", "aim", "30");
    REQUIRE(scene.ready);
    CHECK(scene.Issues().IsEmpty());
    const RetargetCurve curve = scene.Curve("lift", 7.0f);
    const RetargetCurve broken = scene.Curve("lift", NotANumber);
    const RetargetCurve other = scene.Curve("other", 8.0f);
    const RetargetGameValue value = RetargetGameValue::Number(aim, 5.0);
    const RetargetGameValue brokenValue =
        RetargetGameValue::Number(aim, static_cast<double>(NotANumber));
    const RetargetGameValue wrongKind = RetargetGameValue::Bool(aim, true);
    const RetargetGameValue twice[] = {brokenValue, value};
    const RetargetGameValue wrongFirst[] = {wrongKind, value};
    const struct {
        Span<const RetargetCurve> curves;
        Span<const RetargetGameValue> values;
        double height;
        bool isMissing;
    } cases[] = {
        {{&curve, 1}, {&value, 1}, 7.0, false},
        {{&curve, 1}, {}, 7.0, false},
        {{&broken, 1}, {&value, 1}, 5.0, false},
        {{&other, 1}, {&value, 1}, 5.0, false},
        {{&broken, 1}, {}, 30.0, true},
        {{}, {}, 30.0, true},
        {{}, {&brokenValue, 1}, 30.0, true},
        {{}, {&wrongKind, 1}, 30.0, true},
        // 같은 이름이 둘이면 앞의 것만 본다.
        {{}, twice, 30.0, true},
        {{}, wrongFirst, 30.0, true},
    };
    for (const auto& one : cases) {
        const Lifted lifted = scene.RunWith({"Driven"}, one.curves, one.values);
        CHECK(IsHeight(lifted, one.height));
        CHECK(lifted.missing == (one.isMissing ? aim : Name{}));
    }

    // 없는 프레임은 앞 프레임의 값이 아니라 적힌 값이다.
    RetargetRunner runner(scene.env.allocator);
    REQUIRE(runner.Bind(scene.BindWith({"Driven"})));
    CHECK(IsHeight(scene.Run(runner, {&curve, 1}), 7.0));
    CHECK(IsHeight(scene.Run(runner), 30.0));
    CHECK(IsHeight(scene.Run(runner, {}, {&value, 1}), 5.0));
    CHECK(IsHeight(scene.Run(runner), 30.0));

    // value를 비우면 에셋의 값이고, 앞의 프로필이 적었으면 그 값이다.
    REQUIRE(scene.Profile(LiftScene::Driven).overrides[0].value.TryAssign(""));
    CHECK(IsHeight(scene.RunWith({"Driven"}), 10.0));
    scene.Override(scene.AddProfile("Low"), "Lift", "", "height", "4");
    CHECK(IsHeight(scene.RunWith({"Low", "Driven"}), 4.0));
    CHECK(scene.ready);
}

// 커브만 이은 칸은 커브가 없어도 알리지 않는다. 없는 게임 값은 처음 것만 알린다.
TEST(RetargetDriven_ReportsTheFirstMissingGameValue) {
    LiftScene scene;
    REQUIRE(scene.ready);
    scene.Drive(LiftScene::Driven, "Lift", "", "height", "lift", "");
    CHECK(scene.RunWith({"Driven"}).missing == Name{});
    const Name aim = scene.AddGameValue("aim", Kind::Number);
    const Name recoil = scene.AddGameValue("recoil", Kind::Vector);
    scene.Drive(LiftScene::Driven, "Lift", "", "settings.count", "", "aim");
    scene.Drive(LiftScene::Driven, "Lift", "", "settings.offset", "", "recoil");
    CHECK(scene.RunWith({"Driven"}).missing == aim);
    const RetargetGameValue value = RetargetGameValue::Number(aim, 1.0);
    CHECK(scene.RunWith({"Driven"}, {}, {&value, 1}).missing == recoil);
    CHECK(scene.RunWith({}).missing == Name{});
    CHECK(scene.ready);
}

// 정수는 반올림한다. 칸에 들어가지 않는 값은 쓰지 않는다.
TEST(RetargetDriven_FitsTheValueIntoTheField) {
    LiftScene scene;
    REQUIRE(scene.ready);
    const Name aim = scene.AddGameValue("aim", Kind::Number);
    scene.Drive(LiftScene::Driven, "Lift", "", "settings.count", "", "aim", "4");
    REQUIRE(scene.ready);
    const struct {
        double given;
        double count;
    } counts[] = {{2.6, 3}, {2.4, 2}, {-1.6, -2}, {0.0, 0}, {1.0e12, 4}, {-1.0e12, 4}};
    for (const auto& one : counts) {
        const RetargetGameValue value = RetargetGameValue::Number(aim, one.given);
        const Lifted lifted = scene.RunWith({"Driven"}, {}, {&value, 1});
        CHECK(IsHeight(lifted, one.count * 10.0));
        CHECK(lifted.missing == Name{});
    }

    REQUIRE(scene.Profile(LiftScene::Driven).overrides[0].field.TryAssign("height"));
    for (const double large : {1.0e300, -1.0e300}) {
        const RetargetGameValue value = RetargetGameValue::Number(aim, large);
        CHECK(IsHeight(scene.RunWith({"Driven"}, {}, {&value, 1}), 4.0));
    }

    CHECK(scene.ready);
}

// 뒤의 것이 이긴다. 벡터를 이은 뒤에 한 성분만 다시 적으면 그 성분만 바뀐다.
TEST(RetargetDriven_LaterValuesReplaceEarlierOnes) {
    LiftScene scene;
    REQUIRE(scene.ready);
    scene.lift->height = 0.0f;
    const Name recoil = scene.AddGameValue("recoil", Kind::Vector);
    const Name kick = scene.AddGameValue("kick", Kind::Vector);
    const Name aim = scene.AddGameValue("aim", Kind::Number);
    scene.Drive(LiftScene::Driven, "Lift", "", "settings.offset", "", "recoil");
    const uint32 part = scene.AddProfile("Part");
    scene.Override(part, "Lift", "", "settings.offset.y", "9");
    const uint32 curved = scene.AddProfile("Curved");
    scene.Drive(curved, "Lift", "", "settings.offset.z", "lift", "", "6");
    const uint32 number = scene.AddProfile("Number");
    scene.Drive(number, "Lift", "", "settings.offset.x", "", "aim");
    scene.Drive(scene.AddProfile("Kick"), "Lift", "", "settings.offset", "", "kick");
    // 같은 프로필 안에서도 뒤의 줄이 이긴다.
    const uint32 rows = scene.AddProfile("Rows");
    scene.Drive(rows, "Lift", "", "settings.offset.x", "lift", "");
    scene.Override(rows, "Lift", "", "settings.offset.x", "8");
    scene.Drive(rows, "Lift", "", "settings.offset.z", "", "aim");
    scene.Drive(rows, "Lift", "", "settings.offset.z", "lift", "");
    REQUIRE(scene.ready);
    CHECK(scene.Issues().IsEmpty());
    const RetargetGameValue values[] = {
        RetargetGameValue::Vector(recoil, Vec3d(1, 2, 3)),
        RetargetGameValue::Vector(kick, Vec3d(-1, -2, -3)),
        RetargetGameValue::Number(aim, 20.0),
    };
    const RetargetCurve curve = scene.Curve("lift", 7.0f);
    const auto moved = [&](std::initializer_list<StringView> profiles) noexcept {
        return scene.RunWith(profiles, {&curve, 1}, values).moved;
    };
    CHECK(Near(moved({"Driven"}), Vec3d(1, 2, 3)));
    CHECK(Near(moved({"Driven", "Part"}), Vec3d(1, 9, 3)));
    CHECK(Near(moved({"Part", "Driven"}), Vec3d(1, 2, 3)));
    CHECK(Near(moved({"Driven", "Curved"}), Vec3d(1, 2, 7)));
    CHECK(Near(moved({"Curved", "Driven"}), Vec3d(1, 2, 3)));
    CHECK(Near(moved({"Driven", "Curved", "Part"}), Vec3d(1, 9, 7)));
    CHECK(Near(moved({"Driven", "Number"}), Vec3d(20, 2, 3)));
    CHECK(Near(moved({"Driven", "Kick"}), Vec3d(-1, -2, -3)));
    CHECK(Near(moved({"Kick", "Driven", "Part"}), Vec3d(1, 9, 3)));
    CHECK(Near(moved({"Rows"}), Vec3d(8, 0, 7)));
    CHECK(scene.ready);
}

// 하나하나는 쓸 수 있어도 함께 쓸 수 없으면, 그 step의 이은 칸은 모두 그 프레임에 적힌 값이다.
TEST(RetargetDriven_FallsBackTogether) {
    LiftScene scene;
    REQUIRE(scene.ready);
    scene.Drive(LiftScene::Driven, "Lift", "", "height", "lift", "");
    scene.Drive(LiftScene::Driven, "Lift", "", "settings.range.minimum", "low", "");
    scene.Drive(LiftScene::Driven, "Lift", "", "settings.range.maximum", "high", "");
    REQUIRE(scene.ready);
    CHECK(scene.Issues().IsEmpty());
    RetargetRunner runner(scene.env.allocator);
    REQUIRE(runner.Bind(scene.BindWith({"Driven"})));
    RetargetCurve curves[] = {scene.Curve("lift", 3.0f), scene.Curve("low", 5.0f),
                              scene.Curve("high", 6.0f)};
    CHECK(Near(scene.Run(runner, curves).moved, Vec3d(5, 0, 3)));
    curves[2].value = 4.0f;
    CHECK(Near(scene.Run(runner, curves).moved, Vec3d(0, 0, 10)));
    curves[1].value = 4.0f;
    CHECK(Near(scene.Run(runner, curves).moved, Vec3d(4, 0, 3)));
    CHECK(scene.ready);
}

// 디버그 표시는 LOD로 쉰 것과 이은 값이 끈 것을 가른다. 둘 다면 LOD다.
TEST(RetargetDriven_TellsWhyTheStepRests) {
    using Reason = RetargetRunInfo::RestReason;
    LiftScene scene;
    REQUIRE(scene.ready);
    scene.Drive(LiftScene::Driven, "Lift", "", "isEnabled", "on", "");
    scene.lift->lodLimit = 1;
    RetargetRunner runner(scene.env.allocator);
    const Bound bound = scene.BindWith({"Driven"});
    REQUIRE((bound.Get() != nullptr && runner.Bind(bound)));
    RetargetRunInfo info(scene.env.allocator);
    const auto rests = [&](float value, uint32 lod) noexcept {
        const RetargetCurve on = scene.Curve("on", value);
        (void)scene.Run(runner, {&on, 1}, {}, lod);
        CHECK(runner.Describe(info));
        CHECK((info.hasRun && info.goals.IsEmpty()));
        return info.resting.Size() == 1 ? Optional<Reason>(info.resting[0].reason)
                                        : Optional<Reason>();
    };
    CHECK(!rests(1.0f, 0));
    CHECK(rests(0.0f, 0) == Reason::TurnedOff);
    CHECK(rests(1.0f, 2) == Reason::PastLod);
    CHECK(rests(0.0f, 2) == Reason::PastLod);
    CHECK(!rests(1.0f, 1));
    CHECK(scene.ready);
}

// 켜고 끄는 값도 잇는다. 꺼 둔 step도 만들고, LOD로 쉬는 것은 그대로다.
TEST(RetargetDriven_TurnsTheStepOnAndOff) {
    LiftScene scene;
    REQUIRE(scene.ready);
    const Name isLifting = scene.AddGameValue("lifting", Kind::Bool);
    scene.Drive(LiftScene::Driven, "Lift", "", "isEnabled", "on", "lifting");
    scene.Override(scene.AddProfile("Off"), "Lift", "", "isEnabled", "false");
    scene.Override(scene.AddProfile("Near"), "Lift", "", "lodLimit", "1");
    REQUIRE(scene.ready);
    CHECK(scene.Issues().IsEmpty());
    const RetargetCurve half = scene.Curve("on", 0.5f);
    const RetargetCurve more = scene.Curve("on", 0.51f);
    const RetargetGameValue isOn = RetargetGameValue::Bool(isLifting, true);
    const RetargetGameValue isOff = RetargetGameValue::Bool(isLifting, false);
    for (const bool startsOn : {true, false}) {
        scene.lift->isEnabled = startsOn;
        const Lifted without = scene.RunWith({"Driven"});
        CHECK(IsHeight(without, startsOn ? 10.0 : 0.0));
        CHECK(without.missing == isLifting);
        CHECK(IsHeight(scene.RunWith({"Driven"}, {&half, 1}, {&isOn, 1}), 0.0));
        CHECK(IsHeight(scene.RunWith({"Driven"}, {&more, 1}, {&isOff, 1}), 10.0));
        CHECK(IsHeight(scene.RunWith({"Driven"}, {}, {&isOn, 1}), 10.0));
        CHECK(IsHeight(scene.RunWith({"Driven"}, {}, {&isOff, 1}), 0.0));
        CHECK(IsHeight(scene.RunWith({"Driven", "Near"}, {&more, 1}, {}, 1), 10.0));
        CHECK(IsHeight(scene.RunWith({"Driven", "Near"}, {&more, 1}, {}, 2), 0.0));
        // 쉬는 step의 값은 읽지 않는다.
        CHECK(scene.RunWith({"Driven", "Near"}, {}, {}, 2).missing == Name{});
        // 뒤에서 값만 적으면 이음이 사라진다. 꺼진 step은 만들지 않는다.
        CHECK(IsHeight(scene.RunWith({"Driven", "Off"}, {&more, 1}, {&isOn, 1}), 0.0));
        CHECK(scene.BuildWith({"Driven", "Off"})->steps.IsEmpty());
        CHECK(IsHeight(scene.RunWith({"Off", "Driven"}, {&more, 1}), 10.0));
        CHECK(IsHeight(scene.RunWith({"Off", "Driven"}), 0.0));
    }

    CHECK(scene.ready);
}

// 연결을 함께 쓰는 두 캐릭터의 값은 섞이지 않는다. 프로필을 바꾸면 사본도 새로 만든다.
TEST(RetargetDriven_KeepsTheValuesOfEachCharacter) {
    LiftScene scene;
    REQUIRE(scene.ready);
    scene.Drive(LiftScene::Driven, "Lift", "", "height", "lift", "");
    scene.Drive(scene.AddProfile("Count"), "Lift", "", "settings.count", "lift", "");
    REQUIRE(scene.ready);
    const Bound shared = scene.BindWith({"Driven"});
    const Bound other = scene.BindWith({"Count"});
    REQUIRE(shared.Get() != nullptr && other.Get() != nullptr);
    RetargetRunner left(scene.env.allocator);
    RetargetRunner right(scene.env.allocator);
    REQUIRE(left.Bind(shared));
    REQUIRE(right.Bind(shared));
    const RetargetCurve low = scene.Curve("lift", 2.0f);
    const RetargetCurve high = scene.Curve("lift", 3.0f);
    CHECK(IsHeight(scene.Run(left, {&low, 1}), 2.0));
    CHECK(IsHeight(scene.Run(right, {&high, 1}), 3.0));
    CHECK(IsHeight(scene.Run(left), 10.0));
    REQUIRE(left.SwitchProfiles(other));
    CHECK(IsHeight(scene.Run(left, {&low, 1}), 20.0));
    CHECK(IsHeight(scene.Run(left), 10.0));
    REQUIRE(left.SwitchProfiles(shared));
    CHECK(IsHeight(scene.Run(left, {&high, 1}), 3.0));
    CHECK(IsHeight(scene.Run(right, {&low, 1}), 2.0));
    CHECK(scene.ready);
}

// 다른 모듈의 목표 step의 칸도 잇는다.
TEST(RetargetDriven_DrivesTheGoalStepsOfOtherModules) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    auto* const lift = scene.AddGoalStep<TestLiftGoalStepDefinition>(All::Ik);
    REQUIRE(scene.ready);
    lift->name = scene.Intern("LiftGoals");
    lift->height = 0.0f;
    const uint32 driven = scene.AddProfile("Driven");
    scene.Drive(driven, "LiftGoals", "", "height", "lift", "");
    REQUIRE(scene.ready);
    CHECK(scene.Issues().IsEmpty());
    const RetargetCurve curve{scene.Intern("lift"), -9.0f};
    const Array<Transform3f> before = scene.Play(scene.BuildWith({"Driven"}));
    const Array<Transform3f> lowered = scene.Play(scene.BuildWith({"Driven"}), {&curve, 1});
    CHECK(SamePoses(before, scene.Play(scene.BuildWith({}))));
    lift->height = -9.0f;
    CHECK(SamePoses(lowered, scene.Play(scene.BuildWith({}))));
    CHECK(!SamePoses(before, lowered));
    CHECK(scene.ready);
}

// 줄은 사슬의 이름으로도 번호로도 적는다. 읽지 않는 줄에 이은 것은 아무것도 바꾸지 않는다.
TEST(RetargetDriven_FindsTheRowOfTheChain) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    scene.Drive(scene.AddProfile("ByName"), "Chains", "ARM_L", "rotationAlpha", "turn", "");
    scene.Drive(scene.AddProfile("ByNumber"), "Chains", "", "settings.chains[1].rotationAlpha",
                "turn", "");
    // 이름으로 이은 것을 번호로 지운다.
    const uint32 cleared = scene.AddProfile("Cleared", "ByName");
    scene.Override(cleared, "Chains", "", "settings.chains[1].rotationAlpha", "0.9");
    // 앞의 줄과 사슬이 같은 줄과, 사슬을 비운 줄이다.
    Array<RetargetChainSettings>& rows = steps.chains->settings.chains;
    REQUIRE(rows.TryPushBack(rows[1]));
    REQUIRE(rows.TryPushBack({}));
    const uint32 unread = scene.AddProfile("Unread");
    scene.Drive(unread, "Chains", "", "settings.chains[5].rotationAlpha", "turn", "");
    scene.Drive(unread, "Chains", "", "settings.chains[6].isEnabled", "turn", "");
    REQUIRE(scene.ready);
    const RetargetCurve curve{scene.Intern("turn"), 0.25f};
    const auto play = [&](StringView profile) noexcept {
        return scene.Play(scene.BuildWith({profile}, false), {&curve, 1});
    };
    const Array<Transform3f> plain = scene.Play(scene.BuildWith({}, false));
    CHECK(SamePoses(plain, play("Cleared")));
    CHECK(SamePoses(plain, play("Unread")));
    const Array<Transform3f> turned = play("ByName");
    CHECK(!SamePoses(plain, turned));
    CHECK(SamePoses(turned, play("ByNumber")));
    rows[1].rotationAlpha = 0.25f;
    CHECK(SamePoses(turned, scene.Play(scene.BuildWith({}, false))));
    CHECK(scene.ready);
}

// 세기가 0인 동안에도 기억은 바뀌어 다시 올릴 때 튀지 않는다. 끄면 기억을 지운다.
TEST(RetargetDriven_KeepsTheMemoryAtZeroAlpha) {
    const struct {
        StringView step;
        StringView chain;
        StringView field;
        bool keeps;
        // 세기가 0인 동안 기억이 보는 자세도 바뀐다. 기억이 남는지만 본다.
        bool changesInput = false;
    } cases[] = {
        {"Filter", "", "settings.alpha", true},  {"Plant", "", "settings.alpha", true},
        {"Plant", "leg_l", "alpha", true},       {"Filter", "", "isEnabled", false},
        {"Plant", "", "isEnabled", false},       {"Floor", "", "settings.alpha", true, true},
        {"Floor", "leg_r", "alpha", true, true}, {"Floor", "leg_r", "toeAlpha", true},
        {"Floor", "leg_r", "isEnabled", false},  {"Floor", "", "isEnabled", false},
    };
    constexpr uint32 OffStart = 3;
    constexpr uint32 OffEnd = 6;
    constexpr uint32 FrameCount = 8;
    for (const auto& one : cases) {
        RetargetProfileScene scene;
        const All steps(scene);
        REQUIRE(steps.ready);
        scene.NameSteps(steps);
        // 기억이 있는 step은 하나만 켠다.
        steps.filter->isEnabled = one.step == "Filter";
        steps.plant->isEnabled = one.step == "Plant";
        steps.floor->isEnabled = one.step == "Floor";
        // 리타깃 pose에서 발가락 끝이 바닥 아래라 늘 굽힌다.
        for (FloorToeSettings& toe : steps.floor->settings.toes) {
            toe.vertical = -5.0f;
        }

        // 뒤의 줄은 앞의 줄이 굽힌 발가락을 본다. 하나만 남긴다.
        REQUIRE(steps.floor->settings.toes.TryRemoveAt(1, 1));

        // 프레임마다 자세가 크게 바뀌어도 발이 풀리지 않게 한다.
        steps.plant->settings.unplantDistance = 1000.0f;
        steps.plant->settings.unplantAngle = 180.0f;
        scene.Drive(scene.AddProfile("Driven"), one.step, one.chain, one.field, "on", "");
        REQUIRE(scene.ready);
        const auto made = scene.BuildWith({"Driven"});
        REQUIRE(made.Get() != nullptr);
        const Bound bound = scene.BindTo(made);
        REQUIRE(bound.Get() != nullptr);
        RetargetRunner steady(scene.env.allocator);
        RetargetRunner faded(scene.env.allocator);
        RetargetRunner fresh(scene.env.allocator);
        REQUIRE(steady.Bind(bound));
        REQUIRE(faded.Bind(bound));
        REQUIRE(fresh.Bind(bound));
        const usize bones = scene.body.target.Count();
        Array<Transform3f> poses[] = {Array<Transform3f>(scene.env.allocator),
                                      Array<Transform3f>(scene.env.allocator),
                                      Array<Transform3f>(scene.env.allocator)};
        for (Array<Transform3f>& pose : poses) {
            REQUIRE(pose.TryResize(bones));
        }

        RandomStream random(41);
        for (uint32 frame = 0; frame < FrameCount; ++frame) {
            scene.body.source.ResetPose();
            PoseBody(scene.body.source, random, 0.4, 10.0);
            const Array<Transform3f> component = scene.body.source.PoseComponent();
            const bool isOff = frame >= OffStart && frame < OffEnd;
            const auto run = [&](RetargetRunner& runner, float on, usize index) noexcept {
                const RetargetCurve curves[] = {{scene.Intern("on"), on},
                                                {scene.Intern("speed_l"), 0.0f}};
                RetargetInput input;
                input.source = component.View();
                input.deltaSeconds = 1.0 / 30.0;
                input.curves = curves;
                CHECK(runner.Run(input, poses[index].View()).rejectedStep == RetargetResult::None);
            };
            run(steady, 1.0f, 0);
            run(faded, isOff ? 0.0f : 1.0f, 1);
            if (frame >= OffEnd) {
                run(fresh, 1.0f, 2);
                CHECK(one.changesInput || SamePoses(poses[0], poses[1]) == one.keeps);
                CHECK(SamePoses(poses[1], poses[2]) != one.keeps);
            } else {
                CHECK(SamePoses(poses[0], poses[1]) != isOff);
            }
        }

        CHECK(scene.ready);
    }
}

// 앞 프레임에 범위를 맞추며 바뀐 다른 칸이 남지 않는다.
TEST(RetargetDriven_RestoresTheFieldsThatOthersChanged) {
    LiftScene scene;
    REQUIRE(scene.ready);
    using Copy = RetargetDrivenCopy<PelvisRetargetSettings, OffsetGoalSettings>;
    Array<RetargetDrivenField> fields(scene.env.allocator);
    Array<RetargetDrivenField> rangeFields(scene.env.allocator);
    const Name chains[] = {Name{}, scene.Intern("leg_l")};
    for (const Name chain : chains) {
        RetargetDrivenField field(scene.env.allocator);
        field.chain = chain;
        REQUIRE(
            field.field.TryAssign(chain == Name{} ? "settings.globalOffset.z" : "globalOffset.z"));
        field.source.curve = scene.Intern("lift");
        REQUIRE(fields.TryPushBack(Move(field)));
    }

    RetargetDrivenField field(scene.env.allocator);
    REQUIRE(field.field.TryAssign("minimum"));
    field.source.curve = scene.Intern("lift");
    REQUIRE(rangeFields.TryPushBack(Move(field)));
    DrivenRange range(scene.env.allocator);
    REQUIRE(range.Connect(rangeFields.View()));
    Array<OffsetGoalSettings> rows(scene.env.allocator);
    REQUIRE(rows.TryResize(1));
    rows[0].chain = chains[1];
    rows[0].globalOffset = Vec3(2, 0, 1);
    PelvisRetargetSettings step;
    step.globalOffset = Vec3(3, 0, 1);
    auto made = Copy::Make(step, PreparePelvisOffset, rows, PrepareOffset, scene.env.allocator);
    REQUIRE(made);
    REQUIRE(made.Value()->Connect(fields.View()));
    RetargetDrivenSettings& driven = *made.Value();
    RetargetStepWork work;
    work.SetDrivenSettings(Move(made.Value()));
    const struct {
        // 음수면 쓸 수 없는 설정이라 모두 처음 값이다.
        float given;
        float height;
        bool isGiven = true;
    } frames[] = {{9, 9}, {4, 4}, {0, 1, false}, {9, 9}, {-3, 1}, {2.5f, 2.5f}, {0, 0}};
    for (const auto& frame : frames) {
        const RetargetCurve curve = scene.Curve("lift", frame.given);
        const Span<const RetargetCurve> curves = {&curve, frame.isGiven ? 1u : 0u};
        Name missing;
        range.Update(curves, {}, missing);
        driven.Update(curves, {}, missing);
        CHECK(range.minimum == frame.height);
        CHECK(range.maximum == math::Max(2.0f, frame.height));
        CHECK(Copy::StepOf(work, step).globalOffset ==
              Vec3(math::Max(3.0f, frame.height), 0, frame.height));
        CHECK(Copy::RowOf(work, 0, rows[0]).globalOffset ==
              Vec3(math::Max(2.0f, frame.height), 0, frame.height));
    }

    CHECK(scene.ready);
}

// 벡터, 회전, 구조체의 경로로 물으면 그 안의 칸을 모두 본다. 이름의 앞만 같은 칸은 아니다.
TEST(RetargetDriven_FindsFieldsInsideAField) {
    SystemAllocator memory;
    RetargetStepDrivers drivers(memory);
    RetargetProfileScene scene;
    const Name leg = scene.Intern("leg_l");
    const struct {
        Name chain;
        StringView field;
    } listed[] = {{Name{}, "settings.offset.x"}, {leg, "alphaScale"}};
    for (const auto& one : listed) {
        RetargetDrivenField field(memory);
        field.chain = one.chain;
        REQUIRE(field.field.TryAssign(one.field));
        REQUIRE(drivers.fields.TryPushBack(Move(field)));
    }

    CHECK(drivers.HasField({}, "settings.offset.x"));
    CHECK(drivers.HasField({}, "settings.offset"));
    CHECK(drivers.HasField({}, "settings"));
    CHECK(!drivers.HasField({}, "settings.offset.y"));
    CHECK(!drivers.HasField({}, "settings.off"));
    CHECK(!drivers.HasField({}, "Settings.offset"));
    CHECK(!drivers.HasField({}, "alphaScale"));
    CHECK(drivers.HasField(leg, "alphaScale"));
    CHECK(!drivers.HasField(leg, "alpha"));
    CHECK(!drivers.HasField(leg, "settings.offset"));
    CHECK(drivers.HasRow(leg));
    CHECK(!drivers.HasRow({}));
}

// 종류가 쓰지 않는 칸은 보지 않는다.
TEST(RetargetDriven_LooksOnlyAtTheComponentsOfTheKind) {
    constexpr double Broken = static_cast<double>(NotANumber);
    const struct {
        Kind kind;
        usize count;
    } kinds[] = {{Kind::Number, 1}, {Kind::Bool, 1}, {Kind::Vector, 3}, {Kind::Rotation, 4}};
    for (const auto& one : kinds) {
        for (usize index = 0; index < RetargetGameValue::MaxComponents; ++index) {
            RetargetGameValue value{{}, one.kind, {1, 1, 1, 1}};
            CHECK(value.IsUsable());
            value.components[index] = Broken;
            CHECK(value.IsUsable() == (index >= one.count));
        }
    }

    CHECK(!RetargetGameValue::Rotation({}, Quatd(0, 0, 0, 0)).IsUsable());
    CHECK(RetargetGameValue::Vector({}, Vec3d::Zero()).IsUsable());
}

// 이은 값으로 끈 step은 LOD로 쉬는 것과 같다. 골반을 꺼도 전체 비율은 남는다.
TEST(RetargetDriven_TurningOffIsTheSameAsLodRest) {
    constexpr StringView Steps[] = {"Pelvis", "Chains", "Stretch",  "Pole",   "IK",    "Pin",
                                    "Copy",   "Filter", "Additive", "Root",   "Goal",  "Blend",
                                    "Offset", "Scale",  "Weapon",   "Stride", "Plant", "Floor"};
    for (const StringView step : Steps) {
        RetargetProfileScene scene;
        const All steps(scene);
        REQUIRE(steps.ready);
        scene.NameSteps(steps);
        // 전체 비율을 쓰는 사슬이다.
        RetargetChainSettings& spine = steps.chains->settings.chains[0];
        spine.translationMode = RetargetTranslationMode::GloballyScaled;
        spine.translationAlpha = 1.0f;
        scene.Drive(scene.AddProfile("Driven"), step, "", "isEnabled", "on", "");
        scene.Override(scene.AddProfile("Rests"), step, "", "lodLimit", "0");
        REQUIRE(scene.ready);
        const Bound driven = scene.BindTo(scene.BuildWith({"Driven"}));
        const Bound rests = scene.BindTo(scene.BuildWith({"Rests"}));
        REQUIRE(driven.Get() != nullptr && rests.Get() != nullptr);
        const RetargetCurve curves[] = {{scene.Intern("on"), 0.0f}, {scene.Intern("on"), 1.0f}};
        RetargetProfileScene::Frame off[4];
        RetargetProfileScene::Frame rested[4];
        for (usize index = 0; index < 4; ++index) {
            const bool isOff = index == 1 || index == 2;
            off[index] = {driven, {&curves[isOff ? 0 : 1], 1}, {}, 0};
            rested[index] = {rests, {}, {}, isOff ? 1u : 0u};
        }

        CHECK(SamePoses(scene.PlayFrames(off), scene.PlayFrames(rested)));
        CHECK(scene.ready);
    }
}

// 짝이 없는 사슬도 원본에 맞추지 않는 프레임에는 늘인다. 맞추는 프레임에는 글자로 적은 것과 같이
// 줄 전체가 쉰다.
TEST(RetargetDriven_StretchesUnmappedChains) {
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    Array<RetargetChainMap>& map = scene.Retarget().chainMap;
    for (usize index = map.Size(); index > 0; --index) {
        if (map[index - 1].targetChain == scene.Intern("spine")) {
            REQUIRE(map.TryRemoveAt(index - 1, 1));
        }
    }

    steps.stretch->settings.chains[0].chain = scene.Intern("spine");
    steps.stretch->settings.chains[0].matchSourceLength = 0.0f;
    steps.stretch->settings.chains[0].lengthScale = 1.5f;
    scene.Override(scene.AddProfile("Matched"), "Stretch", "spine", "matchSourceLength", "0.5");
    scene.Drive(scene.AddProfile("Driven"), "Stretch", "spine", "matchSourceLength", "match", "");
    REQUIRE(scene.ready);
    const auto unmapped = [&](StringView profile) noexcept {
        const Bound bound = scene.BindTo(scene.BuildWith({profile}, false));
        usize count = 0;
        for (const RetargetBindIssue& issue : bound->Issues()) {
            count +=
                issue.kind == RetargetBindIssue::Kind::UnmappedChain && issue.step == All::Stretch
                    ? 1u
                    : 0u;
        }

        return count;
    };
    CHECK(unmapped("Matched") == 1);
    CHECK(unmapped("Driven") == 1);
    const RetargetCurve none{scene.Intern("match"), 0.0f};
    const RetargetCurve half{scene.Intern("match"), 0.5f};
    const auto driven = scene.BuildWith({"Driven"}, false);
    const Array<Transform3f> scaled = scene.Play(scene.BuildWith({}, false));
    const Array<Transform3f> matched = scene.Play(scene.BuildWith({"Matched"}, false));
    CHECK(!SamePoses(scaled, matched));
    CHECK(SamePoses(scaled, scene.Play(driven, {&none, 1})));
    CHECK(SamePoses(matched, scene.Play(driven, {&half, 1})));
    CHECK(SamePoses(scaled, scene.Play(driven)));
    CHECK(scene.ready);
}

// 연결 하나를 함께 쓰는 두 캐릭터를 두 스레드에서 돌려도, 따로 돌린 것과 같다.
TEST(RetargetDriven_SharesTheBindingBetweenThreads) {
    constexpr usize FrameCount = 64;
    constexpr usize ThreadCount = 2;
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    const uint32 profile = scene.AddProfile("Driven");
    scene.Drive(profile, "Pelvis", "", "settings.globalOffset.x", "value", "");
    scene.Drive(profile, "Offset", "leg_r", "globalOffset.z", "value", "");
    scene.Drive(profile, "Filter", "", "isEnabled", "value", "");
    REQUIRE(scene.ready);
    const Bound bound = scene.BindTo(scene.BuildWith({"Driven"}));
    REQUIRE(bound.Get() != nullptr);
    RandomStream random(52);
    PoseBody(scene.body.source, random, 0.4, 10.0);
    const Array<Transform3f> component = scene.body.source.PoseComponent();
    const usize bones = scene.body.target.Count();

    struct Character {
        explicit Character(Allocator& allocator) noexcept : runner(allocator), poses(allocator) {
        }

        static void Entry(void* context) noexcept {
            static_cast<Character*>(context)->Play();
        }

        void Play() noexcept {
            const usize count = poses.Size() / FrameCount;
            for (usize frame = 0; frame < FrameCount; ++frame) {
                const RetargetCurve curve{name, scale * static_cast<float>(frame % 5)};
                RetargetInput input;
                input.source = source;
                input.deltaSeconds = 1.0 / 30.0;
                input.curves = {&curve, 1};
                isGood = runner.Run(input, poses.View().Slice(frame * count, count)).rejectedStep ==
                             RetargetResult::None &&
                         isGood;
            }
        }

        RetargetRunner runner;
        Array<Transform3f> poses;
        Span<const Transform3f> source;
        Name name;
        float scale = 0.0f;
        bool isGood = true;
    };

    Character together[ThreadCount] = {Character(scene.env.allocator),
                                       Character(scene.env.allocator)};
    Character alone[ThreadCount] = {Character(scene.env.allocator), Character(scene.env.allocator)};
    platform::Thread threads[ThreadCount];
    for (usize index = 0; index < ThreadCount; ++index) {
        for (Character* const character : {&together[index], &alone[index]}) {
            REQUIRE(character->runner.Bind(bound));
            REQUIRE(character->poses.TryResize(bones * FrameCount));
            character->source = component.View();
            character->name = scene.Intern("value");
            character->scale = index == 0 ? 1.0f : 3.0f;
        }

        alone[index].Play();
    }

    for (usize index = 0; index < ThreadCount; ++index) {
        REQUIRE(threads[index].Start(&Character::Entry, &together[index]) ==
                platform::ThreadStatus::Success);
    }

    for (platform::Thread& thread : threads) {
        REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    }

    for (usize index = 0; index < ThreadCount; ++index) {
        CHECK(together[index].isGood && alone[index].isGood);
        CHECK(SamePoses(together[index].poses, alone[index].poses));
    }

    CHECK(!SamePoses(together[0].poses, together[1].poses));
    CHECK(scene.ready);
}

// 모든 step의 사본을 만들다 메모리가 모자라도 알린다. 돌리는 동안에는 할당하지 않는다.
TEST(RetargetDriven_CopiesEveryStepWithoutLeaks) {
    const struct {
        StringView step;
        StringView chain;
        StringView field;
    } fields[] = {
        {"Pelvis", "", "settings.rotationAlpha"},
        {"Chains", "spine", "rotationAlpha"},
        {"Stretch", "spine", "lengthScale"},
        {"Pole", "arm_l", "alpha"},
        {"IK", "arm_r", "positionAlpha"},
        {"Pin", "", "settings.globalOffset.x"},
        {"Filter", "", "settings.alpha"},
        {"Additive", "", "settings.alpha"},
        {"Root", "", "settings.globalOffset.x"},
        {"Goal", "arm_l", "blendToSource"},
        {"Blend", "arm_l", "blendToSource"},
        {"Offset", "leg_r", "alpha"},
        {"Scale", "leg_l", "scaleVertical"},
        {"Weapon", "", "settings.alpha"},
        {"Stride", "", "settings.alpha"},
        {"Plant", "leg_l", "alpha"},
        {"Floor", "leg_r", "alpha"},
    };
    RetargetProfileScene scene;
    const All steps(scene);
    REQUIRE(steps.ready);
    scene.NameSteps(steps);
    const uint32 profile = scene.AddProfile("Driven");
    for (const auto& one : fields) {
        scene.Drive(profile, one.step, one.chain, one.field, "value", "");
    }

    REQUIRE(scene.ready);
    CHECK(scene.Issues().IsEmpty());
    const Bound bound = scene.BindTo(scene.BuildWith({"Driven"}));
    REQUIRE(bound.Get() != nullptr);
    test::NFailAllocator failing(scene.env.allocator);
    {
        RetargetRunner counted(failing);
        REQUIRE(counted.Bind(bound));
    }

    const uint64 attempts = failing.Attempts();
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        RetargetRunner runner(failing);
        auto done = runner.Bind(bound);
        CHECK(!done && done.Error() == ErrorCode::OutOfMemory);
    }

    failing.DisableFailure();
    RetargetRunner runner(failing);
    REQUIRE(runner.Bind(bound));
    Array<Transform3f> local(scene.env.allocator);
    REQUIRE(local.TryResize(scene.body.target.Count()));
    const Array<Transform3f> component = scene.body.source.PoseComponent();
    const RetargetCurve curve{scene.Intern("value"), 0.5f};
    RetargetInput input;
    input.source = component.View();
    input.deltaSeconds = 1.0 / 30.0;
    failing.FailFromAttempt(1);
    for (const usize count : {usize{1}, usize{0}}) {
        input.curves = {&curve, count};
        CHECK(runner.Run(input, local.View()).rejectedStep == RetargetResult::None);
    }

    CHECK(failing.Attempts() == 0);
    failing.DisableFailure();
    CHECK(scene.ready);
}

// 메모리가 모자라면 앞의 연결이 남는다. 돌리는 동안에는 할당하지 않는다.
TEST(RetargetDriven_ReportsMissingMemory) {
    LiftScene scene;
    REQUIRE(scene.ready);
    const Name recoil = scene.AddGameValue("recoil", Kind::Vector);
    scene.Drive(LiftScene::Driven, "Lift", "", "height", "lift", "");
    scene.Drive(LiftScene::Driven, "Lift", "", "isEnabled", "on", "", "true");
    scene.Drive(LiftScene::Driven, "Lift", "", "settings.offset", "", "recoil");
    scene.Override(LiftScene::Driven, "Lift", "", "settings.offset.y", "2");
    scene.Drive(LiftScene::Driven, "Lift", "", "height", "lift", "", "3");
    REQUIRE(scene.ready);
    const Name driven = scene.Intern("Driven");
    RetargetBuildOptions options;
    options.usesDefaultProfiles = false;
    options.profiles = {&driven, 1};
    test::NFailAllocator failing(scene.env.allocator);
    const auto count = [&](auto&& run) noexcept {
        failing.DisableFailure();
        CHECK(run() == ErrorCode::None);
        const uint64 attempts = failing.Attempts();
        CHECK(attempts > 0);
        for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
            failing.FailOnAttempt(attempt);
            CHECK(run() == ErrorCode::OutOfMemory);
        }

        failing.DisableFailure();
    };
    count([&]() noexcept {
        auto made =
            BuildRetargetTemplate(scene.registry, scene.access, scene.Asset(), failing, options);
        return made ? ErrorCode::None : made.Error();
    });
    const Bound plain = scene.BindWith({});
    const Bound bound = scene.BindWith({"Driven"});
    REQUIRE(plain.Get() != nullptr && bound.Get() != nullptr);
    RetargetRunner runner(failing);
    count([&]() noexcept {
        RetargetRunner changed(failing);
        auto done = changed.Bind(bound);
        return done ? ErrorCode::None : done.Error();
    });
    REQUIRE(runner.Bind(plain));
    failing.FailOnAttempt(failing.Attempts() + 1);
    failing.FailFromAttempt(1);
    CHECK(!runner.SwitchProfiles(bound));
    CHECK(runner.Binding() == plain.Get());
    failing.DisableFailure();
    REQUIRE(runner.SwitchProfiles(bound));
    failing.FailFromAttempt(1);
    const RetargetGameValue value = RetargetGameValue::Vector(recoil, Vec3d(1, 9, 4));
    const RetargetCurve curve = scene.Curve("lift", 7.0f);
    CHECK(Near(scene.Run(runner, {&curve, 1}, {&value, 1}).moved, Vec3d(1, 2, 11)));
    CHECK(Near(scene.Run(runner).moved, Vec3d(0, 2, 3)));
    CHECK(failing.Attempts() == 0);
    failing.DisableFailure();
    CHECK(scene.ready);
}

// 검사가 찾는 잘못이 있는 줄은 그 줄 전체를 쓰지 않는다.
TEST(RetargetDriven_SkipsWrongRows) {
    LiftScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddGameValue("flag", Kind::Bool);
    const RetargetGameValue flag = RetargetGameValue::Bool(scene.Intern("flag"), true);
    const RetargetCurve curve = scene.Curve("lift", 7.0f);
    // 앞의 것은 남는다.
    scene.Drive(LiftScene::Driven, "Lift", "", "height", "lift", "", "20");
    const struct {
        StringView field;
        StringView curve;
        StringView gameValue;
        StringView value;
    } cases[] = {
        {"height", "lift", "flag", "30"},    {"height", "lift", "unknown", "30"},
        {"height", "other", "", "high"},     {"lodLimit", "lift", "", "0"},
        {"settings.offset", "lift", "", ""},
    };
    const uint32 wrong = scene.AddProfile("Wrong", "Driven");
    for (const auto& one : cases) {
        Array<RetargetOverride>& rows = scene.Profile(wrong).overrides;
        rows.Clear();
        scene.Drive(wrong, "Lift", "", one.field, one.curve, one.gameValue, one.value);
        REQUIRE(scene.ready);
        CHECK(scene.Issues().Size() == 1);
        const auto made = scene.BuildWith({"Wrong"}, false);
        REQUIRE(made.Get() != nullptr && made->steps.Size() == 1);
        CHECK(made->steps[0].lodLimit == EveryRetargetLod);
        RetargetRunner runner(scene.env.allocator);
        REQUIRE(runner.Bind(scene.BindTo(made)));
        CHECK(IsHeight(scene.Run(runner, {&curve, 1}, {&flag, 1}), 7.0));
        CHECK(IsHeight(scene.Run(runner), 20.0));
    }

    CHECK(scene.ready);
}

} // namespace rocks
