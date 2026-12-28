#include "../../IkRig/Tests/IkTestRig.h"
#include "../Private/ForwardAxisMath.h"
#include "../Private/StrideWarpGoalStep.h"
#include "RetargetIkScene.h"
#include "RetargetUeGoals.h"
#include "RetargetUeGround.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>

// 보폭 step이다(Docs/Design/PoseRetarget 4.2절).
namespace rocks::retarget_stride_tests_file {

namespace {

using namespace rocks::retarget_test;

using Issue = RetargetBindIssue::Kind;

constexpr usize LimbCount = 4;

float Between(RandomStream& random, double low, double high) noexcept {
    return static_cast<float>(low + (high - low) * random.NextDouble01());
}

Vec3d AxisOf(RetargetForwardAxis axis) noexcept {
    switch (axis) {
    case RetargetForwardAxis::PositiveX:
        return Vec3d(1, 0, 0);
    case RetargetForwardAxis::PositiveY:
        return Vec3d(0, 1, 0);
    case RetargetForwardAxis::NegativeX:
        return Vec3d(-1, 0, 0);
    case RetargetForwardAxis::NegativeY:
    default:
        return Vec3d(0, -1, 0);
    }
}

// 대상의 루트 본을 정한 자리로 옮기는 step이다. RootMotionStep을 대신한다.
class MoveRootStep final : public RetargetStep {
public:
    explicit MoveRootStep(const Transform3d& root) noexcept : root_(root) {
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override {
        using Made = Result<UniquePtr<RetargetStep>>;
        auto made = UniquePtr<MoveRootStep>::TryMake(allocator, root_);
        return made ? Made::Success(Move(made.Value())) : Made::Failure(made.Error());
    }

    Result<bool> Bind(RetargetBindContext&) noexcept override {
        return Result<bool>::Success(true);
    }

    bool Run(RetargetFrame& frame, RetargetStepWork&) const noexcept override {
        return frame.target.MoveBone(0, root_);
    }

private:
    Transform3d root_;
};

// 손과 발의 목표와 보폭 step을 가진 장면이다.
struct StrideScene : IkScene {
    explicit StrideScene(uint64 seed) noexcept : IkScene(seed), settings(allocator) {
        AddLimbGoals();
        // 시험 몸의 앞은 +X다.
        settings.forwardAxis = RetargetForwardAxis::PositiveX;
    }

    void MoveRoot(const Transform3d& root) noexcept {
        auto step = UniquePtr<MoveRootStep>::TryMake(allocator, root);
        ready = ready && step.IsOk();
        if (step) {
            AddStep(Move(step.Value()));
        }
    }

    bool BindStride() noexcept {
        AddGoalStep(StrideWarpGoalStep::Make(settings, allocator));
        return BindWithIk();
    }

    StrideWarpGoalSettings& AddSettings(StringView chain) noexcept {
        StrideWarpGoalSettings one;
        one.chain = Intern(chain);
        ready = ready && settings.chains.TryPushBack(one).IsOk();
        return settings.chains.Last();
    }

    // 보폭 step 앞의 목표다.
    UeStrideGoal GoalOf(const Limb& limb) noexcept {
        const UeGoalInput input(*this, limb);
        return {input.targetEnd0.translation, MakeChainGoalLikeUe(input, {}).position, 1.0};
    }

    Vec3d After(StringView bone) noexcept {
        return result[target.Find(bone)].translation;
    }

    StrideWarpGoalStepSettings settings;
};

void SetRandomWarp(RandomStream& random, StrideWarpGoalStepSettings& settings) noexcept {
    settings.alpha = Between(random, 0.1, 1);
    settings.warpForwards = Between(random, 0, 2);
    settings.sidewaysOffset = Between(random, -10, 10);
    settings.warpSplay = Between(random, 0, 2);
}

} // namespace

TEST(RetargetStride_MatchesUeWithEveryDirectionSource) {
    constexpr RetargetForwardAxis Axes[] = {
        RetargetForwardAxis::PositiveX, RetargetForwardAxis::PositiveY,
        RetargetForwardAxis::NegativeX, RetargetForwardAxis::NegativeY};
    RandomStream random(501);
    for (uint64 round = 0; round < 120; ++round) {
        StrideScene scene(5000 + round);
        SetRandomWarp(random, scene.settings);
        scene.settings.forwardAxis = Axes[round / 4 % 4];
        const Vec3d forward = AxisOf(scene.settings.forwardAxis);
        const uint64 source = round % 4;
        const Transform3d root(
            Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), static_cast<double>(Between(random, -2, 2))),
            Vec3d(ik_test::RandomVector(random, 30.0)), Vec3d::One());
        // 척추는 서 있어 방향이 없으므로, 누운 사슬 대신 팔을 본다. 머리는 본이 하나다.
        const StringView directionChain = source == 1 ? "arm_l" : "head";
        if (source == 1 || source == 2) {
            scene.settings.directionSource = StrideDirectionSource::Chain;
            scene.settings.directionChain = scene.Intern(directionChain);
        } else if (source == 3) {
            scene.settings.directionSource = StrideDirectionSource::RootBone;
            scene.MoveRoot(root);
        }

