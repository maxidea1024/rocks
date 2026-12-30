#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/FloorGoalStep.h"
#include "../Private/OffsetGoalStep.h"
#include "../Private/OneEuroFilter.h"
#include "RetargetIkScene.h"
#include "RetargetUeGoals.h"
#include "RetargetUeGround.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 바닥 step과, 발가락의 필터다(Docs/Design/PoseRetarget 4.2절).
namespace rocks::retarget_floor_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
constexpr double Frame = 1.0 / 60.0;

float Between(RandomStream& random, double low, double high) noexcept {
    return static_cast<float>(low + (high - low) * random.NextDouble01());
}

// 두 발을 바닥에 맞추는 장면이다. 발가락 본 digit_l, digit_r는 사슬의 끝(toe) 아래에 있다. 시험
// 몸의 앞은 +X다.
struct FloorScene : IkScene {
    explicit FloorScene(uint64 seed) noexcept : IkScene(seed), settings(allocator) {
        for (const StringView side : {"l", "r"}) {
            const bool isLeft = side == StringView("l");
            const uint32 toe = target.Find(isLeft ? "toe_l" : "toe_r");
            (void)target.Add(isLeft ? "digit_l" : "digit_r", static_cast<int32>(toe),
                             Vec3(ik_test::RandomVector(random, 2.0)),
                             Quat(ik_test::RandomRotation(random)));
        }

        AddLimbGoals();
        settings.forwardAxis = RetargetForwardAxis::PositiveX;
        for (const StringView chain : {"leg_l", "leg_r"}) {
            FloorGoalSettings foot;
            foot.chain = Intern(chain);
            foot.isEnabled = true;
            ready = ready && settings.chains.TryPushBack(foot).IsOk();
        }
    }

    void AddToe(StringView chain, StringView bone, float length = 6.0f) noexcept {
        FloorToeSettings toe;
        toe.chain = Intern(chain);
        toe.bone = Intern(bone);
        toe.length = length;
        ready = ready && settings.toes.TryPushBack(toe).IsOk();
    }

    bool BindFloor(int32 lodLimit = EveryRetargetLod) noexcept {
        AddGoalStep(FloorGoalStep::Make(settings, allocator), lodLimit);
        return BindWithIk();
    }

    // 원본의 골반을 메시의 위로 height만큼 옮긴다.
    void Lift(double height) noexcept {
        const uint32 pelvis = source.Find("pelvis");
        source.pose[pelvis].translation.z += static_cast<float>(height);
    }

    RetargetResult Step(double deltaSeconds) noexcept {
        const Array<Transform3f> component = source.PoseComponent();
        RetargetInput input;
        input.source = component.View();
        input.deltaSeconds = deltaSeconds;
        input.isIkEnabled = isIkEnabled;
        return IkScene::Run(input);
    }

    UeGoal Plain(const Limb& limb) noexcept {
        const UeGoalInput input(*this, limb);
        return MakeChainGoalLikeUe(input, {});
    }

    const Transform3d& After(StringView bone) noexcept {
        return result[target.Find(bone)];
    }

    // 리타깃 pose다.
    const Transform3d& Start(StringView bone) noexcept {
        return binding->Target().PoseComponent(target.Find(bone));
    }

    FloorGoalStepSettings settings;
    bool isIkEnabled = true;
};

// 발가락 끝과 굽히는 축을 발가락 본에서 잰 것이다(UE FToeConstraint::UpdateFramePoints).
struct ToeFrame {
    ToeFrame(const Transform3d& start, const FloorToeSettings& settings,
             const Vec3d& forward) noexcept {
        const Quatd yaw = Quatd::FromUnitAxisAngle(
            Vec3d::UnitZ(), math::DegreesToRadians(static_cast<double>(settings.yawOffset)));
        Vec3d point =
            start.translation + yaw.RotateVector(forward * static_cast<double>(settings.length));
        point.z = static_cast<double>(settings.vertical);
        end = start.rotation.UnrotateVector(point - start.translation);
        axis = start.rotation.UnrotateVector(yaw.RotateVector(Cross(forward, Vec3d::UnitZ())));
    }

