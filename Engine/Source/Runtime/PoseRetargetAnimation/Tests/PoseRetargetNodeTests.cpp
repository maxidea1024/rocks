#include "RetargetNodeTestScene.h"

#include "../Private/PoseRetargetAnimationSettings.h"

#include <AnimationGraph/AnimationGraphWarning.h>
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Platform/PlatformMath.h>
#include <ScriptWorld/Tests/ScriptWorldTestSupport.h>

// Pose Retarget 노드의 재생이다(Docs/Design/PoseRetarget 5.3·5.6절). step은 원본을 그대로 따르고 본
// 것을 적는 시험용이다.
namespace pose_retarget_node_tests {

using namespace pose_retarget_node_test;

constexpr RetargetNodeOptions FromInput{.sourceMode = RetargetSourceMode::InputPose};
constexpr double Frame = 0.125;

// --- 원본 ---

TEST(PoseRetargetNode_FollowsTheParentMesh) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.StartNode());
    CHECK(scene.graph->UsesInputs() && scene.graph->NeedsEveryBone());
    REQUIRE(scene.Step());
    CHECK(scene.FollowsSource());
    // 원본은 처음 만난 때 한 번만 연결한다. 갱신하지 않아도 원본의 새 자세를 따른다.
    scene.sourcePose[Tip].translation = Vec3(5.0f, 6.0f, 7.0f);
    REQUIRE(scene.Follow());
    CHECK(scene.FollowsSource());
    CHECK(scene.log.binds == 1 && scene.log.runs == 2);
    CHECK(!scene.graph->TakeInvalidValue() && scene.BuffersAreFree());
}

// 원본에 값이 없는 본은 리타깃 pose의 모양으로 부모에 잇는다. 그 칸은 읽지 않는다.
TEST(PoseRetargetNode_SkipsBonesTheSourceDidNotEvaluate) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    const float NotANumber = platform::PlatformMath::QuietNaN<float>();
    scene.sourcePose[Tip].translation = Vec3(NotANumber, 0.0f, 0.0f);
    const uint16 evaluated[] = {Root, Child};
    SkeletalMeshPoseView view = scene.SourceView();
    view.evaluated = evaluated;
    REQUIRE((scene.Update(Frame) && scene.EvaluateFrom(view)));
    scene.sourcePose[Tip].translation = scene.sourcePose[Child].translation + Vec3(0, 10.0f, 0);
    CHECK(scene.FollowsSource());
    CHECK(!scene.graph->TakeInvalidValue());
}

TEST(PoseRetargetNode_ChangesItsSourceMesh) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    REQUIRE(scene.Step());
    const auto first = scene.source;
    REQUIRE(scene.MakeSource());
    REQUIRE(scene.Step());
    CHECK(scene.FollowsSource());
    CHECK(scene.log.binds == 2);
    // 앞의 메시로 돌아오면 만들어 둔 연결을 쓴다. 처음 만난 것처럼 움직이지 않은 것이다.
    scene.source = first;
    AnimationGraphEvaluation moved;
    moved.componentToWorld = Transform(Quatd::Identity(), Vec3d(50.0, 0.0, 0.0), Vec3d::One());
    REQUIRE((scene.Update(Frame) && scene.Follow(moved)));
    CHECK(scene.log.binds == 2);
    CHECK(Near(scene.log.motion.translation, Vec3d::Zero()));
}

// 캐릭터 둘이 같은 원본의 연결 하나를 나눠 쓴다.
TEST(PoseRetargetNode_CharactersShareTheBinding) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    REQUIRE(scene.Step());
    auto second = SharedPtr<AnimationGraphInstance>::TryMake(scene.Memory(), scene.Memory());
    REQUIRE((second && second.Value()->Initialize(scene.binding)));
    scene.graph = Move(second.Value());
    REQUIRE(scene.Step());
    CHECK(scene.FollowsSource());
    CHECK(scene.log.binds == 1 && scene.log.runs == 2);
}

