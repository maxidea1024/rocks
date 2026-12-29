#include "IkRigNodeTestScene.h"

#include "../Private/IkRigAnimationSettings.h"

#include <Config/Tests/ConfigTestSupport.h>

#include <AnimationGraph/AnimationGraphWarning.h>
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <string.h>

// IK Rig 노드의 재생이다(Docs/Design/IkRig 5.2·5.5절). 솔버는 목표를 그대로 따르는 시험용이다.
namespace ik_rig_node_tests {

using namespace ik_rig_node_test;

bool SamePose(Span<const Transform3f> left, Span<const Transform3f> right) noexcept {
    return left.Size() == right.Size() &&
           memcmp(left.Data(), right.Data(), left.Size() * sizeof(Transform3f)) == 0;
}

// --- 세기 ---

TEST(IkRigNode_FullWeightIsTheSolve) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef target = scene.Vector("Hand", PinTarget);
    REQUIRE(scene.StartIk({{"hand"}}, {scene.t.Constant(1.0f), target}));
    CHECK(scene.graph->UsesInputs());
    CHECK(Near(scene.Solve(), PinTarget));
    // 솔버가 옮기지 않은 본과 커브는 입력의 것이다.
    CHECK(scene.X() == IkNodeScene::ClipX);
    CHECK(Near(scene.poseChannels.curves.Get(scene.N("Smile")), 0.5f, PlayTolerance));
    CHECK(scene.poseChannels.attributes.Size() == 1);
    CHECK(scene.FollowX(Child) == IkNodeScene::ClipX);
    CHECK(!scene.graph->TakeInvalidValue());
    CHECK(scene.BuffersAreFree());

    scene.SetVector(target, Vec3(1.0f, 2.0f, 3.0f));
    CHECK(Near(scene.Solve(), Vec3(1.0f, 2.0f, 3.0f)));
}

TEST(IkRigNode_ZeroWeightIsTheInput) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef weight = scene.Float("Weight", 0.0f);
    const AnimationValueRef target = scene.Vector("Hand", PinTarget);
    REQUIRE(scene.StartIk({{"hand"}}, {weight, target}));
    PlayScene plain;
    REQUIRE(plain.ready && plain.AddHold(IkNodeScene::ClipX));
    (void)plain.t.Pose(AnimationOutputNodeKey, {1});
    (void)plain.PlayClip(0);
    REQUIRE(plain.Start());

    REQUIRE(scene.Update(0.125) && scene.Evaluate());
    REQUIRE(plain.Update(0.125) && plain.Evaluate());
    CHECK(SamePose(scene.pose.Local(), plain.pose.Local()));
    scene.Set(weight, 1.0f);
    CHECK(Near(scene.Solve(), PinTarget));
}

TEST(IkRigNode_HalfWeightBlendsEachBone) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef target = scene.Vector("Hand", PinTarget);
    REQUIRE(scene.StartIk({{"hand"}}, {scene.t.Constant(0.25f), target}));
    const Vec3 tip = scene.Solve();
    // child는 움직이지 않으므로 섞은 local의 자리가 곧 섞은 자리다.
    const Vec3 clip = IkNodeScene::ClipTip();
    CHECK(Near(tip, clip + (PinTarget - clip) * 0.25f));
    CHECK(scene.X() == IkNodeScene::ClipX);
    CHECK(Near(scene.poseChannels.curves.Get(scene.N("Smile")), 0.5f, PlayTolerance));
    CHECK(scene.BuffersAreFree());
}

// 가중이 커브면 가중의 핀이 없고 목표의 핀이 처음부터 온다. 커브는 앞 평가의 값이다.
TEST(IkRigNode_WeightFromACurve) {
    IkNodeScene scene;
    REQUIRE(scene.ready && scene.clips.AddCurve(0, WeightCurveName, 1.0f, 1.0f));
    IkNodeOptions options;
    options.weight = AnimationWeightSource::Curve;
    REQUIRE(scene.StartIk({{"hand"}}, {scene.Vector("Hand", PinTarget)}, options));
    (void)scene.Solve();
    CHECK(scene.IsAtClip());
    CHECK(Near(scene.Solve(), PinTarget));
}

TEST(IkRigNode_WeightFromASwitch) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    IkNodeOptions options;
    options.weight = AnimationWeightSource::Bool;
    const AnimationValueRef enabled =
        scene.Param("Enabled", AnimationValueType::Bool, Slot::FromBool(false));
    REQUIRE(scene.StartIk({{"hand"}}, {enabled, scene.Vector("Hand", PinTarget)}, options));
    (void)scene.Solve();
    CHECK(scene.IsAtClip());
    scene.Set(enabled, Slot::FromBool(true));
    CHECK(Near(scene.Solve(), PinTarget));
}