    Vec3d EndOf(const Transform3d& toe) const noexcept {
        return toe.translation + toe.rotation.RotateVector(end);
    }

    Vec3d AxisOf(const Transform3d& toe) const noexcept {
        return toe.rotation.RotateVector(axis);
    }

    Vec3d end;
    Vec3d axis;
};

} // namespace

// 원본의 높이와 발바닥으로 목표의 높이를 정하는 식이다(UE FFloorConstraint::Run,
// FFootConstraint::Run).
TEST(RetargetFloor_MatchesUeForTheFoot) {
    RandomStream random(701);
    constexpr RetargetForwardAxis Axes[] = {
        RetargetForwardAxis::PositiveX, RetargetForwardAxis::PositiveY,
        RetargetForwardAxis::NegativeX, RetargetForwardAxis::NegativeY};
    const Vec3d forwards[] = {Vec3d(1, 0, 0), Vec3d(0, 1, 0), Vec3d(-1, 0, 0), Vec3d(0, -1, 0)};
    uint32 lifted = 0;
    uint32 blended = 0;
    for (uint64 round = 0; round < 100; ++round) {
        FloorScene scene(7000 + round);
        FloorGoalStepSettings& settings = scene.settings;
        settings.alpha = Between(random, 0.2, 1);
        settings.forwardAxis = Axes[round % 4];
        settings.heightFalloffOffset = Between(random, 0, 15);
        settings.heightFalloffDistance = Between(random, 1, 30);
        for (FloorGoalSettings& chain : settings.chains) {
            chain.alpha = Between(random, 0.2, 1);
            chain.maintainHeightOffset = Between(random, 0, 1);
            chain.usesFoot = random.NextDouble01() < 0.7;
            chain.foot.medial = Between(random, 0, 15);
            chain.foot.lateral = Between(random, 0, 15);
            chain.foot.heel = Between(random, 0, 15);
            chain.foot.toe = Between(random, 0, 15);
            chain.foot.vertical = Between(random, -2, 2);
        }

        if (round % 2 == 0) {
            scene.TurnRetargetPoses();
        }

        REQUIRE(scene.BindFloor());
        CHECK(scene.binding->Issues().IsEmpty());
        scene.PoseSource();
        // 다리가 바닥 가까이에서 움직이게 한다.
        scene.Lift(static_cast<double>(Between(random, -30, 10)));
        CHECK(scene.Step(Frame).rejectedStep == RetargetResult::None);
        for (usize index = 0; index < 2; ++index) {
            const Limb& limb = Limbs[index + 2];
            const FloorGoalSettings& chain = settings.chains[index];
            const UeGoalInput input(scene, limb);
            UeGoal goal = MakeChainGoalLikeUe(input, {});
            const Vec3d plain = goal.position;
            const double alpha =
                static_cast<double>(chain.alpha) * static_cast<double>(settings.alpha);
            // UE는 절댓값을 쓴다(1.5절).
            const double sourceHeight = math::Max(input.sourceEnd.translation.z, 0.0);
            const double low = static_cast<double>(settings.heightFalloffOffset);
            const double range = static_cast<double>(settings.heightFalloffDistance);
            if (sourceHeight < low + range) {
                const double falloff =
                    sourceHeight < low ? 1.0 : 1.0 - (sourceHeight - low) / range;
                const double offset =
                    (input.targetEnd0.translation.z - input.sourceEnd0.translation.z) *
                    static_cast<double>(chain.maintainHeightOffset);
                goal.position.z += (sourceHeight + offset - goal.position.z) * (falloff * alpha);
                blended += 1;
            }

            if (chain.usesFoot) {
                const Vec3d forward = forwards[round % 4];
                const Vec3d side = Cross(forward, Vec3d::UnitZ());
                const Transform3d& ankle = input.targetEnd0;
                const Vec3d medial = Dot(ankle.translation, side) > 0.0 ? side * -1.0 : side;
                const Vec3d onFloor(ankle.translation.x, ankle.translation.y,
                                    static_cast<double>(chain.foot.vertical));
                const Vec3d toe = forward * static_cast<double>(chain.foot.toe);
                const Vec3d heel = forward * -static_cast<double>(chain.foot.heel);
                const Vec3d in = medial * static_cast<double>(chain.foot.medial);
                const Vec3d out = medial * -static_cast<double>(chain.foot.lateral);
                double lowest = 1.0e9;
                for (const Vec3d& corner : {onFloor + toe + in, onFloor + toe + out,
                                            onFloor + heel + in, onFloor + heel + out}) {
                    const Vec3d local = ankle.rotation.UnrotateVector(corner - ankle.translation);
                    lowest =
                        math::Min(lowest, (goal.position + goal.rotation.RotateVector(local)).z);
                }

                if (lowest < 0.0) {
                    goal.position.z += -lowest * alpha;
                    lifted += 1;
                }
            }

            CHECK(ik_test::NearPoint(goal.position, scene.After(limb.end).translation, 2.0e-3));
            CHECK(goal.position.x == plain.x);
            CHECK(ik_test::NearRotation(goal.rotation, scene.After(limb.end).rotation, 1.0e-4));
        }

        CHECK(ik_test::NearPoint(scene.Plain(Limbs[0]).position, scene.After("hand_l").translation,
                                 2.0e-3));
    }

    CHECK(lifted > 20);
    CHECK(blended > 50);
}