        float alphas[LimbCount];
        for (usize index = 0; index < LimbCount; ++index) {
            // 세기가 0인 사슬도 방향을 구할 때는 본다.
            alphas[index] = index == round % 7 ? 0.0f : Between(random, 0, 1);
            scene.AddSettings(Limbs[index].chain).alpha = alphas[index];
        }

        if (round % 2 == 0) {
            scene.TurnRetargetPoses();
        }

        REQUIRE(scene.BindStride());
        CHECK(scene.binding->Issues().IsEmpty());
        scene.PoseSource();
        CHECK(scene.Run().rejectedStep == RetargetResult::None);

        UeStrideGoal goals[LimbCount];
        for (usize index = 0; index < LimbCount; ++index) {
            goals[index] = scene.GoalOf(Limbs[index]);
            goals[index].alpha = static_cast<double>(alphas[index]);
        }

        UeStrideBody body;
        if (source == 0) {
            body = FindStrideBodyFromGoals(goals);
        } else {
            Array<Transform3d> start(scene.allocator);
            Array<Transform3d> now(scene.allocator);
            const auto add = [&](uint32 bone) noexcept {
                return start.TryPushBack(scene.binding->Target().PoseComponent(bone)).IsOk() &&
                       now.TryPushBack(scene.before[bone]).IsOk();
            };
            if (source == 3) {
                REQUIRE(add(0));
            } else if (source == 2) {
                REQUIRE(add(scene.target.Find("head")));
            } else {
                for (const StringView bone : {"clavicle_l", "upperarm_l", "lowerarm_l", "hand_l"}) {
                    REQUIRE(add(scene.target.Find(bone)));
                }
            }

            body = FindStrideBodyFromChain(start.View(), now.View(), forward);
        }

        for (usize index = 0; index < LimbCount; ++index) {
            CHECK(ik_test::NearPoint(WarpStrideLikeUe(goals[index], body, forward, scene.settings),
                                     scene.After(Limbs[index].end), 5.0e-3));
        }
    }
}

// 원본이 통째로 돌면 앞 방향도 함께 돌아, 발 사이의 모양이 같다.
TEST(RetargetStride_TurnsWithTheBody) {
    // 정반대로 돈 것도 본다. UE의 반복 풀이는 여기에서 멈춘다.
    for (const double angle : {2.2, math::Pi<double>}) {
        const Transform3d whole(Quatd::FromUnitAxisAngle(Vec3d::UnitZ(), angle), Vec3d(70, -40, 0),
                                Vec3d::One());
        StrideScene still(521);
        StrideScene turned(521);
        for (StrideScene* const scene : {&still, &turned}) {
            scene->settings.warpForwards = 1.5f;
            scene->settings.sidewaysOffset = 4.0f;
            scene->settings.warpSplay = 0.7f;
            REQUIRE(scene->BindStride());
            scene->PoseSource();
        }

        turned.source.pose[0] = whole.RoundToTransform3f();
        (void)still.Run();
        (void)turned.Run();
        // 골반을 비율로 옮기므로 옮긴 거리는 견주지 않는다.
        for (const StringView bone : {"toe_l", "hand_l", "hand_r"}) {
            const Vec3d expected =
                whole.rotation.RotateVector(still.After(bone) - still.After("toe_r"));
            CHECK(ik_test::NearPoint(expected, turned.After(bone) - turned.After("toe_r"), 5.0e-3));
        }
    }
}

