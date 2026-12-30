#include "AnimationGraphCallTestScene.h"

#include <AnimationGraph/AnimationGraphEvaluation.h>
#include <AnimationGraph/AnimationPathTarget.h>
#include <AnimationGraph/AnimationPathName.h>
#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>
#include <Base/InitializerList.h>

// 후처리 그래프로 도는 인스턴스다(Docs/Design/AnimationGraph 19.9절): 바깥에서 준 입력 pose와
// "PostProcess"로 시작하는 경로.
namespace animation_post_process_graph_tests {

using namespace animation_graph_play_test;

constexpr float GivenX = 7.0f;
constexpr float GivenCurve = 0.5f;

struct InputScene : CallScene {
    InputScene() noexcept : given(Memory()), channels(Memory()) {
        REQUIRE(AddHold(1.0f) && given.TryResize(PlayBoneCount) &&
                channels.curves.TrySet(N("smile"), GivenCurve));
        given[Child].translation = Vec3(GivenX, 10.0f, 0.0f);
    }

    // child가 GivenX만큼 나가 있고 커브 smile이 있는 입력을 주고 평가한 child의 x다.
    float EvaluateGiven(double seconds) noexcept {
        AnimationGraphEvaluation options;
        options.input.local = given.View();
        options.input.channels = &channels;
        CHECK(Update(seconds) && graph->Evaluate(clips.required, pose, poseChannels, options));
        return X();
    }