// 섞는 구간의 폭이 0이면 그 높이에서 바로 바뀐다.
TEST(RetargetFloor_SwitchesWithoutADistance) {
    FloorScene scene(702);
    scene.settings.heightFalloffDistance = 0.0f;
    REQUIRE(scene.BindFloor());
    (void)scene.Step(Frame);
    const double height = scene.SourceNow()[scene.source.Find("toe_l")].translation.z;
    for (const double wanted : {7.9, 8.1}) {
        scene.source.ResetPose();
        scene.Lift(wanted - height);
        (void)scene.Step(Frame);
        const double expected = wanted < 8.0 ? wanted : scene.Plain(Limbs[2]).position.z;
        CHECK(math::Abs(scene.After("toe_l").translation.z - expected) < 1.0e-3);
    }
}

// 발가락의 끝이 바닥 아래면 바닥까지 굽히고, 아니면 그대로 둔다. 필터의 첫 값은 거르지 않는다.
TEST(RetargetFloor_BendsTheToes) {
    RandomStream random(703);
    uint32 bent = 0;
    uint32 kept = 0;
    for (uint64 round = 0; round < 60; ++round) {
        FloorScene scene(7200 + round);
        scene.settings.alpha = round % 2 == 0 ? 1.0f : Between(random, 0.2, 1);
        for (FloorGoalSettings& chain : scene.settings.chains) {
            chain.alpha = round % 2 == 0 ? 1.0f : Between(random, 0.2, 1);
            chain.toeAlpha = round % 2 == 0 ? 1.0f : Between(random, 0.2, 1);
        }

        scene.AddToe("leg_l", "digit_l", Between(random, 3, 12));
        scene.AddToe("leg_r", "digit_r", Between(random, 3, 12));
        for (FloorToeSettings& toe : scene.settings.toes) {
            toe.yawOffset = Between(random, -40, 40);
            toe.vertical = Between(random, -1, 1);
        }

        REQUIRE(scene.BindFloor());
        CHECK(scene.binding->Issues().IsEmpty());
        scene.PoseSource();
        scene.Lift(static_cast<double>(Between(random, -30, 0)));
        CHECK(scene.Step(Frame).rejectedStep == RetargetResult::None);
        for (usize index = 0; index < 2; ++index) {
            const StringView bone = index == 0 ? "digit_l" : "digit_r";
            const uint32 digit = scene.target.Find(bone);
            const uint32 foot = static_cast<uint32>(scene.target.parents[digit]);
            // 굽히기 앞의 발가락은 발에 붙어 있다.
            const Transform3d plain = Transform3d::MultiplyDiscardShear(
                scene.target.reference[digit].ToTransform3d(), scene.result[foot]);
            const ToeFrame toe(scene.Start(bone), scene.settings.toes[index], Vec3d::UnitX());
            const Vec3d axis = toe.AxisOf(plain);
            const double angle = ToeAngleLikeUe(plain.translation, toe.EndOf(plain), axis);
            const FloorGoalSettings& chain = scene.settings.chains[index];
            const double alpha = static_cast<double>(scene.settings.alpha) *
                                 static_cast<double>(chain.alpha) *
                                 static_cast<double>(chain.toeAlpha);
            const Transform3d& got = scene.result[digit];
            CHECK(ik_test::NearPoint(plain.translation, got.translation, 1.0e-3));
            CHECK(ik_test::NearRotation(Quatd::FromUnitAxisAngle(axis, angle * alpha) *
                                            plain.rotation,
                                        got.rotation, 1.0e-3));
            // 발가락의 뿌리가 바닥 위면 끝이 바닥에 닿는다.
            if (angle > 0.0 && round % 2 == 0 && plain.translation.z > 0.0) {
                CHECK(math::Abs(toe.EndOf(got).z) < 1.0e-2);
                ++bent;
            }

            kept += angle == 0.0 ? 1 : 0;
        }
    }

    CHECK(bent > 5);
    CHECK(kept > 5);
}

