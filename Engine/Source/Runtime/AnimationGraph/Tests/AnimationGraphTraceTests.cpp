#include "AnimationGraphLayerTestScene.h"
#include "AnimationGraphRandomPlayTestScene.h"
#include "AnimationGraphSyncTestScene.h"

#include <AnimationGraph/Trace/AnimationGraphTrace.h>

// 진단이 읽는 실행 상태를 모으는 시험이다(Docs/Design/AnimationGraph 20.3절). 시간은 모두 이진
// 소수다.
namespace animation_graph_trace_tests {

using namespace animation_graph_play_test;

// 모으는 데 실패하면 시험도 실패한다.
void Collect(PlayScene& scene, AnimationGraphTrace& trace) noexcept {
    CHECK(scene.graph->CollectTrace(trace));
}

bool OnlyGraphs(const AnimationGraphTrace& trace) noexcept {
    return trace.nodes.IsEmpty() && trace.playbacks.IsEmpty() && trace.machines.IsEmpty() &&
           trace.states.IsEmpty();
}

bool IsEmptyTrace(const AnimationGraphTrace& trace) noexcept {
    return trace.graphs.IsEmpty() && OnlyGraphs(trace);
}

// 노드의 가중이다. 돌지 않았으면 음수다.
float NodeWeight(const AnimationGraphTrace& trace, uint32 graph, uint32 node) noexcept {
    const AnimationTracedNode* const found = trace.FindNode(graph, node);
    return found != nullptr ? found->weight : -1.0f;
}

// 바깥은 출력 <- 부르기 <- 클립 1이다. 안쪽은 클립 0과 입력을 0.25로 섞는다.
// 클립 0에는 내내 이어지는 구간 이벤트가 있다.
struct TraceCallScene : CallScene {
    TraceCallScene() noexcept {
        CHECK(AddHold(1.0f) && AddHold(5.0f) && clips.AddEvent(0, 0.0f, 1.0f));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)Blend(2, 3, t.Constant(0.25f));
        (void)PlayClip(0);
        (void)InputPose("Base");
        const uint32 mix = TakeGraph();
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)CallGraph(mix, "Mix", {{"Base", 2}});
        (void)PlayClip(1);
        started = Start();
        CHECK(started);
    }

    bool started = false;
};

// --- 그래프와 노드 ---

TEST(AnimationGraphTrace_NodesOfCalledGraphs) {
    TraceCallScene scene;
    REQUIRE(scene.started && scene.Update(0.125));
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);

    REQUIRE(trace.graphs.Size() == 2);
    const AnimationTracedGraph& outer = trace.graphs[0];
    const AnimationTracedGraph& inner = trace.graphs[1];
    CHECK(outer.path.IsNone() && outer.binding == scene.binding.Get());
    CHECK(outer.caller == NoTracedAnimationGraph);
    CHECK(outer.firstNode == 0 && outer.nodeCount == 3);
    CHECK(inner.path == scene.N("Mix") && inner.binding == scene.graph->FindGraph(scene.N("Mix")));
    CHECK(inner.caller == 0 && inner.callerNode == 1);
    CHECK(inner.firstNode == 3 && inner.nodeCount == 4);

    REQUIRE(trace.nodes.Size() == 7);
    for (uint32 index = 0; index < trace.nodes.Size(); ++index) {
        const uint32 graph = index < 3 ? 0u : 1u;
        CHECK(trace.nodes[index].graph == graph);
        CHECK(trace.nodes[index].node == index - trace.graphs[graph].firstNode);
        // 자세를 바깥에서 받는 것은 입력 pose뿐이다. 바깥의 클립이 준다.
        CHECK(trace.nodes[index].callerInput == (index == 6 ? 2u : NoTracedCallerInput));
    }

    CHECK(NodeWeight(trace, 0, 0) == 1.0f && NodeWeight(trace, 0, 1) == 1.0f);
    CHECK(Near(NodeWeight(trace, 1, 1), 1.0f, PlayTolerance));
    CHECK(Near(NodeWeight(trace, 1, 2), 0.75f, PlayTolerance));
    CHECK(Near(NodeWeight(trace, 1, 3), 0.25f, PlayTolerance));
    CHECK(Near(NodeWeight(trace, 0, 2), 0.25f, PlayTolerance));
    CHECK(trace.FindNode(0, 3) == nullptr && trace.FindNode(1, 4) == nullptr);
    CHECK(trace.machines.IsEmpty() && trace.states.IsEmpty());
}