TEST(PoseRetargetNode_WithoutASourceIsTheReferencePose) {
    test::script_world::Logs logs;
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    const auto before = logs.Warnings();
    // 메시를 읽는 중인 것은 잘못이 아니다.
    REQUIRE((scene.Update(Frame) && scene.EvaluateFrom({})));
    CHECK(scene.IsReferencePose() && logs.Warnings() == before);

    for (int count = 0; count < 3; ++count) {
        REQUIRE((scene.Update(Frame) && scene.Evaluate()));
        CHECK(scene.IsReferencePose());
    }

    CHECK(logs.Warnings() == before + 1);
    CHECK(logs.Contains("HeroToGoblin"));

    // 다시 붙으면 따르고, 또 떨어져도 다시 알리지 않는다. 붙었다 떨어지기를 되풀이하는 캐릭터의
    // 로그가 넘치기 때문이다.
    REQUIRE(scene.Step());
    CHECK(scene.FollowsSource());
    REQUIRE((scene.Update(Frame) && scene.Evaluate()));
    CHECK(scene.IsReferencePose() && logs.Warnings() == before + 1);
}

// 준 메시를 기다리는 노드는 부모 메시를 말없이 따르지 않는다.
TEST(PoseRetargetNode_GivenMeshIgnoresTheParent) {
    test::script_world::Logs logs;
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode({.sourceMode = RetargetSourceMode::GivenMesh}));
    const auto before = logs.Warnings();
    REQUIRE((scene.Step() && scene.Step()));
    CHECK(scene.IsReferencePose() && scene.log.runs == 0);
    CHECK(logs.Warnings() == before + 1);
}

TEST(PoseRetargetNode_InputPoseIsItsOwnSource) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode(FromInput));
    CHECK(scene.log.binds == 1);
    REQUIRE((scene.Update(Frame) && scene.Evaluate()));
    const Vec3 shift(FollowStep::Shift);
    CHECK(Near(scene.At(Root), shift));
    CHECK(Near(scene.At(Child), Vec3(RetargetNodeScene::ClipX, 10.0f, 0.0f) + shift));
    CHECK(Near(scene.At(Tip), Vec3(RetargetNodeScene::ClipX, 20.0f, 0.0f) + shift));
    CHECK(Near(scene.poseChannels.curves.Get(scene.N("Smile")), 0.5f, PlayTolerance));
    // 부모 메시가 있어도 입력을 쓴다.
    const Vec3 tip = scene.At(Tip);
    REQUIRE(scene.Step());
    CHECK(Near(scene.At(Tip), tip) && scene.log.binds == 1);
}

// 속성은 본의 것이라 다른 메시에서 넘어오지 않는다. 대상의 입력에서 온 것만 남는다.
TEST(PoseRetargetNode_KeepsOnlyItsOwnAttributes) {
    RetargetNodeScene own;
    REQUIRE(own.ready && own.StartNode(FromInput));
    REQUIRE((own.Update(Frame) && own.Evaluate()));
    CHECK(own.poseChannels.attributes.Size() == 2);
    CHECK(own.FollowX(Child) == RetargetNodeScene::ClipX);

    RetargetNodeScene parent;
    REQUIRE(parent.ready && parent.StartNode());
    REQUIRE(parent.sourceAttributes.TrySet(Child, parent.N("Follow"), Vec3(1.0f, 0.0f, 0.0f)));
    REQUIRE(parent.Step());
    CHECK(parent.FollowsSource() && parent.poseChannels.attributes.IsEmpty());
}

// --- 시간 ---

TEST(PoseRetargetNode_AddsUpTheTimeOfUpdates) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    REQUIRE((scene.Update(0.25) && scene.Update(0.5) && scene.Follow()));
    CHECK(scene.log.deltaSeconds == 0.75);
    // 갱신하지 않은 평가와 질의는 시간이 흐르지 않는다.
    REQUIRE(scene.Follow());
    CHECK(scene.log.deltaSeconds == 0.0);
    REQUIRE(scene.Update(0.25));
    AnimationGraphEvaluation query;
    query.isQuery = true;
    REQUIRE(scene.Follow(query));
    CHECK(scene.log.deltaSeconds == 0.0 && scene.FollowsSource());
    REQUIRE(scene.Follow());
    CHECK(scene.log.deltaSeconds == 0.25);
}