// 발가락의 각은 필터를 거친다. 시간이 지나지 않으면 앞의 각을 쓰고, 쉬면 새로 시작한다.
TEST(RetargetFloor_FiltersTheToes) {
    FloorScene scene(704);
    scene.settings.chains[0].toeCutoffFrequency = 2.0f;
    scene.settings.chains[0].toeResponsiveness = 0.1f;
    scene.settings.chains[0].toeVelocityCutoffFrequency = 3.0f;
    scene.AddToe("leg_l", "digit_l", 10.0f);
    // 발의 높이는 늘 원본의 높이고, 발가락 끝은 늘 바닥 아래다.
    scene.settings.heightFalloffOffset = 1000.0f;
    scene.settings.toes[0].vertical = -60.0f;
    REQUIRE(scene.BindFloor());
    const uint32 digit = scene.target.Find("digit_l");
    const uint32 foot = scene.target.Find("toe_l");
    const ToeFrame toe(scene.Start("digit_l"), scene.settings.toes[0], Vec3d::UnitX());
    UeOneEuro filter;
    double shown = 0.0;
    const auto turnOf = [&]() noexcept {
        const Transform3d plain = Transform3d::MultiplyDiscardShear(
            scene.target.reference[digit].ToTransform3d(), scene.result[foot]);
        shown = AngularDistance(plain.rotation, scene.result[digit].rotation);
        return ToeAngleLikeUe(plain.translation, toe.EndOf(plain), toe.AxisOf(plain));
    };
    const double standing = scene.SourceNow()[scene.source.Find("toe_l")].translation.z;
    const auto raiseFoot = [&](double height) noexcept {
        scene.source.ResetPose();
        scene.Lift(height - standing);
    };
    double smoothed = 0.0;
    for (uint32 frame = 0; frame < 12; ++frame) {
        raiseFoot(frame % 3 == 0 ? 3.0 : 9.0);
        const double seconds = Frame * static_cast<double>(1 + frame % 2);
        CHECK(scene.Step(seconds).rejectedStep == RetargetResult::None);
        smoothed = filter.Update(turnOf(), seconds, 2.0, static_cast<double>(0.1f), 3.0);
        CHECK(math::Abs(shown - smoothed) < 1.0e-3);
    }

    CHECK(smoothed > 0.01);
    (void)scene.Step(0.0);
    (void)turnOf();
    CHECK(math::Abs(shown - smoothed) < 1.0e-3);

    // IK가 쉬면 발가락도 그대로 두고, 다시 풀 때는 거르지 않은 각이다. 발가락만 계산하지 않을 때도
    // 같다.
    Array<uint16> evaluated(scene.allocator);
    for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
        if (bone != digit) {
            REQUIRE(evaluated.TryPushBack(static_cast<uint16>(bone)));
        }
    }

    for (const bool restsAll : {true, false}) {
        raiseFoot(9.0);
        (void)scene.Step(Frame);
        raiseFoot(3.0);
        if (restsAll) {
            scene.isIkEnabled = false;
            (void)scene.Step(Frame);
            (void)turnOf();
            CHECK(shown < 1.0e-3);
            scene.isIkEnabled = true;
        } else {
            const Array<Transform3f> component = scene.source.PoseComponent();
            RetargetInput input;
            input.source = component.View();
            input.deltaSeconds = Frame;
            (void)scene.runner.Run(input, scene.local.View(), evaluated.View());
        }

        (void)scene.Step(Frame);
        const double raw = turnOf();
        CHECK(raw > 0.01);
        CHECK(math::Abs(raw - smoothed) > 0.01);
        CHECK(math::Abs(shown - raw) < 1.0e-3);
    }
}