TEST(IkRigNode_FarLodPassesTheInput) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    IkNodeOptions options;
    options.maxLod = 1;
    REQUIRE(scene.StartIk({{"hand"}}, {scene.t.Constant(1.0f), scene.Vector("Hand", PinTarget)},
                          options));
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    for (const int32 lod : {0, 1, 2, 1}) {
        step.lod = lod;
        REQUIRE(scene.Update(step) && scene.Evaluate());
        CHECK(lod > options.maxLod ? scene.IsAtClip() : Near(scene.At(Tip), PinTarget));
    }
}

// 클립이 (3, 10, 0)으로 옮긴 child도 기준 자리 (0, 10, 0)에서 시작하고, 커브가 없다.
TEST(IkRigNode_StartsFromTheReferencePose) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    IkNodeOptions options;
    options.startsFromReferencePose = true;
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    REQUIRE(scene.StartIk({{"hand"}}, {weight, scene.Vector("Hand", PinTarget)}, options));
    CHECK(Near(scene.Solve(), PinTarget));
    CHECK(scene.X() == 0.0f);
    CHECK(scene.poseChannels.curves.Get(scene.N("Smile")) == 0.0f);
    scene.Set(weight, 0.0f);
    CHECK(Near(scene.Solve(), Vec3(0.0f, 20.0f, 0.0f)));
}

// 위치 핀과 비율 핀이 없는 칸은 그 값을 주지 않은 것이다.
TEST(IkRigNode_EveryPinCombination) {
    const Vec3 degrees(30.0f, 20.0f, 70.0f);
    const Quat turned(Rotator<double>(20.0, 70.0, 30.0).ToQuaternion());
    constexpr uint32 Combinations = 16;
    for (uint32 bits = 0; bits < Combinations; ++bits) {
        IkNodeScene scene;
        REQUIRE(scene.ready);
        GoalPins hand{"hand"};
        hand.position = (bits & 1) != 0;
        hand.positionAlpha = (bits & 2) != 0;
        hand.rotation = (bits & 4) != 0;
        hand.rotationAlpha = (bits & 8) != 0;
        // 뒤의 목표가 제 핀을 읽는지로 앞의 목표가 읽은 핀의 수를 본다.
        const GoalPins elbow{"elbow"};
        AnimationValueRef inputs[6];
        uint32 count = 0;
        inputs[count++] = scene.t.Constant(1.0f);
        if (hand.position) {
            inputs[count++] = scene.Vector("Position", PinTarget);
        }

        if (hand.position && hand.positionAlpha) {
            inputs[count++] = scene.t.Constant(0.5f);
        }

        if (hand.rotation) {
            inputs[count++] = scene.Vector("Rotation", degrees);
        }

        if (hand.rotation && hand.rotationAlpha) {
            inputs[count++] = scene.t.Constant(0.0f);
        }

        inputs[count++] = scene.Vector("Elbow", Vec3(1.0f, 8.0f, 2.0f));
        REQUIRE(scene.StartIk({hand, elbow},
                              std::initializer_list<AnimationValueRef>(inputs, inputs + count)));
        const Vec3 tip = scene.Solve();
        CHECK(Near(scene.At(Child), Vec3(1.0f, 8.0f, 2.0f)));
        const Vec3 clip = IkNodeScene::ClipTip();
        const float alpha = !hand.position ? 0.0f : (hand.positionAlpha ? 0.5f : 1.0f);
        CHECK(Near(tip, clip + (PinTarget - clip) * alpha));
        const bool turns = hand.rotation && !hand.rotationAlpha;
        const Quat expected = turns ? turned : Quat::Identity();
        CHECK(math::Abs(Dot(scene.RotationAt(Tip), expected)) > 1.0f - SolveTolerance);
    }
}

// --- 목표의 차례 ---