// 값마다 하는 일이다. 발목이 서로 앞뒤로 벌어진 몸에서 본다.
TEST(RetargetStride_MovesAlongItsOwnAxis) {
    for (uint32 kind = 0; kind < 3; ++kind) {
        StrideScene scene(522);
        // 움직이지 않은 몸이라 앞은 +X, 옆은 −Y다.
        scene.settings.directionSource = StrideDirectionSource::RootBone;
        switch (kind) {
        case 0:
            scene.settings.warpForwards = 2.0f;
            break;
        case 1:
            scene.settings.sidewaysOffset = 3.0f;
            break;
        default:
            scene.settings.warpSplay = 2.0f;
            break;
        }

        // 왼팔은 끈다.
        scene.AddSettings("arm_l").isEnabled = false;
        REQUIRE(scene.BindStride());
        scene.PoseSource();
        (void)scene.Run();
        const Vec3d plainHand = scene.GoalOf(Limbs[0]).position;
        CHECK(ik_test::NearPoint(plainHand, scene.After("hand_l"), 1.0e-3));
        for (usize index = 1; index < LimbCount; ++index) {
            const UeStrideGoal goal = scene.GoalOf(Limbs[index]);
            Vec3d wanted = goal.position;
            if (kind == 0) {
                wanted.x += goal.position.x - goal.start.x;
            } else if (kind == 1) {
                // 왼쪽(−Y)은 −Y로, 오른쪽은 +Y로 간다. 높이에 상관없이 적은 거리다.
                wanted.y += goal.start.y > 0.0 ? 3.0 : -3.0;
            } else {
                wanted.x += goal.position.x;
                wanted.y += goal.position.y;
            }

            CHECK(ik_test::NearPoint(wanted, scene.After(Limbs[index].end), 1.0e-3));
        }
    }
}

// 가운데 선 위의 목표는 옆으로 밀지 않는다.
TEST(RetargetStride_KeepsTheMiddleInPlace) {
    StrideScene scene(523);
    scene.AddGoal("spine", "goal_head", "head");
    scene.settings.sidewaysOffset = 5.0f;
    REQUIRE(scene.BindStride());
    scene.PoseSource();
    (void)scene.Run();
    const UeGoalInput input(scene, {"spine", "spine_0", "spine_2"});
    CHECK(ik_test::NearPoint(MakeChainGoalLikeUe(input, {}).position, scene.After("head"), 1.0e-3));
}

// 방향을 구할 수 없으면 돌지 않은 것으로 본다. 목표가 하나일 때와, 선 척추를 볼 때다.
TEST(RetargetStride_KeepsTheForwardWithoutADirection) {
    for (const bool usesSpine : {false, true}) {
        StrideScene scene(524);
        scene.settings.sidewaysOffset = 5.0f;
        for (const StringView chain : {"arm_l", "arm_r", "leg_l"}) {
            scene.AddSettings(chain).isEnabled = false;
        }

        if (usesSpine) {
            // 척추를 곧게 세운다.
            for (const StringView bone : {"spine_1", "spine_2"}) {
                scene.target.reference[scene.target.Find(bone)].translation = Vec3(0, 0, 15);
                scene.target.reference[scene.target.Find(bone)].rotation = Quat::Identity();
            }

            const uint32 first = scene.target.Find("spine_0");
            scene.target.reference[first].rotation = Quat::Identity();
            const uint32 pelvis = scene.target.Find("pelvis");
            scene.target.reference[pelvis].rotation = Quat::Identity();
            scene.settings.directionSource = StrideDirectionSource::Chain;
            scene.settings.directionChain = scene.Intern("spine");
        }

        REQUIRE(scene.BindStride());
        scene.PoseSource();
        (void)scene.Run();
        const UeStrideGoal goal = scene.GoalOf(Limbs[3]);
        const double which = goal.start.y > 0.0 ? 1.0 : -1.0;
        CHECK(ik_test::NearPoint(goal.position + Vec3d(0, 5.0 * which, 0), scene.After("toe_r"),
                                 1.0e-3));
    }
}

// 어느 쪽이든 서 있으면 방향이 없다.
TEST(RetargetStride_HasNoYawOfAStandingVector) {
    const Vec3d standing(0, -1.0e-5, 5);
    const Vec3d lying(1, 0, 5);
    CHECK(ground_math::YawBetween(lying, standing) == 0.0);
    CHECK(ground_math::YawBetween(standing, lying) == 0.0);
    CHECK(math::Abs(ground_math::YawBetween(lying, Vec3d(0, -1, 0)) + math::HalfPi<double>) <
          1.0e-12);
}