// --- 메시의 움직임 ---

AnimationGraphEvaluation PlacedAt(const Vec3d& place, double yaw = 0.0) noexcept {
    AnimationGraphEvaluation options;
    options.componentToWorld =
        Transform(Rotator<double>(0.0, yaw, 0.0).ToQuaternion(), place, Vec3d::One());
    options.teleportDistance = 300.0f;
    return options;
}

TEST(PoseRetargetNode_GivesTheMotionOfTheMesh) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    REQUIRE((scene.Update(Frame) && scene.Follow(PlacedAt(Vec3d(100.0, 0.0, 0.0)))));
    // 처음에는 움직이지 않은 것이다.
    CHECK(Near(scene.log.motion.translation, Vec3d::Zero()));

    // 앞 자리에서 앞으로 10 갔으면 땅은 메시에서 뒤로 10 간다.
    REQUIRE((scene.Update(Frame) && scene.Follow(PlacedAt(Vec3d(110.0, 0.0, 0.0)))));
    CHECK(Near(scene.log.motion.translation, Vec3d(-10.0, 0.0, 0.0)));

    // 질의와 시간이 흐르지 않은 평가 사이의 움직임은 다음 것에 더한다.
    AnimationGraphEvaluation query = PlacedAt(Vec3d(115.0, 0.0, 0.0));
    query.isQuery = true;
    REQUIRE((scene.Update(Frame) && scene.Follow(query)));
    CHECK(Near(scene.log.motion.translation, Vec3d::Zero()));
    REQUIRE(scene.Follow(PlacedAt(Vec3d(120.0, 0.0, 0.0))));
    CHECK(Near(scene.log.motion.translation, Vec3d(-10.0, 0.0, 0.0)));
    REQUIRE(scene.Follow(PlacedAt(Vec3d(125.0, 0.0, 0.0))));
    CHECK(Near(scene.log.motion.translation, Vec3d::Zero()));
    REQUIRE((scene.Update(Frame) && scene.Follow(PlacedAt(Vec3d(130.0, 0.0, 0.0), 90.0))));
    // 왼쪽(+Y)으로 돌았으므로 앞 자리의 한 점은 그만큼 거꾸로 돈다.
    CHECK(Near(scene.log.motion.TransformPoint(Vec3d(10.0, 0.0, 0.0)), Vec3d::Zero()));
    CHECK(Near(scene.log.motion.TransformPoint(Vec3d(10.0, 5.0, 0.0)), Vec3d(5.0, 0.0, 0.0)));
    CHECK(scene.log.forgets == 0);
}

TEST(PoseRetargetNode_TeleportingForgets) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    REQUIRE((scene.Update(Frame) && scene.Follow(PlacedAt(Vec3d::Zero()))));
    REQUIRE((scene.Update(Frame) && scene.Follow(PlacedAt(Vec3d(1000.0, 0.0, 0.0)))));
    CHECK(scene.log.forgets == 1 && Near(scene.log.motion.translation, Vec3d::Zero()));
    // 그 자리에서 이어 간다.
    REQUIRE((scene.Update(Frame) && scene.Follow(PlacedAt(Vec3d(1001.0, 0.0, 0.0)))));
    CHECK(scene.log.forgets == 1);
    CHECK(Near(scene.log.motion.translation, Vec3d(-1.0, 0.0, 0.0)));
    // 거리를 정하지 않으면 보지 않는다.
    AnimationGraphEvaluation far = PlacedAt(Vec3d::Zero());
    far.teleportDistance = 0.0f;
    REQUIRE((scene.Update(Frame) && scene.Follow(far)));
    CHECK(scene.log.forgets == 1);
    CHECK(Near(scene.log.motion.translation, Vec3d(1001.0, 0.0, 0.0)));
}

