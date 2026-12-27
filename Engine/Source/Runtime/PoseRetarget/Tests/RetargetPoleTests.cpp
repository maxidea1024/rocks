#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/AlignPoleStep.h"
#include "RetargetBoneScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 무릎과 팔꿈치가 향하는 쪽을 맞추는 step이다(Docs/Design/PoseRetarget 4.3절).
namespace rocks::retarget_pole_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
constexpr StringView LegBones[] = {"thigh_l", "calf_l", "foot_l", "toe_l"};

struct PoleScene : BoneScene {
    explicit PoleScene(uint64 seed) noexcept : BoneScene(seed), settings(allocator) {
    }

    AlignPoleSettings& AddSettings(StringView chain) noexcept {
        AlignPoleSettings one;
        one.chain = Intern(chain);
        one.isEnabled = true;
        ready = ready && settings.chains.TryPushBack(one).IsOk();
        return settings.chains.Last();
    }

    bool BindPole() noexcept {
        AddBoneStep(AlignPoleStep::Make(settings, allocator));
        return BindBones();
    }

    AlignPoleStepSettings settings;
};

// 몸이 같은 두 뼈대다. 대상의 다리는 옮기지 않아 리타깃 pose에 있고, 원본의 다리만 움직인다.
struct TwinScene : RetargetScene {
    TwinScene(uint64 seed, bool sharesAxes) noexcept : random(seed), settings(allocator) {
        const BodyShape from{.axes = &random};
        RandomStream same = random;
        FillBody(source, from);
        FillBody(target, {.axes = sharesAxes ? &same : &random});
        AddBodyChains(*this, from, {});
        AlignPoleSettings leg;
        leg.chain = Intern("leg_l");
        leg.isEnabled = true;
        ready = ready && settings.chains.TryPushBack(leg).IsOk();
    }

    bool BindPole() noexcept {
        auto step = AlignPoleStep::Make(settings, allocator);
        ready = ready && step.IsOk();
        if (step) {
            AddStep(Move(step.Value()));
        }

        return Bind();
    }

    // 원본의 다리를 시작 본을 지나는 축으로 돌린다.
    void TurnSourceLeg(const Vec3d& axis, double angle) noexcept {
        const uint32 thigh = source.Find("thigh_l");
        const Array<Transform3d> now = source.ComponentOf(source.pose.View());
        source.Turn(thigh,
                    Quatd::FromUnitAxisAngle(now[thigh].rotation.UnrotateVector(axis), angle));
    }

    // 원본의 본을 메시의 Y축 둘레로 돌린다. 몸의 다리는 XZ면에 있어서, 무릎이 굽는 축이다.
    void FlexSource(StringView bone, double angle) noexcept {
        const uint32 index = source.Find(bone);
        const Array<Transform3d> now = source.ComponentOf(source.pose.View());
        source.Turn(index, Quatd::FromUnitAxisAngle(
                               now[index].rotation.UnrotateVector(Vec3d::UnitY()), angle));
    }

    // 리타깃 pose의 다리를 거의 곧게 펴고, 무릎을 옆으로 조금 굽힌다.
    void BendLegSideways(TestSkeleton& skeleton) noexcept {
        const Vec3d offsets[] = {Vec3d(0, 3, -44), Vec3d(0, -3, -43), Vec3d(0, 0, -10)};
        const Array<Transform3d> rest = skeleton.ComponentOf(skeleton.reference.View());
        for (usize link = 0; link < 3; ++link) {
            skeleton.reference[skeleton.Find(LegBones[link + 1])].translation =
                Vec3(rest[skeleton.Find(LegBones[link])].rotation.UnrotateVector(offsets[link]));
        }

        skeleton.ResetPose();
    }

    // 대상이 리타깃 pose에 그대로 있는지다.
    bool IsTargetAtRest() noexcept {
        const Array<Transform3d> rest = target.ComponentOf(target.reference.View());
        return NearPose(rest.View(), result.View(), 2.0e-3, 2.0e-4);
    }

    Vec3d LegAxis() noexcept {
        const Array<Transform3d> rest = target.ComponentOf(target.reference.View());
        return (rest[target.Find("toe_l")].translation - rest[target.Find("thigh_l")].translation)
            .NormalizedOr(Vec3d::Zero());
    }

    RandomStream random;
    AlignPoleStepSettings settings;
};

} // namespace