// 발가락 끝이 닿지 않으면 가장 높이 올린다.
TEST(RetargetFloor_RaisesToesThatCannotReach) {
    FloorScene scene(705);
    scene.AddToe("leg_l", "digit_l", 5.0f);
    // 바닥 step이 맞춘 발을 다시 깊이 내린다.
    OffsetGoalStepSettings offset(scene.allocator);
    OffsetGoalSettings down;
    down.chain = scene.Intern("leg_l");
    down.globalOffset = Vec3(0, 0, -500);
    REQUIRE(offset.chains.TryPushBack(down));
    scene.AddGoalStep(FloorGoalStep::Make(scene.settings, scene.allocator));
    scene.AddGoalStep(OffsetGoalStep::Make(offset, scene.allocator));
    REQUIRE(scene.BindWithIk());
    (void)scene.Step(Frame);
    const uint32 digit = scene.target.Find("digit_l");
    const Transform3d plain = Transform3d::MultiplyDiscardShear(
        scene.target.reference[digit].ToTransform3d(), scene.After("toe_l"));
    const ToeFrame toe(scene.Start("digit_l"), scene.settings.toes[0], Vec3d::UnitX());
    const double height = toe.EndOf(scene.result[digit]).z;
    CHECK(height < 0.0);
    CHECK(height > toe.EndOf(plain).z + 0.1);
    // 같은 축으로 어디까지 돌려도 더 높지 않다.
    for (uint32 step = 0; step < 72; ++step) {
        const Quatd turn = Quatd::FromUnitAxisAngle(
            toe.AxisOf(plain), math::TwoPi<double> * static_cast<double>(step) / 72.0);
        const Vec3d end =
            plain.translation + turn.RotateVector(toe.EndOf(plain) - plain.translation);
        CHECK(end.z <= height + 1.0e-3);
    }
}

// 목표가 꺼진 사슬과 계산하지 않는 발가락은 건드리지 않고, 필터를 지운다.
TEST(RetargetFloor_LeavesDisabledChainsAlone) {
    // 마지막은 아무것도 끄지 않아 발가락이 굽는다.
    for (uint32 kind = 0; kind < 4; ++kind) {
        FloorScene scene(706);
        scene.AddToe("leg_l", "digit_l", 10.0f);
        scene.settings.toes[0].vertical = -60.0f;
        scene.settings.chains[0].usesFoot = true;
        if (kind == 0) {
            RetargetIkChainSettings off;
            off.chain = scene.Intern("leg_l");
            off.isEnabled = false;
            REQUIRE(scene.chainSettings.TryPushBack(off));
        } else if (kind == 1) {
            scene.settings.chains[0].isEnabled = false;
        } else if (kind == 2) {
            scene.settings.chains[0].toeAlpha = 0.0f;
        }

        REQUIRE(scene.BindFloor());
        CHECK(scene.binding->Issues().IsEmpty());
        scene.PoseSource();
        scene.Lift(-20.0);
        (void)scene.Step(Frame);
        const uint32 digit = scene.target.Find("digit_l");
        const Transform3d plain = Transform3d::MultiplyDiscardShear(
            scene.target.reference[digit].ToTransform3d(), scene.After("toe_l"));
        const double turned = AngularDistance(plain.rotation, scene.result[digit].rotation);
        CHECK(kind < 3 ? turned < 1.0e-3 : turned > 0.01);
        if (kind == 0) {
            CHECK(ik_test::NearPoint(scene.before[scene.target.Find("toe_l")].translation,
                                     scene.After("toe_l").translation, 1.0e-3));
        }
    }

    FloorScene scene(707);
    scene.AddToe("leg_l", "digit_l", 10.0f);
    REQUIRE(scene.BindFloor());
    scene.Lift(-20.0);
    Array<uint16> evaluated(scene.allocator);
    const uint32 digit = scene.target.Find("digit_l");
    for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
        if (bone != digit) {
            REQUIRE(evaluated.TryPushBack(static_cast<uint16>(bone)));
        }
    }

    const Array<Transform3f> component = scene.source.PoseComponent();
    RetargetInput input;
    input.source = component.View();
    input.deltaSeconds = Frame;
    const Transform3f untouched(Quat::Identity(), Vec3(7, 8, 9), Vec3::One());
    scene.local[digit] = untouched;
    CHECK(scene.runner.Run(input, scene.local.View(), evaluated.View()).rejectedStep ==
          RetargetResult::None);
    CHECK(scene.local[digit].translation == untouched.translation);
}

