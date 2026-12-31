#include "AnimationGraphCallTestScene.h"

#include <AnimationGraph/AnimationProgramLimits.h>
#include <AnimationGraph/AnimationTransitionRequestOptions.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationTransitionRequestedProperties.h>

// 그래프가 다른 그래프를 부르는 연결, 상한, 갱신과 경로다(Docs/Design/AnimationGraph
// 19.4–19.6절). 시간은 모두 이진 소수다.
namespace animation_graph_call_tests {

using namespace animation_graph_play_test;

// 클립 0은 x가 1, 클립 1은 5다. 안쪽은 클립 0과 입력을 Alpha(기본 0.25)로 섞는다.
struct MixScene : CallScene {
    MixScene() noexcept {
        REQUIRE(AddHold(1.0f) && AddHold(5.0f));
        const AnimationValueRef alpha = Float("Alpha", 0.25f);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)Blend(2, 3, alpha);
        (void)PlayClip(0);
        (void)InputPose("Base");
        mix = TakeGraph();
        (void)t.Pose(AnimationOutputNodeKey, {1});
    }

    ErrorCode BindError() noexcept {
        auto made = Bind(Memory());
        return made ? ErrorCode::None : made.Error();
    }

    uint32 mix = 0;
};

TEST(AnimationGraphCall_GivesInputsAndParameters) {
    MixScene unset;
    (void)unset.CallGraph(unset.mix, "Mix", {{"Base", 2}});
    (void)unset.PlayClip(1);
    REQUIRE(unset.Start());
    // 핀이 없는 파라미터는 불린 그래프의 기본값이다.
    CHECK(Near(unset.Slide(0.125), 2.0f, PlayTolerance));
    CHECK(unset.BuffersAreFree());

    MixScene set;
    const AnimationValueRef amount = set.Float("Amount", 0.5f);
    (void)set.CallGraph(set.mix, "Mix", {{"Base", 2}},
                        {{"Alpha", AnimationValueType::Float, amount}});
    (void)set.PlayClip(1);
    REQUIRE(set.Start());
    CHECK(Near(set.Slide(0.125), 3.0f, PlayTolerance));
    set.Set(amount, 1.0f);
    CHECK(Near(set.Slide(0.125), 5.0f, PlayTolerance));
}

TEST(AnimationGraphCall_ParametersCanComeFromCommands) {
    MixScene scene;
    const AnimationValueRef amount = scene.Float("Amount", 0.25f);
    const uint32 doubled = scene.t.Command("Animation.Add.Float", {amount, amount});
    (void)scene.CallGraph(scene.mix, "Mix", {{"Base", 2}},
                          {{"Alpha", AnimationValueType::Float, TableBuilder::Result(doubled)}},
                          {doubled});
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.125), 3.0f, PlayTolerance));
}

TEST(AnimationGraphCall_TwoCallsRunApart) {
    MixScene scene;
    const AnimationValueRef low = scene.t.Constant(0.0f);
    const AnimationValueRef high = scene.t.Constant(1.0f);
    const AnimationValueRef quarter = scene.t.Constant(0.25f);
    (void)scene.Blend(2, 3, quarter);
    (void)scene.CallGraph(scene.mix, "Low", {{"Base", 4}},
                          {{"Alpha", AnimationValueType::Float, low}});
    (void)scene.CallGraph(scene.mix, "High", {{"Base", 5}},
                          {{"Alpha", AnimationValueType::Float, high}});
    (void)scene.PlayClip(1);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    // 연결은 하나를 함께 쓰고 상태는 따로다.
    CHECK(scene.binding->Graphs().Size() == 1 && scene.binding->UnitCount() == 3);
    CHECK(Near(scene.Slide(0.125), 2.0f, PlayTolerance));
}

TEST(AnimationGraphCall_InputsWithoutACallerShowTheReferencePose) {
    CallScene scene;
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.InputPose("Base");
    REQUIRE(scene.AddHold(4.0f) && scene.Start());
    CHECK(scene.Slide(0.25) == 0.0f && scene.X(Tip) == 0.0f);
    CHECK(scene.poseChannels.curves.Size() == 0 && scene.BuffersAreFree());
}

TEST(AnimationGraphCall_UnusedInputsDoNotAdvance) {
    MixScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    const AnimationValueRef amount = scene.Float("Amount", 0.0f);
    (void)scene.CallGraph(scene.mix, "Mix", {{"Base", 2}},
                          {{"Alpha", AnimationValueType::Float, amount}});
    (void)scene.PlayClip(2);
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.5), 1.0f, PlayTolerance));
    scene.Set(amount, 1.0f);
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.125), 2.0f, PlayTolerance));
}