// 앞의 갱신에서만 돈 노드는 나오지 않는다.
TEST(AnimationGraphTrace_OnlyTheLastUpdate) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(1.0f) && scene.AddHold(5.0f));
    const AnimationValueRef amount = scene.Float("Amount", 0.5f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, amount);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start() && scene.Update(0.125));
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);
    CHECK(trace.nodes.Size() == 4 && trace.playbacks.Size() == 2);

    scene.Set(amount, 1.0f);
    REQUIRE(scene.Update(0.125));
    Collect(scene, trace);
    REQUIRE(trace.nodes.Size() == 3 && trace.playbacks.Size() == 1);
    CHECK(trace.FindNode(0, 2) == nullptr && NodeWeight(trace, 0, 3) == 1.0f);
    CHECK(trace.nodes[trace.playbacks[0].node].node == 3 && trace.playbacks[0].asset == 1);
}

TEST(AnimationGraphTrace_WithoutAnUpdateThereAreOnlyGraphs) {
    TraceCallScene scene;
    REQUIRE(scene.started);
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);
    CHECK(trace.graphs.Size() == 2 && OnlyGraphs(trace) && !trace.updateFailed);
    CHECK(trace.FindNode(0, 0) == nullptr && trace.FindNode(1, 0) == nullptr);

    REQUIRE(scene.Update(0.125));
    Collect(scene, trace);
    CHECK(!OnlyGraphs(trace));

    scene.graph->Reset();
    Collect(scene, trace);
    CHECK(trace.graphs.Size() == 2 && OnlyGraphs(trace));
}

inline constexpr uint64 MaxTraceAttempts = 4096;

// 실패한 갱신에서 일부만 바뀐 상태를 보이지 않는다. 이벤트를 모을 때 할당한다.
TEST(AnimationGraphTrace_AfterAFailedUpdateThereAreOnlyGraphs) {
    TraceCallScene scene;
    REQUIRE(scene.started);
    NFailAllocator failing(scene.Memory());
    AnimationGraphTrace trace(scene.Memory());
    RandomStream random(1);
    AnimationGraphEventStep events{random};
    AnimationGraphStep step;
    step.deltaSeconds = 0.125;
    step.events = &events;
    uint64 failures = 0;
    bool updated = false;
    for (uint64 attempt = 1; attempt < MaxTraceAttempts && !updated; ++attempt) {
        failing.DisableFailure();
        AnimationGraphInstance instance(failing);
        REQUIRE(instance.Initialize(scene.binding));
        failing.FailOnAttempt(attempt);
        updated = instance.Update(step).IsOk();
        failing.DisableFailure();
        CHECK(instance.CollectTrace(trace) && trace.graphs.Size() == 2);
        CHECK(OnlyGraphs(trace) == !updated && trace.updateFailed == !updated);
        if (!updated) {
            ++failures;
            REQUIRE(instance.Update(step) && instance.CollectTrace(trace));
            CHECK(trace.nodes.Size() == 7 && trace.playbacks.Size() == 2 && !trace.updateFailed);
        }
    }

    CHECK(updated && failures > 0);
}

// --- 재생 ---

TEST(AnimationGraphTrace_ClipPlaybacks) {
    TraceCallScene scene;
    REQUIRE(scene.started && scene.Update(0.125) && scene.Update(0.25));
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);
    // 불린 그래프가 먼저 진행한다.
    REQUIRE(trace.playbacks.Size() == 2);
    const AnimationTracedPlayback& inner = trace.playbacks[0];
    const AnimationTracedPlayback& outer = trace.playbacks[1];
    CHECK(trace.nodes[inner.node].graph == 1 && trace.nodes[inner.node].node == 2);
    CHECK(trace.nodes[outer.node].graph == 0 && trace.nodes[outer.node].node == 2);
    CHECK(inner.kind == AnimationReferenceKind::Clip && inner.asset == 0);
    CHECK(outer.kind == AnimationReferenceKind::Clip && outer.asset == 1);
    CHECK(Near(inner.weight, 0.75f, PlayTolerance) && Near(outer.weight, 0.25f, PlayTolerance));
    for (const AnimationTracedPlayback& playback : trace.playbacks) {
        CHECK(playback.position == 0.375 && playback.length == 1.0);
        CHECK(playback.syncGroup.IsNone() && !playback.leadsSync && !playback.usesMarkers);
    }
}

