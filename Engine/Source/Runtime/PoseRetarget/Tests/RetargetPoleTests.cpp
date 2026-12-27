#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/AlignPoleStep.h"
#include "RetargetBoneScene.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>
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

    // 대상의 리타깃 pose에서 왼다리를 옆으로 벌린다. 돌린 회전을 돌려준다. 다리의 축에 수직인
    // 축으로 돌리므로, 앞의 축을 뒤의 축으로 돌리는 가장 짧은 회전이다.
    Quatd SpreadTargetLeg(double angle) noexcept {
        const uint32 thigh = target.Find("thigh_l");
        const Vec3d axis = Cross(Vec3d::UnitY(), LegAxis()).NormalizedOr(Vec3d::UnitX());
        const Quatd now = target.ComponentOf(target.reference.View())[thigh].rotation;
        target.ResetPose();
        target.Turn(thigh, Quatd::FromUnitAxisAngle(now.UnrotateVector(axis), angle));
        target.reference[thigh] = target.pose[thigh];
        return Quatd::FromUnitAxisAngle(axis, angle);
    }

    void ScaleTarget(float size) noexcept {
        for (Transform3f& bone : target.reference) {
            bone.translation *= size;
        }

        target.ResetPose();
    }

    // 원본의 다리가 지금 뻗은 쪽이다.
    Vec3d SourceLegAxis() noexcept {
        const Array<Transform3d> now = source.ComponentOf(source.pose.View());
        return (now[source.Find("toe_l")].translation - now[source.Find("thigh_l")].translation)
            .NormalizedOr(Vec3d::Zero());
    }

    // 대상의 허벅지가 리타깃 pose에서 다리의 축 둘레로 돈 각이다(−π–π).
    double TargetTurn() noexcept {
        const uint32 thigh = target.Find("thigh_l");
        const Quatd rest = target.ComponentOf(target.reference.View())[thigh].rotation;
        const Quatd turn = result[thigh].rotation * rest.Conjugate();
        return math::UnwindRadians(
            2.0 * math::Atan2(Dot(Vec3d(turn.x, turn.y, turn.z), LegAxis()), turn.w));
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

// 두 다리의 크기와 뻗은 쪽이 달라도, 더 굽은 쪽의 무릎 축을 다른 쪽으로 옮겨 쓴다. 굽은 정도는
// 다리의 길이로 나누어 견준다. 무릎을 끝까지 접어도 뒤집히지 않는다.
TEST(RetargetPole_CarriesTheHingeBetweenLegsThatDiffer) {
    struct Flex {
        double thigh = 0.0;
        double calf = 0.0;
    };

    constexpr Flex Flexes[] = {{0.0, 0.0}, {0.9, 1.4}, {-2.2, 3.0}};
    for (uint64 round = 0; round < 10; ++round) {
        for (const RetargetSide straight : {RetargetSide::Source, RetargetSide::Target}) {
            for (const Flex& flex : Flexes) {
                TwinScene scene(8260 + round, false);
                const bool readsTarget = straight == RetargetSide::Source;
                scene.settings.chains[0].keepsOffset = true;
                scene.BendLegSideways(readsTarget ? scene.source : scene.target);
                scene.ScaleTarget(readsTarget ? 0.1f : 10.0f);
                const Quatd spread = scene.SpreadTargetLeg(0.6);
                const Vec3d axis = scene.LegAxis();
                const Quatd carry = ik_math::RotationBetween(scene.SourceLegAxis(), axis);
                const Vec3d hinge = readsTarget ? spread.RotateVector(Vec3d::UnitY())
                                                : carry.RotateVector(Vec3d::UnitY());
                const Vec3d sourceHinge = carry.UnrotateVector(hinge);
                REQUIRE(scene.BindPole());
                CHECK(scene.binding->Issues().IsEmpty());
                scene.FlexSource("thigh_l", flex.thigh);
                scene.FlexSource("calf_l", flex.calf);
                CHECK(scene.Run().rejectedStep == RetargetResult::None);
                const Vec3d flexed =
                    Quatd::FromUnitAxisAngle(Vec3d::UnitY(), flex.thigh).RotateVector(sourceHinge);
                const double expected = ik_math::AngleAround(
                    axis, hinge,
                    ik_math::RotationBetween(scene.SourceLegAxis(), axis).RotateVector(flexed));
                CHECK(math::Abs(math::UnwindRadians(scene.TargetTurn() - expected)) < 1.0e-3);
            }
        }
    }
}

// 몸이 같고 다리만 벌리면 본의 축이 다리와 함께 돈다. 어긋난 각이 없으므로 돌지 않는다.
TEST(RetargetPole_FindsNoOffsetInASpreadLeg) {
    for (uint64 round = 0; round < 20; ++round) {
        TwinScene scene(8280 + round, true);
        (void)scene.SpreadTargetLeg(round % 2 == 0 ? 0.7 : -0.7);
        REQUIRE(scene.BindPole());
        (void)scene.Run();
        CHECK(scene.IsTargetAtRest());
    }
}

// 어긋난 각과 비튼 각을 더해 반 바퀴를 넘으면 가까운 쪽으로 돈다. 세기는 그 각에 곱한다.
TEST(RetargetPole_TakesTheShortWay) {
    for (uint64 round = 0; round < 20; ++round) {
        for (const double twist : {3.0, -3.0}) {
            double turned[2] = {};
            for (const usize half : {0, 1}) {
                TwinScene scene(8290 + round, false);
                scene.settings.alpha = half == 0 ? 1.0f : 0.5f;
                REQUIRE(scene.BindPole());
                scene.TurnSourceLeg(scene.LegAxis(), twist);
                (void)scene.Run();
                turned[half] = scene.TargetTurn();
            }

            CHECK(math::Abs(turned[0] * 0.5 - turned[1]) < 1.0e-3);
        }
    }
}

// 겹친 사슬은 부모 쪽부터, 시작 본이 같으면 rig에 적은 차례로 돌린다. 설정에 적은 차례는 상관없다.
TEST(RetargetPole_DoesNotDependOnTheListOrder) {
    // upper와 reach는 시작 본이 같고, upper를 먼저 적었다.
    constexpr StringView InOrder[] = {"arm_l", "upper", "reach", "forearm"};
    constexpr StringView Swapped[] = {"arm_l", "reach", "upper", "forearm"};
    constexpr StringView Backwards[] = {"forearm", "reach", "upper", "arm_l"};
    PoleScene together(8450);
    PoleScene apart(8450);
    PoleScene swapped(8450);
    PoleScene backwards(8450);
    PoleScene* const scenes[] = {&together, &apart, &swapped, &backwards};
    for (PoleScene* const scene : scenes) {
        for (const RetargetSide side : {RetargetSide::Source, RetargetSide::Target}) {
            scene->AddChain(side, "upper", "upperarm_l", "hand_l");
            scene->AddChain(side, "reach", "upperarm_l", "finger_l");
            scene->AddChain(side, "forearm", "lowerarm_l", "finger_l");
        }

        for (const StringView chain : {"upper", "reach", "forearm"}) {
            scene->Map(chain, chain);
        }

        scene->TurnRetargetPoses();
    }

    const auto addApart = [](PoleScene& scene, Span<const StringView> order) noexcept {
        for (const StringView chain : order) {
            AlignPoleStepSettings one(scene.allocator);
            AlignPoleSettings entry;
            entry.chain = scene.Intern(chain);
            entry.isEnabled = true;
            scene.ready = scene.ready && one.chains.TryPushBack(entry).IsOk();
            scene.AddBoneStep(AlignPoleStep::Make(one, scene.allocator));
        }
    };
    for (const StringView chain : Backwards) {
        (void)together.AddSettings(chain);
    }

    together.AddBoneStep(AlignPoleStep::Make(together.settings, together.allocator));
    addApart(apart, InOrder);
    addApart(swapped, Swapped);
    addApart(backwards, Backwards);
    for (PoleScene* const scene : scenes) {
        REQUIRE(scene->BindBones());
        scene->PoseSource();
        CHECK(scene->RunBones().rejectedStep == RetargetResult::None);
    }

    CHECK(NearPose(apart.result.View(), together.result.View(), 1.0e-6, 1.0e-6));
    CHECK(!NearPose(swapped.result.View(), together.result.View(), 1.0e-2, 1.0e-3));
    CHECK(!NearPose(backwards.result.View(), together.result.View(), 1.0e-2, 1.0e-3));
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

// 원본의 무릎 축이 다리와 나란하면 도는 각을 잴 수 없다. 더 돌릴 각도 쓰지 않는다.
TEST(RetargetPole_RestsWhenTheHingeLiesAlongTheLeg) {
    TwinScene scene(8502, true);
    scene.settings.chains[0].angleOffset = 90.0f;
    REQUIRE(scene.BindPole());
    const Array<Transform3d> now = scene.source.ComponentOf(scene.source.pose.View());
    for (usize link = 0; link < 3; ++link) {
        const Vec3d along(0, 20, 0);
        scene.source.pose[scene.source.Find(LegBones[link + 1])].translation =
            Vec3(now[scene.source.Find(LegBones[link])].rotation.UnrotateVector(along));
    }

    CHECK(scene.Run().rejectedStep == RetargetResult::None);
    CHECK(scene.IsTargetAtRest());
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