TEST(PoseRetargetNode_AirborneMeshesStandStill) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef grounded = scene.Bool("Grounded", true);
    REQUIRE(scene.StartNode({.groundedPin = true}, {}, {grounded}));
    double place = 0.0;
    const auto move = [&](bool isGrounded) noexcept {
        scene.Set(grounded, Slot::FromBool(isGrounded));
        place += 10.0;
        CHECK((scene.Update(Frame) && scene.Follow(PlacedAt(Vec3d(place, 0.0, 0.0)))));
        return scene.log.motion.translation.x;
    };
    (void)move(true);
    CHECK(Near(Vec3d(move(true), 0.0, 0.0), Vec3d(-10.0, 0.0, 0.0)));
    CHECK(move(false) == 0.0);
    CHECK(move(false) == 0.0);
    // 땅에 내린 프레임에는 마지막 한 프레임만큼만 움직인 것이다.
    CHECK(Near(Vec3d(move(true), 0.0, 0.0), Vec3d(-10.0, 0.0, 0.0)));
}

// 다른 가지만 쓰이다가 돌아오면 처음부터다.
TEST(PoseRetargetNode_ForgetsWhenItComesBack) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef share = scene.Float("Share", 1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, share);
    (void)scene.PlayClip(0);
    scene.PlaceNode({}, {}, {});
    REQUIRE((scene.Start() && scene.MakeSource()));
    const auto play = [&](double seconds, double place) noexcept {
        return scene.Update(seconds) && scene.Follow(PlacedAt(Vec3d(place, 0.0, 0.0)));
    };
    REQUIRE((play(Frame, 0.0) && play(Frame, 10.0)));
    CHECK(Near(scene.log.motion.translation, Vec3d(-10.0, 0.0, 0.0)));
    // 갱신만 하고 평가하지 않은 시간도 버린다.
    const uint32 forgets = scene.log.forgets;
    REQUIRE(scene.Update(1.0));
    scene.Set(share, 0.0f);
    REQUIRE(play(Frame, 20.0));
    const uint32 runs = scene.log.runs;
    scene.Set(share, 1.0f);
    REQUIRE(play(Frame, 30.0));
    CHECK(scene.log.runs == runs + 1 && scene.log.forgets > forgets);
    CHECK(scene.log.deltaSeconds == Frame);
    CHECK(Near(scene.log.motion.translation, Vec3d::Zero()));
}

// --- 게임 값 ---

TEST(PoseRetargetNode_GivesThePinsAsGameValues) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready);
    const AnimationValueRef speed = scene.Float("Speed", 2.5f);
    REQUIRE(scene.StartNode({.groundedPin = true},
                            {{"Speed"},
                             {"Crouched", RetargetGameValueKind::Bool},
                             {"Aim", RetargetGameValueKind::Vector},
                             {"Lean", RetargetGameValueKind::Rotation}},
                            {scene.Bool("Grounded", true), speed, scene.Bool("Crouched", true),
                             scene.Vector("Aim", Vec3(1.0f, 2.0f, 3.0f)),
                             scene.Vector("Lean", Vec3(0.0f, 0.0f, 90.0f))}));
    REQUIRE(scene.Step());
    REQUIRE(scene.log.values.Size() == 4);
    const RetargetGameValue* const number = scene.log.Value(scene.N("Speed"));
    const RetargetGameValue* const crouched = scene.log.Value(scene.N("Crouched"));
    const RetargetGameValue* const aim = scene.log.Value(scene.N("Aim"));
    const RetargetGameValue* const lean = scene.log.Value(scene.N("Lean"));
    REQUIRE((number != nullptr && crouched != nullptr && aim != nullptr && lean != nullptr));
    CHECK(number->kind == RetargetGameValueKind::Number && number->components[0] == 2.5);
    CHECK(crouched->kind == RetargetGameValueKind::Bool && crouched->components[0] == 1.0);
    CHECK(aim->kind == RetargetGameValueKind::Vector && aim->components[0] == 1.0 &&
          aim->components[1] == 2.0 && aim->components[2] == 3.0);
    // Z의 90도는 yaw다.
    CHECK(lean->kind == RetargetGameValueKind::Rotation);
    const Quatd turn(lean->components[0], lean->components[1], lean->components[2],
                     lean->components[3]);
    CHECK(Near(turn.RotateVector(Vec3d(1.0, 0.0, 0.0)), Vec3d(0.0, 1.0, 0.0)));

    scene.Set(speed, -1.0f);
    REQUIRE(scene.Step());
    REQUIRE(scene.log.values.Size() == 4);
    CHECK(scene.log.Value(scene.N("Speed"))->components[0] == -1.0);
}