TEST(AnimationGraphTrace_BlendPlaybacks) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 8.0f) && scene.clips.AddSample(0) &&
            scene.clips.AddSample(0));
    const AnimationValueRef zero = scene.t.Constant(0.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(AnimationBlendNodeKey, {}, {zero, zero, scene.t.Constant(1.0f), zero});
    scene.Properties<AnimationBlendNodeProperties>([](NodePropertyWriter& writer) noexcept {
        return writer.WriteGuid("blend", BlendGuid).IsOk();
    });
    REQUIRE(scene.Start() && scene.Update(0.25));
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);
    REQUIRE(trace.playbacks.Size() == 1);
    const AnimationTracedPlayback& playback = trace.playbacks[0];
    CHECK(playback.kind == AnimationReferenceKind::Blend && playback.asset == 0);
    CHECK(trace.nodes[playback.node].node == 1 && playback.weight == 1.0f);
    // 1초 클립의 비율이다.
    CHECK(Near(playback.position, 0.25, 1.0e-6) && playback.length == 1.0);
    CHECK(!playback.followsComposition);
}

// 그리는 쪽이 노드가 준 입력과 가중을 정한 입력을 함께 본다.
TEST(AnimationGraphTrace_BlendInputs) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 8.0f) && scene.clips.AddSample(0) &&
            scene.clips.AddSample(0));
    const AnimationValueRef zero = scene.t.Constant(0.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.t.Pose(AnimationBlendNodeKey, {},
                       {scene.t.Constant(0.5f), zero, scene.t.Constant(1.0f), zero});
    scene.Properties<AnimationBlendNodeProperties>([](NodePropertyWriter& writer) noexcept {
        return writer.WriteGuid("blend", BlendGuid).IsOk();
    });
    REQUIRE(scene.Start() && scene.Update(0.25));
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);
    REQUIRE(trace.playbacks.Size() == 1);
    CHECK(trace.playbacks[0].blendInput == Vec2d(0.5, 0.0));
    // 첫 갱신은 입력에서 시작한다.
    CHECK(Near(trace.playbacks[0].blendSmoothed.x, 0.5, 1.0e-6));
}

// 무작위 재생이 섞는 동안에는 노드 하나에 재생이 둘이다.
TEST(AnimationGraphTrace_RandomPlaybacks) {
    RandomPlayScene scene;
    REQUIRE(scene.ready && scene.AddHolds(2));
    RandomEntry first;
    first.blendSeconds = 0.5f;
    RandomEntry second = first;
    second.clip = 1;
    REQUIRE(scene.BuildPair(first, second));
    AnimationGraphTrace trace(scene.Memory());
    bool hasBlended = false;
    constexpr uint32 Steps = 16;
    for (uint32 step = 0; step < Steps; ++step) {
        REQUIRE(scene.Update(0.125));
        Collect(scene, trace);
        float total = 0.0f;
        for (const AnimationTracedPlayback& playback : trace.playbacks) {
            CHECK(trace.nodes[playback.node].node == 1);
            total += playback.weight;
        }

        CHECK(Near(total, 1.0f, PlayTolerance));
        if (trace.playbacks.Size() == 2) {
            hasBlended = true;
            CHECK(trace.playbacks[0].asset != trace.playbacks[1].asset);
        }
    }

    CHECK(hasBlended);
}

// 모아도 다음 갱신의 결과가 달라지지 않는다.
TEST(AnimationGraphTrace_DoesNotChangeTheInstance) {
    TraceCallScene watched;
    TraceCallScene alone;
    REQUIRE(watched.started && alone.started);
    AnimationGraphTrace trace(watched.Memory());
    constexpr uint32 Steps = 12;
    for (uint32 step = 0; step < Steps; ++step) {
        CHECK(watched.UpdateEvents(0.125) == alone.UpdateEvents(0.125));
        Collect(watched, trace);
        Collect(watched, trace);
    }

    AnimationGraphTrace other(alone.Memory());
    Collect(alone, other);
    REQUIRE(trace.nodes.Size() == other.nodes.Size() &&
            trace.playbacks.Size() == other.playbacks.Size());
    for (usize index = 0; index < trace.nodes.Size(); ++index) {
        CHECK(trace.nodes[index].weight == other.nodes[index].weight);
    }

    for (usize index = 0; index < trace.playbacks.Size(); ++index) {
        CHECK(trace.playbacks[index].position == other.playbacks[index].position);
        CHECK(trace.playbacks[index].weight == other.playbacks[index].weight);
    }
}