// LOD로 빠진 목표는 방향을 구할 때도 보지 않고, 빠진 사슬의 본도 보지 않는다.
TEST(RetargetStride_LeavesOutBonesThatAreNotEvaluated) {
    for (const bool usesChain : {false, true}) {
        StrideScene scene(525);
        scene.settings.warpForwards = 1.4f;
        scene.settings.sidewaysOffset = 2.0f;
        if (usesChain) {
            scene.settings.directionSource = StrideDirectionSource::Chain;
            scene.settings.directionChain = scene.Intern("arm_l");
        }

        REQUIRE(scene.BindStride());
        scene.PoseSource();
        Array<uint16> evaluated(scene.allocator);
        for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
            const bool isLeftOut =
                bone == scene.target.Find("hand_l") || bone == scene.target.Find("finger_l");
            if (!isLeftOut) {
                REQUIRE(evaluated.TryPushBack(static_cast<uint16>(bone)));
            }
        }

        const Array<Transform3f> component = scene.source.PoseComponent();
        RetargetInput input;
        input.source = component.View();
        REQUIRE(scene.local.TryResize(scene.target.Count()));
        for (uint32 bone = 0; bone < scene.target.Count(); ++bone) {
            scene.local[bone] = scene.target.reference[bone];
        }

        CHECK(scene.runner.Run(input, scene.local.View(), evaluated.View()).rejectedStep ==
              RetargetResult::None);
        scene.result = scene.target.ComponentOf(scene.local.View());
        const UeStrideGoal goals[] = {scene.GoalOf(Limbs[1]), scene.GoalOf(Limbs[2]),
                                      scene.GoalOf(Limbs[3])};
        UeStrideBody body = FindStrideBodyFromGoals(goals);
        if (usesChain) {
            Array<Transform3d> start(scene.allocator);
            Array<Transform3d> now(scene.allocator);
            for (const StringView name : {"clavicle_l", "upperarm_l", "lowerarm_l"}) {
                const uint32 bone = scene.target.Find(name);
                REQUIRE(start.TryPushBack(scene.binding->Target().PoseComponent(bone)));
                REQUIRE(now.TryPushBack(scene.before[bone]));
            }

            body = FindStrideBodyFromChain(start.View(), now.View(), Vec3d::UnitX());
        }

        for (usize index = 0; index < 3; ++index) {
            CHECK(ik_test::NearPoint(
                WarpStrideLikeUe(goals[index], body, Vec3d::UnitX(), scene.settings),
                scene.After(Limbs[index + 1].end), 5.0e-3));
        }
    }
}

TEST(RetargetStride_RestsWithNothingToDo) {
    constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();
    for (uint32 kind = 0; kind < 8; ++kind) {
        StrideScene scene(526);
        scene.settings.warpForwards = 2.0f;
        bool isReported = true;
        switch (kind) {
        case 0:
            scene.settings.warpForwards = 1.0f;
            isReported = false;
            break;
        case 1:
            scene.settings.alpha = 0.0f;
            isReported = false;
            break;
        case 2:
            for (const Limb& limb : Limbs) {
                scene.AddSettings(limb.chain).isEnabled = false;
            }

            isReported = false;
            break;
        case 3:
            scene.settings.alpha = NotANumber;
            break;
        case 4:
            scene.settings.warpForwards = NotANumber;
            break;
        case 5:
            scene.settings.warpSplay = NotANumber;
            break;
        case 6:
            scene.settings.sidewaysOffset = NotANumber;
            break;
        default:
            scene.settings.directionSource = StrideDirectionSource::Chain;
            scene.settings.directionChain = scene.Intern("tail");
            break;
        }

        REQUIRE(scene.BindStride());
        REQUIRE(scene.binding->Issues().Size() == (isReported ? 1u : 0u));
        if (isReported) {
            const RetargetBindIssue& issue = scene.binding->Issues()[0];
            CHECK(issue.kind == (kind == 7 ? Issue::MissingChain : Issue::InvalidSetting));
            CHECK(issue.isResting);
            CHECK(issue.goalStep == 0);
        }

        scene.PoseSource();
        CHECK(scene.Run().rejectedStep == RetargetResult::None);
        CHECK(ik_test::NearPoint(scene.GoalOf(Limbs[2]).position, scene.After("toe_l"), 1.0e-3));
    }
}

// 음수인 비율은 0이다.
TEST(RetargetStride_LimitsTheWarp) {
    StrideScene negative(527);
    StrideScene zero(527);
    negative.settings.warpForwards = -3.0f;
    negative.settings.warpSplay = -1.0f;
    zero.settings.warpForwards = 0.0f;
    zero.settings.warpSplay = 0.0f;
    for (StrideScene* const scene : {&negative, &zero}) {
        REQUIRE(scene->BindStride());
        scene->PoseSource();
        (void)scene->Run();
    }

    CHECK(NearPose(negative.result.View(), zero.result.View(), 1.0e-6, 1.0e-3));
}

} // namespace rocks::retarget_stride_tests_file