TEST(IkRigNode_GameGoalReplacesThePin) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.StartIk({{"hand"}}, {scene.t.Constant(1.0f), scene.Vector("Hand", PinTarget)}));
    REQUIRE(scene.Update(0.125));
    const Vec3 clip = IkNodeScene::ClipTip();
    const Name hand = scene.N("hand");
    const Name elbow = scene.N("elbow");

    // 핀만 있다.
    REQUIRE(scene.EvaluateGoals({}));
    CHECK(Near(scene.At(Tip), PinTarget));
    // 둘 다 있다. 비율까지 통째로 바뀐다.
    IkGoal goal = GoalAt(hand, Vec3d(-4.0, 2.0, 1.0));
    REQUIRE(scene.EvaluateGoals(Span<const IkGoal>(&goal, 1)));
    CHECK(Near(scene.At(Tip), Vec3(-4.0f, 2.0f, 1.0f)));
    goal.positionAlpha = 0.0f;
    REQUIRE(scene.EvaluateGoals(Span<const IkGoal>(&goal, 1)));
    CHECK(scene.IsAtClip());
    // 꺼진 목표도 핀을 이긴다.
    goal.positionAlpha = 1.0f;
    goal.isEnabled = false;
    REQUIRE(scene.EvaluateGoals(Span<const IkGoal>(&goal, 1)));
    CHECK(scene.IsAtClip());
    // 게임만 준 목표와, rig에 없는 이름이다.
    const IkGoal others[] = {GoalAt(elbow, Vec3d(1.0, 8.0, 2.0)),
                             GoalAt(scene.N("wing"), Vec3d(9.0, 9.0, 9.0))};
    REQUIRE(scene.EvaluateGoals(others));
    CHECK(Near(scene.At(Child), Vec3(1.0f, 8.0f, 2.0f)));
    CHECK(Near(scene.At(Tip), PinTarget));
    CHECK(!scene.graph->TakeInvalidValue());
    // 갱신하지 않아도 게임의 값이 사라지면 핀으로 돌아온다.
    REQUIRE(scene.Evaluate());
    CHECK(Near(scene.At(Tip), PinTarget) && Near(scene.At(Child), Vec3(3.0f, 10.0f, 0.0f)));
    CHECK(!Near(scene.At(Tip), clip));
}

TEST(IkRigNode_WithoutGoalsIsTheInput) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.StartIk({}, {scene.t.Constant(1.0f)}));
    (void)scene.Solve();
    CHECK(scene.IsAtClip());
    const IkGoal goal = GoalAt(scene.N("hand"), Vec3d(PinTarget));
    REQUIRE(scene.EvaluateGoals(Span<const IkGoal>(&goal, 1)));
    CHECK(Near(scene.At(Tip), PinTarget));
}

// --- 공간 ---

TEST(IkRigNode_WorldGoalsUseTheComponent) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    GoalPins hand{"hand"};
    hand.positionSpace = IkGoalSpace::World;
    REQUIRE(scene.StartIk({hand}, {scene.t.Constant(1.0f), scene.Vector("Hand", PinTarget)}));
    REQUIRE(scene.Update(0.125));
    AnimationGraphEvaluation options;
    options.componentToWorld.translation = Vec3d(10.0, 0.0, 0.0);
    options.componentToWorld.rotation = Rotator<double>(0.0, 90.0, 0.0).ToQuaternion();
    // world에서 (2, 5, 7)만큼 떨어진 자리는 yaw 90도인 메시에서 (5, -2, 7)이다.
    const Vec3 expected(5.0f, -2.0f, 7.0f);
    for (const bool isQuery : {false, true}) {
        options.isQuery = isQuery;
        REQUIRE(scene.EvaluateWith(options));
        CHECK(Near(scene.At(Tip), expected));
    }
}

TEST(IkRigNode_AdditivePinsOffsetTheBone) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    GoalPins hand{"hand"};
    hand.positionSpace = IkGoalSpace::Additive;
    REQUIRE(scene.StartIk({hand}, {scene.t.Constant(1.0f), scene.Vector("Hand", PinTarget)}));
    CHECK(Near(scene.Solve(), IkNodeScene::ClipTip() + PinTarget));
}

// --- 솔버의 기억 ---

// z가 지금까지 푼 수다.
TEST(IkRigNode_QueriesKeepTheMemory) {
    IkNodeScene scene(ProbeMode::Drift);
    REQUIRE(scene.ready);
    REQUIRE(
        scene.StartIk({{"hand"}}, {scene.t.Constant(1.0f), scene.Vector("Hand", Vec3::Zero())}));
    CHECK(scene.Solve().z == 0.0f);
    AnimationGraphEvaluation query;
    query.isQuery = true;
    for (int32 repeat = 0; repeat < 3; ++repeat) {
        REQUIRE(scene.EvaluateWith(query));
        CHECK(scene.At(Tip).z == 1.0f);
    }

    CHECK(scene.Solve().z == 1.0f);
    CHECK(scene.Solve().z == 2.0f);
}