// 0번(1초)이 이끌고 1번(2초)이 따른다. 2번은 혼자 간다.
TEST(AnimationGraphTrace_SyncGroups) {
    SyncScene scene;
    scene.Join(0, scene.Short(), 0.75f);
    scene.Join(1, scene.Long(), 0.25f);
    scene.Join(2, scene.Unmarked(4), 0.5f).sync = AnimationSyncSettings();
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);
    REQUIRE(trace.playbacks.Size() == 3);
    const Name feet = scene.N("Feet");
    for (const AnimationTracedPlayback& playback : trace.playbacks) {
        const uint32 clip = playback.asset;
        REQUIRE(clip < 3);
        CHECK(playback.syncGroup == (clip == 2 ? Name() : feet));
        CHECK(playback.leadsSync == (clip == 0) && playback.usesMarkers == (clip != 2));
        // 노드의 가중에 재생의 가중을 곱한다.
        CHECK(playback.weight == scene.board.plays[clip].weight);
        CHECK(Near(playback.position, scene.Travel(clip).endSeconds, SyncTolerance));
    }

    // 이끄는 재생이 바뀌면 표시도 바뀐다.
    scene.SetWeight(0, 0.25f);
    scene.SetWeight(1, 0.75f);
    scene.Step(0.125);
    Collect(scene, trace);
    REQUIRE(trace.playbacks.Size() == 3);
    for (const AnimationTracedPlayback& playback : trace.playbacks) {
        CHECK(playback.leadsSync == (playback.asset == 1));
    }

    // 그룹에서 나온 재생은 앞의 그룹을 보이지 않는다.
    scene.board.plays[1].sync = AnimationSyncSettings();
    scene.Step(0.125);
    Collect(scene, trace);
    REQUIRE(trace.playbacks.Size() == 3);
    for (const AnimationTracedPlayback& playback : trace.playbacks) {
        CHECK(playback.asset == 0 || playback.syncGroup.IsNone());
        CHECK(playback.asset == 0 || !playback.leadsSync);
    }
}

TEST(AnimationGraphTrace_LengthRatioDoesNotUseMarkers) {
    SyncScene scene;
    scene.Join(0, scene.Unmarked(1), 0.75f);
    scene.Join(1, scene.Unmarked(2), 0.25f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);
    REQUIRE(trace.playbacks.Size() == 2);
    for (const AnimationTracedPlayback& playback : trace.playbacks) {
        CHECK(playback.syncGroup == scene.N("Feet") && !playback.usesMarkers);
        CHECK(playback.leadsSync == (playback.asset == 0));
    }
}

// --- 상태 기계 ---

TEST(AnimationGraphTrace_MachinesInCalledGraphs) {
    CallScene scene;
    const AnimationValueRef go = scene.Switch("Go");
    const uint32 one = scene.Hold("One", 1.0f);
    const uint32 two = scene.Hold("Two", 2.0f);
    (void)scene.Hold("Three", 3.0f);
    (void)scene.machine.Go(one, two, go);
    scene.AddStates();
    const uint32 locomotion = scene.TakeGraph();
    const AnimationValueRef outerGo = scene.Switch("Go");
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(locomotion, "Upper", {}, {{"Go", AnimationValueType::Bool, outerGo}});
    REQUIRE(scene.Start() && scene.Advance(0.125));
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);
    REQUIRE(trace.machines.Size() == 1 && trace.states.Size() == 1);
    const Name path = scene.N("Upper/Main");
    CHECK(trace.machines[0].path == path && trace.machines[0].state == scene.N("One"));
    CHECK(trace.nodes[trace.machines[0].node].graph == 1);
    CHECK(trace.nodes[trace.machines[0].node].node == 1);
    CHECK(trace.states[0].machine == 0 && trace.states[0].name == scene.N("One"));
    CHECK(trace.states[0].weight == 1.0f);

    scene.On(outerGo);
    REQUIRE(scene.Advance(0.25) && scene.Advance(0.25));
    Collect(scene, trace);
    // 가중이 없는 Three는 나오지 않는다.
    REQUIRE(trace.machines.Size() == 1 && trace.states.Size() == 2);
    CHECK(trace.machines[0].state == scene.N("Two"));
    CHECK(trace.machines[0].seconds == scene.Seconds("Upper/Main"));
    CHECK(trace.states[0].name == scene.N("One") && trace.states[1].name == scene.N("Two"));
    CHECK(trace.states[0].weight == scene.Weight("One", "Upper/Main"));
    CHECK(trace.states[1].weight == scene.Weight("Two", "Upper/Main"));
    CHECK(trace.states[0].weight > 0.0f && trace.states[1].weight > 0.0f);
}