// 끝이 바닥에 꼭 놓인 발가락은 어느 쪽을 보아도 굽히지 않는다. 발가락 본이 바닥 아래에 있으면
// 반올림이 반대쪽 답을 고를 수 있다.
TEST(RetargetFloor_LeavesToesOnTheFloor) {
    for (uint64 round = 0; round < 40; ++round) {
        FloorScene scene(7200 + round);
        scene.AddToe("leg_l", "digit_l", 4.0f);
        scene.TurnRetargetPoses();
        REQUIRE(scene.BindFloor());
        // 원본이 리타깃 pose에 있으면 대상도 그렇다.
        for (uint32 bone = 0; bone < scene.source.Count(); ++bone) {
            scene.source.pose[bone] = scene.binding->Source().PoseLocal()[bone];
        }

        (void)scene.Step(Frame);
        const ToeFrame toe(scene.Start("digit_l"), scene.settings.toes[0], Vec3d::UnitX());
        const Transform3d plain = Transform3d::MultiplyDiscardShear(
            scene.binding->Target().PoseLocal()[scene.target.Find("digit_l")].ToTransform3d(),
            scene.After("toe_l"));
        const double end = toe.EndOf(plain).z;
        const double turned = AngularDistance(plain.rotation, scene.After("digit_l").rotation);
        // 목표가 발을 바닥으로 옮기므로 끝의 높이는 조금 다를 수 있다. 굽힌 각은 그만큼만이다.
        CHECK(turned < 0.02 + math::Max(-end, 0.0));
    }
}

// 발이 옆으로 눕고 바닥 아래에 있으면, 발가락을 굽혀도 올라가지 않는다. 그대로 둔다.
TEST(RetargetFloor_LeavesToesOfARolledFoot) {
    uint32 lowered = 0;
    for (uint64 round = 0; round < 20; ++round) {
        FloorScene scene(7300 + round);
        scene.AddToe("leg_l", "digit_l");
        REQUIRE(scene.BindFloor());
        const uint32 toe = scene.source.Find("toe_l");
        const Quatd rest = scene.binding->Source().PoseComponent(toe).rotation;
        // 발가락이 아래로 가는 쪽으로 눕힌다.
        const double across =
            scene.Start("digit_l").translation.y - scene.Start("toe_l").translation.y;
        const double side = across > 0.0 ? -0.5 : 0.5;
        const Quatd roll = Quatd::FromUnitAxisAngle(Vec3d::UnitX(), side * math::Pi<double>);
        scene.source.Turn(toe, rest.Conjugate() * roll * rest);
        scene.Lift(-30.0);
        CHECK(scene.Step(Frame).rejectedStep == RetargetResult::None);
        const Transform3d plain = Transform3d::MultiplyDiscardShear(
            scene.target.reference[scene.target.Find("digit_l")].ToTransform3d(),
            scene.After("toe_l"));
        const ToeFrame frame(scene.Start("digit_l"), scene.settings.toes[0], Vec3d::UnitX());
        lowered += frame.EndOf(plain).z < -0.1 ? 1 : 0;
        CHECK(math::Abs(frame.AxisOf(plain).z) > 0.999);
        CHECK(ik_test::NearRotation(plain.rotation, scene.After("digit_l").rotation, 1.0e-3));
    }

    CHECK(lowered > 10);
}