// 안쪽의 노드가 입력보다 표에서 뒤에 있어도 안쪽이 먼저다.
TEST(AnimationGraphCall_TheCalledGraphUpdatesBeforeItsInputs) {
    CallScene scene;
    REQUIRE(scene.AddHold(0.0f) && scene.AddHold(1.0f) && scene.clips.AddEvent(0, 0.25f) &&
            scene.clips.AddEvent(1, 0.25f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
    (void)scene.InputPose("Base");
    (void)scene.PlayClip(0);
    const uint32 graph = scene.TakeGraph();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(graph, "Call", {{"Base", 2}});
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    REQUIRE(scene.UpdateEvents(0.5) == 2);
    CHECK(scene.graph->Events()[0].source == scene.data->graphs[0]->clips[0].data.Get());
    CHECK(scene.graph->Events()[1].source == scene.data->clips[1].data.Get());
}

// --- 상태 기계와 경로 ---

// 안쪽은 요청 Go가 오면 One에서 Two로 가는 상태 기계다.
struct PathScene : CallScene {
    PathScene() noexcept {
        const uint32 command = t.Command(AnimationTransitionRequestedNodeKey, {});
        CommandProperties<AnimationTransitionRequestedProperties>(
            [](NodePropertyWriter& writer) noexcept { return writer.WriteText("name", "Go"); });
        const uint32 one = Hold("One", 1.0f);
        const uint32 two = Hold("Two", 2.0f);
        (void)machine.Go(one, two, MakeCondition(t, TableBuilder::Result(command), {command}));
        AddStates();
        locomotion = TakeGraph();
    }

    uint32 locomotion = 0;
};

TEST(AnimationGraphCall_StatesAreFoundByPath) {
    PathScene scene;
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(scene.locomotion, "Aim");
    const uint32 upper = scene.TakeGraph();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
    (void)scene.CallGraph(upper, "Upper");
    (void)scene.CallGraph(scene.locomotion, "Lower");
    REQUIRE(scene.Start());
    REQUIRE(scene.Advance(0.125));
    CHECK(scene.IsIn("One", "Upper/Aim/Main") && scene.IsIn("One", "Lower/Main"));
    CHECK(scene.Weight("One", "Lower/Main") == 1.0f);
    CHECK(!scene.graph->CurrentState(scene.N("Main")));
    CHECK(!scene.graph->CurrentState(scene.N("Aim/Main")));
    CHECK(!scene.graph->CurrentState(scene.N("Upper/Main")));

    // 요청은 모든 상태 기계에 간다. 이름은 경로로 알린다.
    AnimationTransitionRequestOptions options;
    options.lifetime = 1.0f;
    REQUIRE(scene.graph->RequestTransition(scene.N("Go"), options, scene.worldSeconds));
    REQUIRE(scene.Advance(0.125));
    CHECK(scene.IsIn("Two", "Upper/Aim/Main") && scene.IsIn("Two", "Lower/Main"));
    REQUIRE(scene.ChangeCount() == 2);
    const Name first = scene.graph->StateChanges()[0].machine;
    const Name second = scene.graph->StateChanges()[1].machine;
    CHECK(first == scene.N("Upper/Aim/Main") && second == scene.N("Lower/Main"));
}

// 자동 전이가 일어난 갱신의 번호다. 상태 Act의 pose를 add가 만든다.
template <typename AddPose>
uint32 AutomaticStep(CallScene& scene, AddPose add) noexcept {
    scene.ClearMachine();
    const uint32 act = scene.machine.State("Act");
    const uint32 idle = scene.machine.State("Idle");
    TransitionOptions options;
    options.seconds = 0.25f;
    (void)scene.machine.GoAtEnd(act, idle, options);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    const uint32 inputs[] = {3, 2};
    (void)scene.machine.Add(act, inputs);
    (void)scene.PlayClip(0);
    add();
    if (!Must(scene.Start())) {
        return 0;
    }

    constexpr uint32 Limit = 16;
    for (uint32 step = 1; step <= Limit; ++step) {
        CHECK(scene.Advance(0.125));
        if (scene.IsIn("Idle")) {
            return step;
        }
    }

    return Limit + 1;
}

TEST(AnimationGraphCall_AutomaticTransitionsSeeTheCalledPlayback) {
    PlayOptions once;
    once.loop = false;
    CallScene flat;
    REQUIRE(flat.AddHold(0.0f) && flat.AddSlide(0.0f, 8.0f));
    const uint32 expected = AutomaticStep(flat, [&]() noexcept { (void)flat.PlayClip(1, once); });
    CHECK(expected > 1 && expected < 10);

    // 안쪽의 재생이다.
    CallScene inside;
    REQUIRE(inside.AddHold(0.0f) && inside.AddSlide(0.0f, 8.0f));
    const uint32 clip = inside.TakeClipGraph(1, once);
    CHECK(AutomaticStep(inside, [&]() noexcept { (void)inside.CallGraph(clip, "Clip"); }) ==
          expected);

    // 안쪽에 셀 재생이 없으면 바깥 입력의 재생이 정한다.
    CallScene passed;
    REQUIRE(passed.AddHold(0.0f) && passed.AddSlide(0.0f, 8.0f));
    const uint32 pass = passed.TakePassGraph();
    CHECK(AutomaticStep(passed, [&]() noexcept {
              (void)passed.CallGraph(pass, "Pass", {{"Base", 4}});
              (void)passed.PlayClip(1, once);
          }) == expected);
}

// 부르는 노드의 가중이 아니라 안쪽 재생의 가중으로 견준다. 부르는 노드는 0.6이지만 안쪽의 재생은
// 0.3이어서, 0.4인 바깥의 재생이 정한다.
TEST(AnimationGraphCall_TheRemainingTimeUsesTheInnerWeight) {
    PlayOptions once;
    once.loop = false;
    CallScene scene;
    REQUIRE(scene.AddHold(0.0f) && scene.AddSlide(0.0f, 8.0f) && scene.clips.AddMover(1, 2, 8.0f));
    // 끝이 먼 재생 하나와 참조 pose를 반씩 섞는다.
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
    (void)scene.PlayClip(2, once);
    (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
    const uint32 half = scene.TakeGraph();
    const uint32 step = AutomaticStep(scene, [&]() noexcept {
        (void)scene.Blend(4, 5, scene.t.Constant(0.4f));
        (void)scene.CallGraph(half, "Half");
        (void)scene.PlayClip(1, once);
    });
    CHECK(step > 1 && step < 10);
}

TEST(AnimationGraphCall_ResetRestartsEveryGraph) {
    CallScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    const uint32 clip = scene.TakeClipGraph(0);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(clip, "Clip");
    REQUIRE(scene.Start());
    CHECK(Near(scene.Slide(0.5), 4.0f, PlayTolerance));
    scene.graph->Reset();
    CHECK(Near(scene.Slide(0.125), 1.0f, PlayTolerance));
}

// --- 연결과 상한 ---

TEST(AnimationGraphCall_BindingChecksTheSignature) {
    MixScene missing;
    (void)missing.CallGraph(missing.mix, "Mix");
    CHECK(missing.BindError() == ErrorCode::InvalidArgument);

    MixScene unknown;
    const AnimationValueRef one = unknown.t.Constant(1.0f);
    (void)unknown.CallGraph(unknown.mix, "Mix", {{"Base", 2}},
                            {{"Speed", AnimationValueType::Float, one}});
    (void)unknown.PlayClip(1);
    CHECK(unknown.BindError() == ErrorCode::InvalidArgument);

    MixScene typed;
    (void)typed.CallGraph(typed.mix, "Mix", {{"Base", 2}},
                          {{"Alpha", AnimationValueType::Bool, typed.always}});
    (void)typed.PlayClip(1);
    CHECK(typed.BindError() == ErrorCode::InvalidArgument);

    // 노드에만 있는 입력은 불린 그래프의 결과에 이어지지 않은 것이다.
    MixScene extra;
    (void)extra.CallGraph(extra.mix, "Mix", {{"Unused", 2}, {"Base", 3}});
    (void)extra.PlayClip(0);
    (void)extra.PlayClip(1);
    REQUIRE(extra.Start());
    CHECK(Near(extra.Slide(0.125), 2.0f, PlayTolerance));
    CHECK(extra.BuffersAreFree());
}

// 서로를 차례로 부르는 그래프 depth개를 만들고 주 그래프에서 부른다.
ErrorCode BindChain(uint32 depth) noexcept {
    CallScene scene;
    CHECK(scene.AddHold(1.0f));
    uint32 graph = scene.TakeClipGraph(0);
    for (uint32 level = 1; level < depth; ++level) {
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.CallGraph(graph, "Next");
        graph = scene.TakeGraph();
    }

    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(graph, "Next");
    auto made = scene.Bind(scene.Memory());
    CHECK(!made || made.Value()->CallDepth() == depth);
    return made ? ErrorCode::None : made.Error();
}

TEST(AnimationGraphCall_DepthIsLimited) {
    CHECK(BindChain(1) == ErrorCode::None);
    CHECK(BindChain(AnimationMaxCallDepth) == ErrorCode::None);
    CHECK(BindChain(AnimationMaxCallDepth + 1) == ErrorCode::InvalidArgument);
}

// 둘씩 부르는 그래프를 겹치면 단위가 255개다. 주 그래프가 그것과 extra개를 더 부른다.
ErrorCode MakeUnits(uint32 extra) noexcept {
    constexpr uint32 Levels = 7;
    CallScene scene;
    CHECK(scene.AddHold(1.0f));
    const uint32 leaf = scene.TakeClipGraph(0);
    uint32 graph = leaf;
    for (uint32 level = 0; level < Levels; ++level) {
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
        (void)scene.CallGraph(graph, "A");
        (void)scene.CallGraph(graph, "B");
        graph = scene.TakeGraph();
    }

    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    if (extra > 0) {
        (void)scene.Blend(2, 3, scene.t.Constant(0.5f));
        (void)scene.CallGraph(leaf, "Extra");
    }

    (void)scene.CallGraph(graph, "Tree");
    auto made = scene.Bind(scene.Memory());
    if (!Must(made.IsOk())) {
        return made.Error();
    }

    CHECK(made.Value()->UnitCount() == AnimationMaxGraphUnits + extra);
    AnimationGraphInstance instance(scene.Memory());
    const auto ready = instance.Initialize(made.Value());
    return ready ? ErrorCode::None : ready.Error();
}

TEST(AnimationGraphCall_UnitsAreLimited) {
    CHECK(MakeUnits(0) == ErrorCode::None);
    CHECK(MakeUnits(1) == ErrorCode::CapacityExceeded);
}

TEST(AnimationGraphCall_SharedGraphsBindOnce) {
    MixScene scene;
    (void)scene.CallGraph(scene.mix, "Mix", {{"Base", 2}});
    (void)scene.CallGraph(scene.mix, "Again", {{"Base", 3}});
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    Array<const AnimationGraphBinding*> graphs(scene.Memory());
    REQUIRE(scene.binding->CollectGraphs(graphs));
    CHECK(graphs.Size() == 2 && graphs[0] == scene.binding.Get());
    // (1 * 0.75 + 5 * 0.25)를 한 번 더 섞는다.
    CHECK(Near(scene.Slide(0.125), 1.25f, PlayTolerance));
}

// --- 할당 ---

// 안쪽의 섞기가 저장한 pose로 입력을 두 번 읽고, 바깥도 그 입력의 저장한 pose를 읽는다.
struct CallFailureScene : CallScene {
    CallFailureScene() noexcept : failing(clips.allocator) {
        REQUIRE(AddSlide(0.0f, 8.0f) && AddHold(3.0f) && clips.AddCurve(0, "Smile", 1.0f, 1.0f) &&
                clips.AddEvent(0, 0.0f, 1.0f));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)Blend(2, 3, t.Constant(0.5f));
        (void)UsePose(5);
        (void)Blend(4, 6, t.Constant(0.5f));
        (void)UsePose(5);
        (void)SavePose(7);
        (void)PlayClip(0);
        (void)InputPose("Base");
        const uint32 inner = TakeGraph();
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)Blend(2, 3, t.Constant(0.5f));
        (void)CallGraph(inner, "Inner", {{"Base", 4}});
        (void)UsePose(5);
        (void)UsePose(5);
        (void)SavePose(6);
        (void)PlayClip(1);
        auto made = Bind(Memory());
        started = made.IsOk() && pose.Reset(clips.bones);
        CHECK(started);
        if (made) {
            binding = Move(made.Value());
        }
    }

    NFailAllocator failing;
    bool started = false;
};

inline constexpr uint64 MaxCallAttempts = 4096;

TEST(AnimationGraphCall_MakingFailsAtEveryAllocation) {
    CallFailureScene scene;
    REQUIRE(scene.started);
    uint64 failures = 0;
    bool bound = false;
    for (uint64 attempt = 1; attempt < MaxCallAttempts && !bound; ++attempt) {
        scene.failing.FailOnAttempt(attempt);
        const auto made = scene.Bind(scene.failing);
        bound = made.IsOk();
        failures += bound ? 0 : 1;
        CHECK(bound || made.Error() == ErrorCode::OutOfMemory);
    }

    bool created = false;
    for (uint64 attempt = 1; attempt < MaxCallAttempts && !created; ++attempt) {
        scene.failing.FailOnAttempt(attempt);
        AnimationGraphInstance instance(scene.failing);
        const auto made = instance.Initialize(scene.binding);
        created = made.IsOk();
        failures += created ? 0 : 1;
        CHECK(created || made.Error() == ErrorCode::OutOfMemory);
    }

    scene.failing.DisableFailure();
    CHECK(bound && created && failures > 2);
}

// 두 겹 안쪽의 상태 기계는 경로를 글자로 만든다.
TEST(AnimationGraphCall_MakingPathsFailsAtEveryAllocation) {
    PathScene scene;
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(scene.locomotion, "Aim");
    const uint32 upper = scene.TakeGraph();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(upper, "Upper");
    REQUIRE(scene.Start());
    NFailAllocator failing(scene.Memory());
    bool created = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxCallAttempts && !created; ++attempt) {
        failing.FailOnAttempt(attempt);
        AnimationGraphInstance instance(failing);
        const auto made = instance.Initialize(scene.binding);
        created = made.IsOk();
        failures += created ? 0 : 1;
        CHECK(created || made.Error() == ErrorCode::OutOfMemory);
        failing.DisableFailure();
        if (created) {
            CHECK(instance.Update(AnimationGraphStep()) &&
                  instance.CurrentState(scene.N("Upper/Aim/Main")).HasValue());
        }
    }

    CHECK(created && failures > 0);
}