// 원본의 다리가 사슬 축 둘레로 돌면, 대상의 다리도 같은 쪽으로 같은 만큼 돈다. 다리가 다른 쪽을
// 뻗어도 같다.
TEST(RetargetPole_TurnsTheChainLikeTheSource) {
    uint32 kinds = 0;
    for (uint64 round = 0; round < 40; ++round) {
        TwinScene scene(8100 + round, true);
        REQUIRE(scene.BindPole());
        CHECK(scene.binding->Issues().IsEmpty());
        const double angle = -3.0 + 6.0 * scene.random.NextDouble01();
        const Vec3d axis = scene.LegAxis();
        scene.TurnSourceLeg(axis, angle);
        if (round % 2 == 0) {
            // 축에 수직으로 다리를 든다.
            const Vec3d across =
                Cross(axis, ik_test::RandomVector(scene.random, 1.0)).NormalizedOr(Vec3d::UnitX());
            scene.TurnSourceLeg(across, 1.2);
            kinds += 1;
        }

        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        const Array<Transform3d> rest = scene.target.ComponentOf(scene.target.reference.View());
        const Vec3d start = rest[scene.target.Find("thigh_l")].translation;
        const Quatd turn = Quatd::FromUnitAxisAngle(axis, angle);
        for (usize link = 0; link < 3; ++link) {
            const uint32 bone = scene.target.Find(LegBones[link]);
            CHECK(ik_test::NearPoint(start + turn.RotateVector(rest[bone].translation - start),
                                     scene.result[bone].translation, 2.0e-3));
            CHECK(ik_test::NearRotation(turn * rest[bone].rotation, scene.result[bone].rotation,
                                        1.0e-4));
        }

        // 끝 본과 다른 다리는 제자리다.
        for (const StringView still : {"toe_l", "toe_r", "pelvis"}) {
            const uint32 bone = scene.target.Find(still);
            CHECK(
                ik_test::NearPoint(rest[bone].translation, scene.result[bone].translation, 1.0e-3));
            CHECK(ik_test::NearRotation(rest[bone].rotation, scene.result[bone].rotation, 1.0e-4));
        }
    }

    CHECK(kinds == 20);
}

// 원본의 무릎이 얼마나 굽고 다리를 얼마나 들어도, 비틀지 않았으면 대상의 다리는 돌지 않는다. 본의
// 축이 사슬에 수직이 아니어도 같다.
TEST(RetargetPole_IgnoresTheBendOfTheKnee) {
    for (uint64 round = 0; round < 60; ++round) {
        for (const bool sharesAxes : {false, true}) {
            TwinScene scene(8120 + round, sharesAxes);
            // 본의 축이 같으면 어긋난 각이 없다.
            scene.settings.chains[0].keepsOffset = !sharesAxes;
            REQUIRE(scene.BindPole());
            scene.FlexSource("thigh_l", -1.0 + 2.0 * scene.random.NextDouble01());
            scene.FlexSource("calf_l", 2.6 * scene.random.NextDouble01());
            CHECK(scene.Run().rejectedStep == RetargetResult::None);
            CHECK(scene.IsTargetAtRest());
        }
    }
}

// 굽는 축은 더 굽은 쪽의 다리에서 얻는다.
TEST(RetargetPole_ReadsTheHingeFromTheMoreBentLeg) {
    for (uint64 round = 0; round < 20; ++round) {
        for (const RetargetSide straight : {RetargetSide::Source, RetargetSide::Target}) {
            TwinScene scene(8180 + round, false);
            scene.settings.chains[0].keepsOffset = true;
            scene.BendLegSideways(straight == RetargetSide::Source ? scene.source : scene.target);
            REQUIRE(scene.BindPole());
            CHECK(scene.binding->Issues().IsEmpty());
            scene.FlexSource("thigh_l", 0.9);
            scene.FlexSource("calf_l", 1.4);
            (void)scene.Run();
            CHECK(scene.IsTargetAtRest());
        }
    }
}