// 목표의 본이 사슬의 끝이 아니면 높이의 차이를 목표의 본에서 잰다.
TEST(RetargetFloor_MeasuresTheGoalBone) {
    FloorScene scene(714);
    scene.goals[2].bone = scene.Intern("foot_l");
    scene.settings.heightFalloffOffset = 1000.0f;
    scene.settings.chains[0].maintainHeightOffset = 1.0f;
    REQUIRE(scene.BindFloor());
    CHECK(scene.CountIssues(Issue::GoalNotOnChainEnd, "leg_l") == 1);
    scene.PoseSource();
    (void)scene.Step(Frame);
    const uint32 end = scene.source.Find("toe_l");
    const double height = math::Max(scene.SourceNow()[end].translation.z, 0.0);
    const double offset = scene.Start("foot_l").translation.z -
                          scene.binding->Source().PoseComponent(end).translation.z;
    CHECK(math::Abs(scene.After("foot_l").translation.z - (height + offset)) < 1.0e-3);
}

TEST(RetargetFloor_ReportsToesItCannotUse) {
    FloorScene scene(708);
    scene.AddToe("leg_l", "tentacle");
    scene.AddToe("spine", "digit_l");
    scene.AddToe("leg_r", "digit_r");
    scene.AddToe("leg_r", "digit_l");
    scene.AddToe("leg_r", "toe_r");
    scene.settings.toes[2].length = NotANumber;
    scene.settings.toes[3].yawOffset = NotANumber;
    scene.settings.toes[4].vertical = NotANumber;
    // arm_l은 목표가 있지만 바닥 step에 적지 않았다.
    scene.AddToe("arm_l", "finger_l");
    REQUIRE(scene.BindFloor());
    CHECK(scene.CountIssues(Issue::ToeWithoutChain, "arm_l") == 1);
    CHECK(scene.CountIssues(Issue::MissingBone, "tentacle") == 1);
    CHECK(scene.CountIssues(Issue::ChainWithoutGoal, "spine") == 1);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "digit_r") == 1);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "digit_l") == 1);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "toe_r") == 1);
    CHECK(scene.binding->Issues().Size() == 6);
    for (const RetargetBindIssue& issue : scene.binding->Issues()) {
        CHECK(!issue.isResting);
    }

    scene.PoseSource();
    CHECK(scene.Step(Frame).rejectedStep == RetargetResult::None);

    // 세기가 0인 발가락은 쓰지 않으므로 알리지 않는다.
    FloorScene off(708);
    off.AddToe("leg_l", "tentacle");
    off.settings.chains[0].toeAlpha = 0.0f;
    REQUIRE(off.BindFloor());
    CHECK(off.binding->Issues().IsEmpty());
}

TEST(RetargetFloor_RestsWithNothingToDo) {
    for (uint32 kind = 0; kind < 6; ++kind) {
        FloorScene scene(709);
        scene.AddToe("leg_l", "digit_l");
        const bool isReported = kind < 3;
        FloorGoalStepSettings& settings = scene.settings;
        float* const values[] = {&settings.alpha, &settings.heightFalloffOffset,
                                 &settings.heightFalloffDistance};
        if (isReported) {
            *values[kind] = NotANumber;
        } else if (kind == 3) {
            settings.alpha = 0.0f;
        } else if (kind == 4) {
            settings.chains[0].isEnabled = false;
            settings.chains[1].isEnabled = false;
        } else {
            settings.chains[0].alpha = 0.0f;
            settings.chains[1].alpha = 0.0f;
        }

        REQUIRE(scene.BindFloor());
        CHECK(scene.binding->Issues().Size() == (isReported ? 1u : 0u));
        CHECK(scene.CountIssues(Issue::InvalidSetting, "") == (isReported ? 1u : 0u));
        scene.PoseSource();
        scene.Lift(-20.0);
        (void)scene.Step(Frame);
        CHECK(ik_test::NearPoint(scene.Plain(Limbs[2]).position, scene.After("toe_l").translation,
                                 1.0e-3));
    }
}

