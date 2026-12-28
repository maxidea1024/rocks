#include "RetargetNodeTestScene.h"

#include <PoseRetargetAnimation/PoseRetargetInput.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

// 컴포넌트가 준 값을 노드가 쓰는 규칙이다(Docs/Design/PoseRetarget 5.3절).
namespace pose_retarget_node_input_tests {

using namespace pose_retarget_node_test;

constexpr double Frame = 0.125;
constexpr ObjectHandle FirstAsset{.registry = 1, .slot = 7, .generation = 1};
constexpr ObjectHandle SecondAsset{.registry = 1, .slot = 8, .generation = 1};
constexpr ObjectHandle Lift{.registry = 1, .slot = 20, .generation = 1};
constexpr ObjectHandle OtherLift{.registry = 1, .slot = 21, .generation = 1};

AnimationGraphEvaluation PlacedAt(const Vec3d& place) noexcept {
    AnimationGraphEvaluation options;
    options.componentToWorld = Transform(Quatd::Identity(), place, Vec3d::One());
    options.teleportDistance = 100.0f;
    return options;
}

struct InputScene : RetargetNodeScene {
    InputScene() noexcept : otherLog(Memory()) {
    }

    // 컴포넌트의 값과 부모 메시의 자세를 함께 준다.
    bool FollowWith(const PoseRetargetInput& given,
                    AnimationGraphEvaluation options = {}) noexcept {
        return options.inputs.Add(given) && Follow(options);
    }

    bool StepWith(const PoseRetargetInput& given,
                  const AnimationGraphEvaluation& options = {}) noexcept {
        return Update(Frame) && FollowWith(given, options);
    }

    // seen에 적는 다른 사본이다.
    SharedPtr<const RetargetTemplate> MakeTemplate(FollowLog& seen) noexcept {
        auto made = SharedPtr<RetargetTemplate>::TryMake(Memory(), Memory());
        auto step = FollowStep::Make(seen, Memory());
        if (!made || !step || !made.Value()->name.TryAssign("Other") ||
            !made.Value()->steps.TryPushBack({.step = Move(step.Value())})) {
            return {};
        }

        return SharedPtr<const RetargetTemplate>(Move(made.Value()));
    }