TEST(PoseRetargetNode_WarnsAboutPinsTheRetargetDoesNotKnow) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready);
    REQUIRE(
        scene.StartNode({}, {{"Sped"}, {"Crouched"}, {"Speed"}},
                        {scene.t.Constant(1.0f), scene.t.Constant(2.0f), scene.t.Constant(3.0f)}));
    const Span<const AnimationGraphWarning> warnings = scene.binding->Warnings();
    REQUIRE(warnings.Size() == 2);
    CHECK(warnings[0].kind == AnimationGraphWarningKind::NodeProblem &&
          warnings[0].name == scene.N("Sped") && warnings[0].index == RetargetNodeScene::Node);
    CHECK(warnings[1].name == scene.N("Crouched"));
    CHECK(StringView(warnings[0].problem) != StringView(warnings[1].problem));
    // 핀의 값은 모두 넘긴다. 컴포넌트가 준 다른 에셋은 알 수도 있고, 모르는 것은 러너가 쓰지
    // 않는다.
    REQUIRE(scene.Step());
    REQUIRE((scene.log.values.Size() == 3 && scene.log.Value(scene.N("Speed")) != nullptr));
    CHECK(scene.log.Value(scene.N("Speed"))->components[0] == 3.0);
}

// --- LOD ---

TEST(PoseRetargetNode_RestsInFarLods) {
    for (const bool takesInput : {false, true}) {
        RetargetNodeScene scene;
        REQUIRE(scene.ready);
        RetargetNodeOptions options;
        options.maxLod = 2;
        options.ikMaxLod = 0;
        options.sourceMode =
            takesInput ? RetargetSourceMode::InputPose : RetargetSourceMode::ParentMesh;
        REQUIRE(scene.StartNode(options));
        AnimationGraphStep step;
        step.deltaSeconds = Frame;
        uint32 runs = 0;
        for (const int32 lod : {0, 1, 2, 3, 0}) {
            step.lod = lod;
            REQUIRE((scene.Update(step) && scene.Follow()));
            if (lod > options.maxLod) {
                CHECK(takesInput ? Near(scene.At(Tip), Vec3(RetargetNodeScene::ClipX, 20.0f, 0.0f))
                                 : scene.IsReferencePose());
            } else {
                CHECK(takesInput || scene.FollowsSource());
                CHECK(scene.log.lod == static_cast<uint32>(lod));
                CHECK(scene.log.isIkEnabled == (lod <= options.ikMaxLod));
                ++runs;
            }

            CHECK(scene.log.runs == runs);
        }
    }
}

// --- 커브 ---

TEST(PoseRetargetNode_GivesAndCopiesTheCurvesOfTheSource) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    const Name smile = scene.N("Smile");
    REQUIRE(scene.sourceCurves.TrySet(smile, 0.75f));
    REQUIRE(scene.Step());
    REQUIRE(scene.log.curves.Size() == 1);
    CHECK(scene.log.curves[0].name == smile && scene.log.curves[0].value == 0.75f);
    CHECK(scene.poseChannels.curves.Get(smile) == 0.75f);
    // 커브를 구하지 않는 평가도 pose에 쓰는 커브는 읽는다.
    AnimationGraphEvaluation withoutCurves;
    withoutCurves.evaluatesCurves = false;
    REQUIRE(scene.Follow(withoutCurves));
    CHECK(scene.log.curves.Size() == 1 && scene.poseChannels.curves.Values().IsEmpty());
    // 원본에 커브가 없으면 비운다.
    SkeletalMeshPoseView view = scene.SourceView();
    view.curves = nullptr;
    REQUIRE((scene.Update(Frame) && scene.EvaluateFrom(view)));
    CHECK(scene.log.curves.IsEmpty() && scene.poseChannels.curves.Values().IsEmpty());
}