// 사슬의 칸 하나라도 유한하지 않으면 그 사슬만 쓰지 않는다. 음수인 거리는 0이다.
TEST(RetargetFloor_ChecksEveryChainValue) {
    float FloorGoalSettings::* const fields[] = {
        &FloorGoalSettings::alpha,
        &FloorGoalSettings::maintainHeightOffset,
        &FloorGoalSettings::toeAlpha,
        &FloorGoalSettings::toeCutoffFrequency,
        &FloorGoalSettings::toeResponsiveness,
        &FloorGoalSettings::toeVelocityCutoffFrequency,
    };
    float FloorFootSettings::* const sizes[] = {
        &FloorFootSettings::medial, &FloorFootSettings::lateral,  &FloorFootSettings::heel,
        &FloorFootSettings::toe,    &FloorFootSettings::vertical,
    };
    for (usize index = 0; index < 11; ++index) {
        FloorScene scene(710);
        FloorGoalSettings& chain = scene.settings.chains[0];
        (index < 6 ? chain.*fields[index] : chain.foot.*sizes[index - 6]) = NotANumber;
        REQUIRE(scene.BindFloor());
        CHECK(scene.CountIssues(Issue::InvalidSetting, "leg_l") == 1);
        CHECK(scene.binding->Issues().Size() == 1);
    }

    FloorScene negative(711);
    FloorScene zero(711);
    for (FloorScene* const scene : {&negative, &zero}) {
        const float size = scene == &negative ? -8.0f : 0.0f;
        scene->settings.heightFalloffOffset = size;
        FloorGoalSettings& chain = scene->settings.chains[0];
        chain.usesFoot = true;
        chain.foot = {};
        for (usize index = 0; index < 4; ++index) {
            chain.foot.*sizes[index] = size;
        }

        chain.toeCutoffFrequency = size;
        scene->AddToe("leg_l", "digit_l", size);
        REQUIRE(scene->BindFloor());
        for (uint32 frame = 0; frame < 3; ++frame) {
            scene->PoseSource();
            scene->Lift(-20.0);
            (void)scene->Step(Frame);
        }
    }

    CHECK(NearPose(negative.result.View(), zero.result.View(), 1.0e-6, 1.0e-3));
}

TEST(RetargetFloor_FailsWithoutMemory) {
    FloorScene scene(712);
    scene.AddToe("leg_l", "digit_l");
    const auto make = [&](Allocator& allocator) noexcept {
        return FloorGoalStep::Make(scene.settings, allocator).Error();
    };
    test::NFailAllocator counted(scene.allocator);
    CHECK(make(counted) == ErrorCode::None);
    CHECK(counted.Attempts() == 3);
    for (uint64 attempt = 1; attempt <= 3; ++attempt) {
        test::NFailAllocator failing(scene.allocator);
        failing.FailOnAttempt(attempt);
        CHECK(make(failing) == ErrorCode::OutOfMemory);
    }
}

TEST(RetargetOneEuro_MatchesUe) {
    RandomStream random(713);
    for (uint32 round = 0; round < 20; ++round) {
        const OneEuroSettings settings{.cutoffFrequency = 20.0 * random.NextDouble01(),
                                       .responsiveness = random.NextDouble01(),
                                       .velocityCutoffFrequency = 40.0 * random.NextDouble01()};
        OneEuroFilter filter;
        UeOneEuro ue;
        double value = 0.0;
        double last = 0.0;
        for (uint32 frame = 0; frame < 100; ++frame) {
            value += random.NextDouble01() - 0.5;
            // 너무 짧거나 긴 프레임도 있다.
            const double seconds = 0.12 * random.NextDouble01() * random.NextDouble01() + 1.0e-4;
            const double expected =
                ue.Update(value, seconds, settings.cutoffFrequency, settings.responsiveness,
                          settings.velocityCutoffFrequency);
            last = filter.Update(value, seconds, settings);
            CHECK(math::Abs(last - expected) < 1.0e-9);
            // 멈춘 프레임은 앞의 값이고 기억을 바꾸지 않는다.
            CHECK(filter.Update(value + 5.0, 0.0, settings) == last);
        }

        filter.Forget();
        CHECK(filter.Update(9.0, 0.0, settings) == 9.0);
        CHECK(filter.Update(7.0, Frame, settings) == 7.0);
    }
}

} // namespace rocks::retarget_floor_tests_file