    FollowLog otherLog;
};

TEST(PoseRetargetNodeInput_GivenMeshesAreFollowed) {
    test::script_world::Logs logs;
    InputScene scene;
    REQUIRE((scene.ready && scene.StartNode({.sourceMode = RetargetSourceMode::GivenMesh})));
    const auto before = logs.Warnings();
    // 부모 메시만 있으면 쉰다. 시작하는 평가에서는 알리지 않고, 그 뒤로 한 번 알린다.
    REQUIRE(scene.Follow());
    CHECK(scene.IsReferencePose() && logs.Warnings() == before);
    REQUIRE((scene.Step() && scene.Step()));
    CHECK(scene.IsReferencePose() && logs.Warnings() == before + 1);
    CHECK(logs.Contains("no component gives it a source mesh"));

    PoseRetargetInput given;
    given.hasSource = true;
    given.source = scene.SourceView();
    REQUIRE((scene.Update(Frame) && [&] {
        AnimationGraphEvaluation options;
        return options.inputs.Add(given) && scene.EvaluateWith(options);
    }()));
    CHECK(scene.FollowsSource());

    // 메시를 읽는 중이면 알리지 않는다.
    given.source = {};
    REQUIRE(scene.StepWith(given));
    CHECK(scene.IsReferencePose() && logs.Warnings() == before + 1);
}

// 부모 메시를 따르는 노드는 컴포넌트의 원본을 보지 않는다.
TEST(PoseRetargetNodeInput_ParentNodesIgnoreTheGivenMesh) {
    InputScene scene;
    REQUIRE((scene.ready && scene.StartNode()));
    PoseRetargetInput given;
    given.hasSource = true;
    REQUIRE(scene.StepWith(given));
    CHECK(scene.FollowsSource());
}

TEST(PoseRetargetNodeInput_ComponentValuesWin) {
    InputScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef speed = scene.t.Constant(1.0f);
    const AnimationValueRef crouched = scene.Bool("Crouched", true);
    REQUIRE(scene.StartNode({}, {{"Speed"}, {"Crouched", RetargetGameValueKind::Bool}},
                            {speed, crouched}));
    const Name speedName = scene.N("Speed");
    const Name aimName = scene.N("Aim");
    const RetargetGameValue values[] = {RetargetGameValue::Number(speedName, 3.0),
                                        RetargetGameValue::Vector(aimName, Vec3d(1.0, 2.0, 3.0))};
    PoseRetargetInput given;
    given.gameValues = values;
    REQUIRE(scene.StepWith(given));
    // 이름이 같으면 러너는 앞의 것을 쓴다.
    const RetargetGameValue* const seen = scene.log.Value(speedName);
    REQUIRE(seen != nullptr);
    CHECK(seen->components[0] == 3.0);
    CHECK(scene.log.Value(aimName) != nullptr);
    CHECK(scene.log.Value(scene.N("Crouched")) != nullptr);

    REQUIRE(scene.Step());
    REQUIRE(scene.log.Value(speedName) != nullptr);
    CHECK(scene.log.Value(speedName)->components[0] == 1.0);
    CHECK(scene.log.Value(aimName) == nullptr);
}

// 같은 에셋의 다른 사본으로 바꾸면 움직임이 이어지고, 다른 에셋이면 처음부터 시작한다.
TEST(PoseRetargetNodeInput_ProfilesKeepTheMemory) {
    InputScene scene;
    REQUIRE((scene.ready && scene.StartNode()));
    const auto first = scene.MakeTemplate(scene.otherLog);
    const auto second = scene.MakeTemplate(scene.otherLog);
    REQUIRE((first && second));
    PoseRetargetInput given;
    given.retarget = first;
    given.retargetAsset = FirstAsset;
    double place = 0.0;
    const auto step = [&]() noexcept {
        place += 10.0;
        CHECK(scene.StepWith(given, PlacedAt(Vec3d(place, 0.0, 0.0))));
        return scene.otherLog.motion.translation.x;
    };
    CHECK(step() == 0.0);
    CHECK(scene.log.runs == 0 && scene.otherLog.runs == 1);
    CHECK(math::IsNearlyEqual(step(), -10.0, 1.0e-6));

    given.retarget = second;
    CHECK(math::IsNearlyEqual(step(), -10.0, 1.0e-6));
    given.retargetAsset = SecondAsset;
    given.retarget = first;
    CHECK(step() == 0.0);
    CHECK(math::IsNearlyEqual(step(), -10.0, 1.0e-6));

    // 비우면 노드의 것이다.
    REQUIRE(scene.Step());
    CHECK(scene.log.runs == 1);
}

// 자기 자세를 고치는 노드도 준 에셋을 쓴다.
TEST(PoseRetargetNodeInput_InputPoseUsesTheGivenRetarget) {
    InputScene scene;
    REQUIRE((scene.ready && scene.StartNode({.sourceMode = RetargetSourceMode::InputPose})));
    PoseRetargetInput given;
    given.retarget = scene.MakeTemplate(scene.otherLog);
    given.retargetAsset = FirstAsset;
    REQUIRE((given.retarget && scene.StepWith(given)));
    CHECK(scene.otherLog.runs == 1 && scene.log.runs == 0);
    const Vec3 child(RetargetNodeScene::ClipX, 10.0f, 0.0f);
    CHECK(Near(scene.At(Child), child + Vec3(FollowStep::Shift)));
    REQUIRE((scene.Update(Frame) && scene.EvaluateWith({})));
    CHECK(scene.log.runs == 1);
}

TEST(PoseRetargetNodeInput_FeetRideTheGround) {
    InputScene scene;
    REQUIRE((scene.ready && scene.StartNode()));
    PoseRetargetInput given;
    given.ground = Lift;
    const auto step = [&](const Vec3d& mesh, const Vec3d& lift, double yaw = 0.0) noexcept {
        given.groundToWorld =
            Transform3d(Rotator<double>(0.0, yaw, 0.0).ToQuaternion(), lift, Vec3d(1.0, 2.0, 3.0));
        CHECK(scene.StepWith(given, PlacedAt(mesh)));
        return scene.log.motion.translation;
    };
    (void)step(Vec3d(0.0, 0.0, 0.0), Vec3d(5.0, 0.0, 0.0));
    // 발판과 함께 가면 발판에 대해서는 움직이지 않은 것이다.
    CHECK(Near(step(Vec3d(0.0, 0.0, 50.0), Vec3d(5.0, 0.0, 50.0)), Vec3d::Zero()));
    CHECK(Near(step(Vec3d(2.0, 0.0, 90.0), Vec3d(5.0, 0.0, 90.0)), Vec3d(-2.0, 0.0, 0.0)));
    // 멀리 옮겨도 발판을 따라갔으면 순간 이동이 아니다.
    CHECK(Near(step(Vec3d(2.0, 0.0, 900.0), Vec3d(5.0, 0.0, 900.0)), Vec3d::Zero()));
    CHECK(scene.log.forgets == 0);
    // 발판이 제자리에서 돌면 위의 자리도 돈다. 메시는 발판에서 (-3, 0)에 있었다.
    CHECK(Near(step(Vec3d(5.0, -3.0, 900.0), Vec3d(5.0, 0.0, 900.0), 90.0), Vec3d::Zero()));

    // 다른 발판으로 옮겨 탄 프레임에는 발판이 움직이지 않은 것이다.
    given.ground = OtherLift;
    CHECK(Near(step(Vec3d(6.0, -3.0, 900.0), Vec3d(0.0, 0.0, 0.0), 90.0), Vec3d(-1.0, 0.0, 0.0)));
    given.ground = {};
    CHECK(Near(step(Vec3d(7.0, -3.0, 900.0), Vec3d(0.0, 0.0, 70.0)), Vec3d(-1.0, 0.0, 0.0)));
}

// 쉬는 동안의 시간은 다시 옮길 때 주지 않는다.
TEST(PoseRetargetNodeInput_RestingTimeIsDropped) {
    InputScene scene;
    REQUIRE((scene.ready && scene.StartNode() && scene.Step()));
    for (int frame = 0; frame < 5; ++frame) {
        REQUIRE((scene.Update(Frame) && scene.EvaluateWith({})));
    }

    REQUIRE(scene.Step(Frame));
    CHECK(scene.log.deltaSeconds == Frame);
}

// 이름이 다른 곳에 있는 메시와는 본을 짝지을 수 없다.
TEST(PoseRetargetNodeInput_OtherNamePoolsAreRejected) {
    test::script_world::Logs logs;
    InputScene scene;
    REQUIRE((scene.ready && scene.StartNode()));
    NamePool otherNames(scene.Memory());
    auto foreign = SharedPtr<SkinnedMeshShared>::TryMake(scene.Memory(), scene.Memory());
    REQUIRE(foreign);
    foreign.Value()->names = &otherNames;
    SkeletalMeshPoseView view = scene.SourceView();
    view.mesh = SharedPtr<const SkinnedMeshShared>(Move(foreign.Value()));
    const auto before = logs.Warnings();
    for (int frame = 0; frame < 2; ++frame) {
        REQUIRE((scene.Update(Frame) && scene.EvaluateFrom(view)));
        CHECK(scene.IsReferencePose());
    }

    CHECK(logs.Warnings() == before + 1);
    CHECK(logs.Contains("could not be connected to the source mesh"));
}

// 자세를 고치는 노드는 커브를 보고, 부모 메시를 따르는 그래프도 마찬가지다.
TEST(PoseRetargetNodeInput_ReadsCurves) {
    InputScene scene;
    REQUIRE((scene.ready && scene.StartNode()));
    CHECK(scene.graph->ReadsCurves());
    PlayScene plain;
    REQUIRE((plain.ready && plain.AddHold(RetargetNodeScene::ClipX)));
    (void)plain.t.Pose(AnimationOutputNodeKey, {1});
    (void)plain.PlayClip(0);
    REQUIRE(plain.Start());
    CHECK(!plain.graph->ReadsCurves());
}

} // namespace pose_retarget_node_input_tests