// 도중에 실패한 갱신 뒤에도 안쪽과 바깥이 이어서 돈다.
TEST(AnimationGraphCall_ContinuesAfterAFailedUpdate) {
    CallFailureScene scene;
    REQUIRE(scene.started);
    RandomStream random(1);
    AnimationGraphEventStep events{random};
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    step.events = &events;
    bool updated = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxCallAttempts && !updated; ++attempt) {
        scene.failing.DisableFailure();
        AnimationGraphInstance instance(scene.failing);
        REQUIRE(instance.Initialize(scene.binding));
        scene.failing.FailOnAttempt(attempt);
        const auto result = instance.Update(step);
        scene.failing.DisableFailure();
        updated = result.IsOk();
        failures += updated ? 0 : 1;
        CHECK(updated || result.Error() == ErrorCode::OutOfMemory);
        REQUIRE(instance.Update(step) &&
                instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
        CHECK(instance.Buffers().FreeCount() == instance.Buffers().Count());
        CHECK(instance.Events().Size() == 1);
    }

    CHECK(updated && failures > 0);
}

TEST(AnimationGraphCall_FailedEvaluationReturnsEveryBuffer) {
    CallFailureScene scene;
    REQUIRE(scene.started);
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    bool evaluated = false;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt < MaxCallAttempts && !evaluated; ++attempt) {
        AnimationGraphInstance instance(scene.failing);
        scene.failing.DisableFailure();
        REQUIRE(instance.Initialize(scene.binding) && instance.Update(step));
        scene.failing.FailOnAttempt(attempt);
        const auto result = instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
        scene.failing.DisableFailure();
        evaluated = result.IsOk();
        failures += evaluated ? 0 : 1;
        const AnimationPoseBufferPool& buffers = instance.Buffers();
        CHECK(buffers.FreeCount() == buffers.Count());
        // 갱신 없이 다시 평가하면 된다. 안쪽은 2.5이고 바깥이 그것과 3을 반씩 섞는다.
        REQUIRE(instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels));
        CHECK(Near(scene.X(), 2.75f, PlayTolerance) && buffers.FreeCount() == buffers.Count());
    }

    CHECK(evaluated && failures > 0);
}

TEST(AnimationGraphCall_StopsAllocatingAfterAWhile) {
    CallFailureScene scene;
    REQUIRE(scene.started);
    AnimationGraphInstance instance(scene.failing);
    REQUIRE(instance.Initialize(scene.binding));
    RandomStream random(1);
    AnimationGraphEventStep events{random};
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    step.events = &events;
    const auto runs = [&]() noexcept {
        return instance.Update(step) &&
               instance.Evaluate(scene.clips.required, scene.pose, scene.poseChannels);
    };
    for (uint32 warm = 0; warm < 8; ++warm) {
        REQUIRE(runs());
    }

    scene.failing.FailFromAttempt(1);
    CHECK(runs() && instance.Events().Size() == 1 && scene.failing.Attempts() == 0);
    scene.failing.DisableFailure();
}

} // namespace animation_graph_call_tests