    Array<Transform3f> given;
    PoseChannels channels;
};

// 주 그래프의 입력 pose 노드가 준 자세와 커브를 낸다. 주지 않으면 참조 pose다.
TEST(AnimationPostProcessGraph_InputPose) {
    InputScene scene;
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.InputPose("Pose");
    REQUIRE(scene.Start());
    CHECK(scene.EvaluateGiven(0.125) == GivenX);
    CHECK(scene.poseChannels.curves.Get(scene.N("smile")) == GivenCurve && scene.BuffersAreFree());
    CHECK(scene.Slide(0.125) == 0.0f && scene.poseChannels.curves.Size() == 0);

    // 준 자세를 다른 자세와 섞는다.
    InputScene mixed;
    (void)mixed.t.Pose(AnimationOutputNodeKey, {1});
    (void)mixed.Blend(2, 3, mixed.t.Constant(0.5f));
    (void)mixed.InputPose("Pose");
    (void)mixed.PlayClip(0);
    REQUIRE(mixed.Start());
    CHECK(Near(mixed.EvaluateGiven(0.125), (GivenX + 1.0f) * 0.5f, PlayTolerance));
}

// 불린 그래프의 입력은 부르는 노드가 준 것이다. 바깥에서 준 자세가 바로 들어가지 않는다.
TEST(AnimationPostProcessGraph_CalledGraphsDoNotSeeTheInput) {
    InputScene linked;
    const uint32 passed = linked.TakePassGraph();
    (void)linked.t.Pose(AnimationOutputNodeKey, {1});
    (void)linked.CallGraph(passed, "Pass", {{"Base", 2}});
    (void)linked.InputPose("Pose");
    REQUIRE(linked.Start());
    CHECK(linked.EvaluateGiven(0.125) == GivenX && linked.BuffersAreFree());

    InputScene other;
    const uint32 alone = other.TakePassGraph();
    (void)other.t.Pose(AnimationOutputNodeKey, {1});
    (void)other.CallGraph(alone, "Pass", {{"Base", 2}});
    (void)other.t.Pose(AnimationReferencePoseNodeKey, {});
    REQUIRE(other.Start());
    CHECK(other.EvaluateGiven(0.125) == 0.0f);
}

// 인스턴스에 경로를 주면 받고 내는 이름이 모두 그것으로 시작한다.
TEST(AnimationPostProcessGraph_RootPath) {
    CallScene scene;
    const uint32 command = scene.t.Command(AnimationTransitionRequestedNodeKey, {});
    scene.CommandProperties<AnimationTransitionRequestedProperties>(
        [](NodePropertyWriter& writer) noexcept { return writer.WriteText("name", "Go"); });
    const uint32 one = scene.Hold("One", 1.0f);
    const uint32 two = scene.Hold("Two", 2.0f);
    (void)scene.machine.Go(one, two,
                           MakeCondition(scene.t, TableBuilder::Result(command), {command}));
    scene.AddStates();
    const uint32 states = scene.TakeGraph();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(states, "Lower");
    REQUIRE(scene.Start());

    AnimationGraphInstance post(scene.Memory());
    REQUIRE(post.Initialize(scene.binding, 0, scene.N(AnimationPostProcessPathName)));
    AnimationTransitionRequestOptions options;
    options.lifetime = 1.0f;
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    REQUIRE(post.SetParameters(scene.values.View()) && post.Update(step));
    const Name machine = scene.N("PostProcess/Lower/Main");
    const Optional<Name> before = post.CurrentState(machine);
    CHECK(before && *before == scene.N("One"));
    CHECK(!post.CurrentState(scene.N("Lower/Main")) && !post.CurrentState(scene.N("Main")));
    REQUIRE(post.RequestTransition(scene.N("Go"), options, 0.0) && post.Update(step));
    const Optional<Name> after = post.CurrentState(machine);
    CHECK(after && *after == scene.N("Two"));
    REQUIRE(post.StateChanges().Size() == 1);
    CHECK(post.StateChanges()[0].machine == machine);

    // 자료만 보고 찾을 때도 같다. 경로의 이름은 모두 pool에 있어야 한다.
    const Name alpha = scene.N("Alpha");
    auto target = ResolveAnimationPath(*scene.data, scene.N("PostProcess/Lower/Alpha"),
                                       AnimationPostProcessPathName);
    REQUIRE(target);
    CHECK(target.Value().name == alpha && target.Value().caller != nullptr &&
          target.Value().graph == scene.data->graphs[0].Get());
    for (const StringView outside : {StringView("Lower/Alpha"), StringView("PostProcess"),
                                     StringView("PostProcess/"), StringView("PostProcessor/A")}) {
        auto missed =
            ResolveAnimationPath(*scene.data, scene.N(outside), AnimationPostProcessPathName);
        CHECK(!missed && missed.Error() == ErrorCode::NotFound);
    }
}

TEST(AnimationPostProcessGraph_Names) {
    CallScene scene;
    NamePool& names = scene.clips.names;
    CHECK(IsPostProcessAnimationPath(names, scene.N("PostProcess/LookAt")));
    CHECK(IsPostProcessAnimationPath(names, scene.N("postprocess/Upper/Aim")));
    for (const StringView outside : {StringView("PostProcess"), StringView("PostProcessor/A"),
                                     StringView("Upper/PostProcess"), StringView("LookAt")}) {
        CHECK(!IsPostProcessAnimationPath(names, scene.N(outside)));
    }

    auto jump = TakePostProcessAnimationPath(names, scene.N("PostProcess/Jump"));
    REQUIRE(jump && jump.Value());
    CHECK(*jump.Value() == scene.N("Jump"));
    auto all = TakePostProcessAnimationPath(names, scene.N("PostProcess"));
    REQUIRE(all && all.Value());
    CHECK(all.Value()->IsNone());
    for (const StringView unnamed : {StringView("PostProcess/"), StringView("PostProcess/None"),
                                     StringView("PostProcess/_5")}) {
        auto taken = TakePostProcessAnimationPath(names, scene.N(unnamed));
        CHECK(!taken && taken.Error() == ErrorCode::InvalidArgument);
    }

    auto none = TakePostProcessAnimationPath(names, scene.N("Jump"));
    REQUIRE(none);
    CHECK(!none.Value());

    // 지우려고 찾는 것은 pool에 이름을 더하지 않는다.
    const auto known = FindPostProcessAnimationPath(names, scene.N("PostProcess/Jump"));
    CHECK(known && known.Value() && *known.Value() == scene.N("Jump"));
    const auto unseen = FindPostProcessAnimationPath(names, scene.N("PostProcess/Unseen"));
    CHECK(!unseen && unseen.Error() == ErrorCode::NotFound && !names.TryFind("Unseen"));
    const auto unnamed = FindPostProcessAnimationPath(names, scene.N("PostProcess/None"));
    CHECK(!unnamed && unnamed.Error() == ErrorCode::InvalidArgument);
    const auto whole = FindPostProcessAnimationPath(names, scene.N("PostProcess"));
    CHECK(whole && whole.Value() && whole.Value()->IsNone());
    const auto main = FindPostProcessAnimationPath(names, scene.N("Jump"));
    CHECK(main && !main.Value());

    // 다른 pool의 이름이다.
    NamePool others(scene.Memory());
    REQUIRE(others.Initialize(NamePoolConfig{}));
    auto stranger = others.TryIntern("PostProcess/Jump");
    REQUIRE(stranger);
    CHECK(!IsPostProcessAnimationPath(names, stranger.Value()));
    CHECK(!TakePostProcessAnimationPath(names, stranger.Value()));
    CHECK(!FindPostProcessAnimationPath(names, stranger.Value()));
}

} // namespace animation_post_process_graph_tests