TEST(AnimationGraphTrace_WaitingInAJunctionHasNoState) {
    MachineScene scene;
    const uint32 entry = scene.machine.Junction("Entry", ConstantBool(scene.t, false));
    const uint32 one = scene.Hold("One", 1.0f);
    (void)scene.machine.Go(entry, one, ConstantBool(scene.t, false));
    REQUIRE(scene.StartMachine(entry) && scene.Advance(0.125));
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);
    REQUIRE(trace.machines.Size() == 1);
    CHECK(trace.machines[0].state.IsNone() && trace.states.IsEmpty());
}

// --- 레이어 ---

TEST(AnimationGraphTrace_LayersChangeWithTheUpdate) {
    LayerScene scene;
    const uint32 idle = scene.TakeHold(1.0f);
    const uint32 rifle = scene.TakeHold(5.0f);
    REQUIRE(scene.StartLayer(idle) && scene.Update(0.125));
    REQUIRE(scene.SetLayer(Upper, rifle));
    AnimationGraphTrace trace(scene.Memory());
    Collect(scene, trace);
    REQUIRE(trace.graphs.Size() == 2 && trace.playbacks.Size() == 1);
    CHECK(&trace.graphs[1].binding->Data() == scene.calledData[idle].Get());
    // 끼우기를 기다리는 것도 안다.
    CHECK(trace.graphs[0].next == nullptr);
    REQUIRE(trace.graphs[1].next != nullptr);
    CHECK(&trace.graphs[1].next->Data() == scene.calledData[rifle].Get());

    REQUIRE(scene.Update(0.125));
    Collect(scene, trace);
    REQUIRE(trace.graphs.Size() == 2 && trace.playbacks.Size() == 1);
    CHECK(&trace.graphs[1].binding->Data() == scene.calledData[rifle].Get());
    CHECK(trace.graphs[1].path == scene.N(Upper) && trace.playbacks[0].position == 0.125);
    CHECK(trace.graphs[1].next == nullptr);

    // 되돌린 뒤에는 레이어가 바로 바뀐다. 물러난 그래프의 재생을 보지 않는다.
    scene.graph->Reset();
    REQUIRE(scene.SetLayer(Upper, idle));
    Collect(scene, trace);
    REQUIRE(trace.graphs.Size() == 2 && OnlyGraphs(trace));
    CHECK(&trace.graphs[1].binding->Data() == scene.calledData[idle].Get());
}

// --- 메모리 ---

TEST(AnimationGraphTrace_FailsAtEveryAllocation) {
    TraceCallScene scene;
    REQUIRE(scene.started && scene.Update(0.125));
    NFailAllocator failing(scene.Memory());
    uint64 failures = 0;
    bool collected = false;
    for (uint64 attempt = 1; attempt < MaxTraceAttempts && !collected; ++attempt) {
        AnimationGraphTrace trace(failing);
        failing.FailOnAttempt(attempt);
        const auto made = scene.graph->CollectTrace(trace);
        failing.DisableFailure();
        collected = made.IsOk();
        failures += collected ? 0 : 1;
        CHECK(collected || (made.Error() == ErrorCode::OutOfMemory && IsEmptyTrace(trace)));
        CHECK(!collected || trace.nodes.Size() == 7);
    }

    CHECK(collected && failures > 0);
}

TEST(AnimationGraphTrace_ReusesItsMemory) {
    TraceCallScene scene;
    REQUIRE(scene.started && scene.Update(0.125));
    NFailAllocator counting(scene.Memory());
    AnimationGraphTrace trace(counting);
    REQUIRE(scene.graph->CollectTrace(trace) && scene.Update(0.125));
    counting.FailFromAttempt(1);
    const bool collected = scene.graph->CollectTrace(trace).IsOk();
    CHECK(collected && counting.Attempts() == 0 && trace.nodes.Size() == 7);
    counting.DisableFailure();
}

} // namespace animation_graph_trace_tests