// --- 버린 값 ---

TEST(PoseRetargetNode_ReportsRejectedSteps) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    REQUIRE(scene.Step());
    CHECK(!scene.graph->TakeInvalidValue());
    scene.log.succeeds = false;
    REQUIRE((scene.Follow() && scene.Update(Frame)));
    CHECK(scene.graph->TakeInvalidValue());

    scene.log.succeeds = true;
    scene.sourcePose[Child].translation.x = platform::PlatformMath::QuietNaN<float>();
    REQUIRE((scene.Follow() && scene.Update(Frame)));
    CHECK(scene.graph->TakeInvalidValue());
}

class OtherNodeAsset final : public AnimationNodeAssetOf<OtherNodeAsset> {};

TEST(PoseRetargetNode_RefusesAnotherAsset) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready);
    auto other = SharedPtr<OtherNodeAsset>::TryMake(scene.Memory());
    REQUIRE(other);
    scene.nodeAssets[0] = SharedPtr<const AnimationNodeAsset>(Move(other.Value()));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    scene.PlaceNode({}, {}, {});
    const auto bound = scene.Bind(scene.Memory());
    CHECK(!bound && bound.Error() == ErrorCode::InvalidArgument);
}

// --- 메모리 ---

// 새 원본을 만난 프레임에만 할당한다. 그때 실패하면 기준 자세이고, 그 원본은 다시 시도하지 않는다.
TEST(PoseRetargetNode_AllocatesOnlyForNewSources) {
    test::script_world::Logs logs;
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    NFailAllocator failing(scene.Memory());
    auto binding = scene.BindData(scene.data, failing);
    REQUIRE(binding);
    auto instance = SharedPtr<AnimationGraphInstance>::TryMake(failing, failing);
    REQUIRE((instance && instance.Value()->Initialize(binding.Value())));
    scene.graph = Move(instance.Value());
    REQUIRE(scene.Update(Frame));
    REQUIRE(scene.EvaluateFrom({}));
    const auto before = logs.Warnings();
    failing.FailOnAttempt(1);
    REQUIRE(scene.Follow());
    CHECK(scene.IsReferencePose() && logs.Warnings() == before + 1);
    failing.DisableFailure();
    REQUIRE(scene.Step());
    CHECK(scene.IsReferencePose() && logs.Warnings() == before + 1);

    REQUIRE((scene.MakeSource() && scene.Step()));
    CHECK(scene.FollowsSource());
    const uint64 attempts = failing.Attempts();
    REQUIRE((scene.Step() && scene.Step()));
    CHECK(failing.Attempts() == attempts);
    scene.graph.Reset();
}

TEST(PoseRetargetNode_AllocationFailures) {
    RetargetNodeScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.StartNode(FromInput, {{"Speed"}}, {scene.t.Constant(1.0f)}));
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

        if (auto updated = instance.Update({.deltaSeconds = Frame}); !updated) {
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

TEST(PoseRetargetNode_ConsoleVariableTurnsItOff) {
    test::config::ConfigFixture settings{test::config::DevelopmentRules()};
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterPoseRetargetAnimationSettings(context));
    REQUIRE((context.Sync() && context.CompleteStartup()));
    RetargetNodeScene scene;
    REQUIRE(scene.ready && scene.StartNode());
    REQUIRE(scene.Step());
    CHECK(scene.FollowsSource());
    const auto run = [&](StringView line) noexcept {
        // 모르는 이름과 거부한 값도 성공으로 돌아온다.
        const auto executed = context.ExecuteConsoleLine(line, {});
        return executed && executed.Value() == config::ConsoleLineResult::Queued &&
               context.Sync().IsOk();
    };
    REQUIRE(run("animation.pose_retarget.enabled false"));
    REQUIRE(scene.Step());
    CHECK(scene.IsReferencePose());
    REQUIRE(run("animation.pose_retarget.enabled true"));
    REQUIRE(scene.Step());
    CHECK(scene.FollowsSource());
}

} // namespace pose_retarget_node_tests