// 본이 둘인 사슬에는 굽는 축이 없다. 본의 축으로 잰다.
TEST(RetargetPole_TurnsAStraightChain) {
    for (uint64 round = 0; round < 20; ++round) {
        TwinScene scene(8220 + round, round % 2 == 0);
        for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
            scene.AddChain(side, "shin", "calf_l", "foot_l");
        }

        scene.Map("shin", "shin");
        scene.settings.chains[0].chain = scene.Intern("shin");
        scene.settings.chains[0].keepsOffset = true;
        REQUIRE(scene.BindPole());
        // 다리 사슬과 겹친 것만 알린다.
        CHECK(scene.CountIssues(Issue::ChainTooShort, "shin") == 0);
        CHECK(scene.binding->Steps().Size() == 1);
        const Array<Transform3d> rest = scene.target.ComponentOf(scene.target.reference.View());
        const uint32 calf = scene.target.Find("calf_l");
        const Vec3d axis = (rest[scene.target.Find("foot_l")].translation - rest[calf].translation)
                               .NormalizedOr(Vec3d::Zero());
        scene.source.Turn(
            scene.source.Find("calf_l"),
            Quatd::FromUnitAxisAngle(
                scene.source.ComponentOf(scene.source.pose.View())[calf].rotation.UnrotateVector(
                    axis),
                1.3));
        (void)scene.Run();
        CHECK(ik_test::NearRotation(Quatd::FromUnitAxisAngle(axis, 1.3) * rest[calf].rotation,
                                    scene.result[calf].rotation, 1.0e-4));
    }
}

// 세기와 더 돌릴 각이다. 각은 축을 오른손으로 감싸는 방향이고, 사슬의 세기와 상관없다.
TEST(RetargetPole_AppliesTheAlphasAndTheOffset) {
    for (const float alpha : {0.8f, 0.0f}) {
        TwinScene scene(8200, true);
        scene.settings.alpha = 0.5f;
        scene.settings.chains[0].alpha = alpha;
        scene.settings.chains[0].angleOffset = 40.0f;
        REQUIRE(scene.BindPole());
        const Vec3d axis = scene.LegAxis();
        scene.TurnSourceLeg(axis, 1.0);
        (void)scene.Run();
        const Array<Transform3d> rest = scene.target.ComponentOf(scene.target.reference.View());
        const uint32 thigh = scene.target.Find("thigh_l");
        const Quatd turn = Quatd::FromUnitAxisAngle(
            axis, (static_cast<double>(alpha) + math::DegreesToRadians(40.0)) * 0.5);
        CHECK(ik_test::NearRotation(turn * rest[thigh].rotation, scene.result[thigh].rotation,
                                    1.0e-4));
    }
}

// 본의 축이 달라도 리타깃 pose에서 55도 넘게 돌지 않는다. keepsOffset이면 전혀 돌지 않고, 원본이
// 돈 만큼만 돈다.
TEST(RetargetPole_HandlesDifferentBoneAxes) {
    double largest = 0.0;
    for (uint64 round = 0; round < 60; ++round) {
        for (const bool keepsOffset : {false, true}) {
            TwinScene scene(8300 + round, false);
            scene.settings.chains[0].keepsOffset = keepsOffset;
            REQUIRE(scene.BindPole());
            CHECK(scene.binding->Issues().IsEmpty());
            (void)scene.Run();
            const uint32 thigh = scene.target.Find("thigh_l");
            const Array<Transform3d> rest = scene.target.ComponentOf(scene.target.reference.View());
            const double turned =
                AngularDistance(rest[thigh].rotation, scene.result[thigh].rotation);
            CHECK(turned < (keepsOffset ? 1.0e-3 : math::DegreesToRadians(56.0)));
            largest = math::Max(largest, turned);
            if (!keepsOffset) {
                continue;
            }

            const Vec3d axis = scene.LegAxis();
            scene.TurnSourceLeg(axis, -2.5);
            (void)scene.Run();
            CHECK(ik_test::NearRotation(Quatd::FromUnitAxisAngle(axis, -2.5) * rest[thigh].rotation,
                                        scene.result[thigh].rotation, 1.0e-4));
        }
    }

    CHECK(largest > 0.3);
}