// 한 번 갱신하고 두 번 평가해도 같다.
TEST(IkRigNode_EvaluatingTwiceIsTheSame) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.StartIk({{"hand"}}, {scene.t.Constant(0.5f), scene.Vector("Hand", PinTarget)}));
    const Vec3 first = scene.Solve();
    REQUIRE(scene.Evaluate());
    CHECK(Near(scene.At(Tip), first));
}

TEST(IkRigNode_ForgetsWhenItComesBack) {
    IkNodeScene scene(ProbeMode::Drift);
    REQUIRE(scene.ready && scene.AddHold(0.0f));
    const AnimationValueRef share = scene.Float("Share", 1.0f);
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    const AnimationValueRef target = scene.Vector("Hand", Vec3::Zero());
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, share);
    (void)scene.PlayClip(1);
    (void)scene.t.Pose(IkRigNodeKey, {4}, {weight, target});
    scene.WriteProperties({{"hand"}}, {});
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start());
    CHECK(scene.Solve().z == 0.0f);
    CHECK(scene.Solve().z == 1.0f);
    // 세기가 0인 동안은 노드가 계속 쓰이므로 기억이 남는다.
    scene.Set(weight, 0.0f);
    (void)scene.Solve();
    CHECK(scene.IsAtClip());
    scene.Set(weight, 1.0f);
    CHECK(scene.Solve().z == 2.0f);
    // 다른 가지만 쓰이다가 돌아오면 처음부터다.
    scene.Set(share, 0.0f);
    (void)scene.Solve();
    scene.Set(share, 1.0f);
    CHECK(scene.Solve().z == 0.0f);
}

// --- 버린 값 ---

TEST(IkRigNode_InvalidPinLeavesTheBone) {
    const float infinite = platform::PlatformMath::Infinity<float>();
    for (const bool breaksRotation : {false, true}) {
        IkNodeScene scene;
        REQUIRE(scene.ready);
        GoalPins hand{"hand"};
        hand.rotation = true;
        const Vec3 broken(infinite, 0.0f, 0.0f);
        REQUIRE(scene.StartIk({hand, {"elbow"}},
                              {scene.t.Constant(1.0f),
                               scene.Vector("Position", breaksRotation ? PinTarget : broken),
                               scene.Vector("Rotation", breaksRotation ? broken : Vec3::Zero()),
                               scene.Vector("Elbow", Vec3(1.0f, 8.0f, 2.0f))}));
        (void)scene.Solve();
        CHECK(scene.graph->TakeInvalidValue());
        CHECK(scene.IsAtClip());
        // 다른 목표는 돈다.
        CHECK(Near(scene.At(Child), Vec3(1.0f, 8.0f, 2.0f)));
    }
}

TEST(IkRigNode_RejectedSolveIsReported) {
    IkNodeScene scene(ProbeMode::Reject);
    REQUIRE(scene.ready);
    const AnimationValueRef weight = scene.Float("Weight", 0.5f);
    REQUIRE(scene.StartIk({{"hand"}}, {weight, scene.Vector("Hand", PinTarget)}));
    for (const float value : {0.5f, 1.0f}) {
        scene.Set(weight, value);
        (void)scene.Solve();
        CHECK(scene.graph->TakeInvalidValue());
        CHECK(scene.IsAtClip());
    }

    scene.Set(weight, 0.0f);
    (void)scene.Solve();
    CHECK(!scene.graph->TakeInvalidValue());
}

// --- LOD로 빠진 본 ---

TEST(IkRigNode_SkippedBonesStayOut) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.StartIk({{"hand"}, {"elbow"}},
                          {scene.t.Constant(1.0f), scene.Vector("Hand", PinTarget),
                           scene.Vector("Elbow", Vec3(1.0f, 8.0f, 2.0f))}));
    const uint16 kept[] = {Root, Child};
    RequiredBonesInput input;
    input.lodRequiredBones = kept;
    REQUIRE(BuildRequiredBones(scene.clips.bones, input, scene.clips.required));
    const Transform3f before = scene.pose.Local()[Tip];
    (void)scene.Solve();
    CHECK(Near(scene.At(Child), Vec3(1.0f, 8.0f, 2.0f)));
    const Transform3f after = scene.pose.Local()[Tip];
    CHECK(memcmp(&before, &after, sizeof(Transform3f)) == 0);
}

// --- 연결 ---