// 움직이는 몸에서도 한 번 맞추면 더 돌릴 것이 없다.
TEST(RetargetPole_IsDoneAfterOnePass) {
    for (uint64 round = 0; round < 30; ++round) {
        PoleScene once(8400 + round);
        PoleScene twice(8400 + round);
        for (PoleScene* const scene : {&once, &twice}) {
            for (const StringView chain : {"arm_l", "leg_l", "leg_r"}) {
                scene->AddSettings(chain).keepsOffset = round % 2 == 0;
            }

            if (round % 3 == 0) {
                scene->TurnRetargetPoses();
            }
        }

        twice.AddBoneStep(AlignPoleStep::Make(twice.settings, twice.allocator));
        for (PoleScene* const scene : {&once, &twice}) {
            REQUIRE(scene->BindPole());
            CHECK(scene->binding->Issues().IsEmpty());
            scene->PoseSource();
            CHECK(scene->RunBones().rejectedStep == RetargetResult::None);
        }

        CHECK(NearPose(once.result.View(), twice.result.View(), 2.0e-3, 2.0e-4));
        for (const StringView still : {"hand_l", "finger_l", "toe_l", "hand_r", "head"}) {
            CHECK(once.IsStill(still));
        }

        // 사슬 step이 원본의 비틀림을 거의 옮겨 두었으므로, 어긋난 각을 지키면 돌릴 것이 적다.
        CHECK(round % 2 == 0 || !once.IsStill("calf_l"));
    }
}

TEST(RetargetPole_RestsWhenItCannotMeasure) {
    // 끝 본이 LOD로 빠졌다.
    PoleScene scene(8500);
    (void)scene.AddSettings("leg_l");
    REQUIRE(scene.BindPole());
    scene.PoseSource();
    for (const StringView gone : {"toe_l", "thigh_l"}) {
        CHECK(scene.RunBones({&gone, 1}).rejectedStep == RetargetResult::None);
        CHECK(scene.IsStill("pelvis"));
        if (gone == StringView("toe_l")) {
            CHECK(scene.IsStill("calf_l"));
        }
    }

    // 원본의 다리가 접혀 시작과 끝이 같은 자리다.
    TwinScene folded(8501, true);
    folded.settings.chains[0].angleOffset = 90.0f;
    REQUIRE(folded.BindPole());
    for (const StringView bone : {"calf_l", "foot_l", "toe_l"}) {
        folded.source.pose[folded.source.Find(bone)].translation = Vec3::Zero();
    }

    CHECK(folded.Run().rejectedStep == RetargetResult::None);
    const Array<Transform3d> rest = folded.target.ComponentOf(folded.target.reference.View());
    CHECK(NearPose(rest.View(), folded.result.View(), 1.0e-3, 1.0e-4));
}

TEST(RetargetPole_ReportsChainsItCannotUse) {
    PoleScene scene(8600);
    scene.AddChain(RetargetSide::Target, "neck", "neck_0", "head");
    for (const StringView bone : {"calf_r", "foot_r", "toe_r"}) {
        scene.target.reference[scene.target.Find(bone)].translation = Vec3::Zero();
    }

    (void)scene.AddSettings("neck");
    (void)scene.AddSettings("tail");
    (void)scene.AddSettings("head");
    (void)scene.AddSettings("leg_r");
    scene.AddSettings("arm_l").alpha = NotANumber;
    scene.AddSettings("arm_r").angleOffset = NotANumber;
    scene.AddSettings("leg_l").alpha = 0.0f;
    REQUIRE(scene.BindPole());
    CHECK(scene.CountIssues(Issue::UnmappedChain, "neck") == 1);
    CHECK(scene.CountIssues(Issue::UnmappedChain, "tail") == 1);
    CHECK(scene.CountIssues(Issue::ChainTooShort, "head") == 1);
    CHECK(scene.CountIssues(Issue::ChainTooShort, "leg_r") == 1);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "arm_l") == 1);
    CHECK(scene.CountIssues(Issue::InvalidSetting, "arm_r") == 1);
    CHECK(scene.binding->Issues().Size() == 6);
    for (const RetargetBindIssue& issue : scene.binding->Issues()) {
        CHECK(issue.isResting);
    }

    for (const float alpha : {NotANumber, 0.0f}) {
        PoleScene off(8601);
        (void)off.AddSettings("leg_l");
        off.settings.alpha = alpha;
        REQUIRE(off.BindPole());
        CHECK(off.CountIssues(Issue::InvalidSetting, "") == (alpha == 0.0f ? 0u : 1u));
        off.PoseSource();
        (void)off.RunBones();
        CHECK(off.IsStill("calf_l"));
    }
}

TEST(RetargetPole_FailsWithoutMemory) {
    PoleScene scene(8700);
    (void)scene.AddSettings("arm_l");
    const auto make = [&](Allocator& allocator) noexcept {
        return AlignPoleStep::Make(scene.settings, allocator).Error();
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

} // namespace rocks::retarget_pole_tests_file