bool IsProblem(const AnimationGraphWarning& warning, Name name, uint32 item) noexcept {
    return warning.kind == AnimationGraphWarningKind::NodeProblem &&
           warning.index == IkNodeScene::IkNode && warning.name == name && warning.item == item &&
           warning.problem != nullptr;
}

TEST(IkRigNode_BindWarnsAndGoesOn) {
    constexpr bool WithGhost = true;
    IkNodeScene scene;
    REQUIRE(scene.ready && scene.AddRig(ProbeMode::Rest, WithGhost));
    IkNodeOptions options;
    options.rig = 1;
    REQUIRE(scene.StartIk(
        {{"hand"}, {"wing"}},
        {scene.t.Constant(1.0f), scene.Vector("Hand", PinTarget), scene.Vector("Wing", PinTarget)},
        options));
    const Span<const AnimationGraphWarning> warnings = scene.binding->Warnings();
    REQUIRE(warnings.Size() == 3);
    CHECK(IsProblem(warnings[0], scene.N("ghost"), AnimationGraphWarning::NoItem) ||
          IsProblem(warnings[0], scene.N("tail"), AnimationGraphWarning::NoItem));
    CHECK(IsProblem(warnings[1], Name(), IkNodeScene::SolverNumber));
    CHECK(IsProblem(warnings[2], scene.N("wing"), AnimationGraphWarning::NoItem));
    // 솔버가 쉬므로 클립 그대로다.
    (void)scene.Solve();
    CHECK(scene.IsAtClip() && !scene.graph->TakeInvalidValue());
}

class OtherNodeAsset final : public AnimationNodeAssetOf<OtherNodeAsset> {};

TEST(IkRigNode_RefusesAnotherAsset) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    auto other = SharedPtr<OtherNodeAsset>::TryMake(scene.Memory());
    REQUIRE(other &&
            scene.nodeAssets.TryPushBack(SharedPtr<const AnimationNodeAsset>(Move(other.Value()))));
    IkNodeOptions options;
    options.rig = 1;
    scene.PlaceIk({{"hand"}}, {scene.t.Constant(1.0f), scene.Vector("Hand", PinTarget)}, options);
    const auto bound = scene.Bind(scene.Memory());
    CHECK(!bound && bound.Error() == ErrorCode::InvalidArgument);
}

TEST(IkRigNode_AllocationFailures) {
    IkNodeScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.StartIk({{"hand"}}, {scene.t.Constant(0.5f), scene.Vector("Hand", PinTarget)}));
    NFailAllocator failing(scene.Memory());
    const auto run = [&]() noexcept {
        auto binding = scene.BindData(scene.data, failing);
        if (!binding) {
            return Result<void>::Failure(binding.Error());
        }

        AnimationGraphInstance instance(failing);
        if (auto made = instance.Initialize(binding.Value()); !made) {
            return made;
        }

        if (auto set = instance.SetParameters(scene.values.View()); !set) {
            return set;
        }

        if (auto updated = instance.Update({.deltaSeconds = 0.125}); !updated) {
            return updated;
        }

        return instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
    };
    REQUIRE(run());
    const uint64 attempts = failing.Attempts();
    REQUIRE(attempts > 0);
    for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        const auto failed = run();
        CHECK(!failed && failed.Error() == ErrorCode::OutOfMemory);
    }

    failing.DisableFailure();
    CHECK(run());
}

// --- 콘솔 변수 ---

TEST(IkRigNode_ConsoleVariablePassesTheInput) {
    test::config::ConfigFixture settings{test::config::DevelopmentRules()};
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterIkRigAnimationSettings(context));
    REQUIRE((context.Sync() && context.CompleteStartup()));
    IkNodeScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.StartIk({{"hand"}}, {scene.t.Constant(1.0f), scene.Vector("Hand", PinTarget)}));
    CHECK(Near(scene.Solve(), PinTarget));
    const auto run = [&](StringView line) noexcept {
        // 모르는 이름과 거부한 값도 성공으로 돌아온다.
        const auto executed = context.ExecuteConsoleLine(line, {});
        return executed && executed.Value() == config::ConsoleLineResult::Queued &&
               context.Sync().IsOk();
    };
    REQUIRE(run("animation.ik_rig.enabled false"));
    (void)scene.Solve();
    CHECK(scene.IsAtClip());
    REQUIRE(run("animation.ik_rig.enabled true"));
    CHECK(Near(scene.Solve(), PinTarget));
}

} // namespace ik_rig_node_tests
