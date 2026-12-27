#include "AnimationGraphLayerTestScene.h"
#include "AnimationGraphRandomPlayTestScene.h"
#include "AnimationGraphSyncTestScene.h"

#include <AnimationGraph/Trace/AnimationGraphTrace.h>
#include <Base/Compiler.h>
#include <Platform/PlatformMath.h>

#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

// 편집기가 도는 그래프의 상태와 재생 위치를 바꾸는 시험이다(Docs/Design/AnimationGraph 21.7.4절).
namespace animation_graph_debug_tests {

using namespace animation_graph_play_test;

bool FailsWith(const Result<void>& result, ErrorCode error) noexcept {
    return !result && result.Error() == error;
}

// --- 상태 ---

// A → B → C이고 상태와 전이마다 알림이 모두 있다.
struct DebugMachineScene : MachineScene {
    DebugMachineScene() noexcept {
        toB = Switch("ToB");
        toC = Switch("ToC");
        const uint32 a = Hold("A", 0.0f, {false, "AIn", "AOut", "AFull", "AGone"});
        const uint32 b = Hold("B", 8.0f, {false, "BIn", "BOut", "BFull", "BGone"});
        const uint32 c = Hold("C", 16.0f, {false, "CIn", "COut", "CFull", "CGone"});
        const uint32 junction = machine.Junction("Junction", ConstantBool(t, false));
        TransitionOptions options;
        options.started = "Start";
        options.ended = "End";
        options.interrupted = "Stop";
        (void)machine.Go(a, b, toB, options);
        (void)machine.Go(b, c, toC, options);
        (void)machine.Go(a, junction, toC, options);
        (void)machine.Go(junction, c, always, options);
    }

    Result<void> Force(StringView state, StringView name = MainMachine) noexcept {
        return graph->DebugSetState(N(name), N(state));
    }

    AnimationValueRef toB;
    AnimationValueRef toC;
};

TEST(AnimationGraphDebugState_EntersWithoutBlending) {
    DebugMachineScene scene;
    REQUIRE(scene.StartMachine());
    CHECK(scene.StepEvents(0.25, {"AIn"}));
    REQUIRE(scene.Force("C"));
    // 다음 갱신까지는 그대로다.
    CHECK(scene.IsIn("A"));
    CHECK(scene.StepEvents(0.25, {"AOut", "CIn", "AGone", "CFull"}));
    CHECK(scene.IsIn("C") && scene.Weight("C") == 1.0f && scene.Weight("A") == 0.0f);
    CHECK(scene.Seconds() == 0.25 && scene.ChangeCount() == 1 && scene.Changed(0, "A", "C"));
    CHECK(scene.Step(0.25) == 16.0f);
    AnimationGraphTrace trace(scene.Memory());
    REQUIRE(scene.graph->CollectTrace(trace) && trace.machines.Size() == 1);
    CHECK(trace.transitions.IsEmpty() && trace.machines[0].stepCount == 0);
}

// 섞고 있던 전이는 끊기고, 보이던 상태가 모두 사라진다.
TEST(AnimationGraphDebugState_DropsActiveTransitions) {
    DebugMachineScene scene;
    REQUIRE(scene.StartMachine());
    CHECK(scene.StepEvents(0.25, {"AIn"}));
    scene.On(scene.toB);
    CHECK(scene.StepEvents(0.25, {"AOut", "BIn", "Start"}));
    REQUIRE(scene.Force("C"));
    CHECK(scene.StepEvents(0.25, {"Stop", "BOut", "CIn", "AGone", "BGone", "CFull"}));
    CHECK(scene.Step(0.0) == 16.0f);
}

// 그 갱신에는 조건을 보지 않고, 다음 갱신부터 본다.
TEST(AnimationGraphDebugState_ConditionsWaitOneUpdate) {
    DebugMachineScene scene;
    REQUIRE(scene.StartMachine() && scene.Advance(0.25));
    scene.On(scene.toC);
    REQUIRE(scene.Force("B") && scene.Advance(0.25));
    CHECK(scene.IsIn("B") && scene.Weight("B") == 1.0f);
    REQUIRE(scene.Advance(0.25));
    CHECK(scene.IsIn("C"));
}

// 지금 상태도 다시 들어간다. 머문 시간만 처음부터 센다. 보이던 상태의 재생은 이어진다.
TEST(AnimationGraphDebugState_ReentersTheCurrentState) {
    MachineScene scene;
    (void)scene.Slider("A", {false, "AIn", "AOut", "AFull", "AGone"});
    REQUIRE(scene.StartMachine());
    CHECK(scene.StepEvents(0.25, {"AIn"}));
    REQUIRE(scene.graph->DebugSetState(scene.N(MainMachine), scene.N("A")));
    CHECK(scene.StepEvents(0.25, {"AOut", "AIn", "AFull"}));
    CHECK(scene.Seconds() == 0.25 && scene.Step(0.0) == 4.0f);
}

TEST(AnimationGraphDebugState_LeavesAJunction) {
    MachineScene scene;
    const uint32 entry = scene.machine.Junction("Entry", scene.always);
    const uint32 one = scene.Hold("One", 1.0f, {false, "OneIn", {}, {}, {}});
    (void)scene.machine.Go(entry, one, ConstantBool(scene.t, false));
    REQUIRE(scene.StartMachine(entry) && scene.Advance(0.25));
    REQUIRE(scene.graph->DebugSetState(scene.N(MainMachine), scene.N("One")));
    CHECK(scene.StepEvents(0.25, {"OneIn"}) && scene.IsIn("One"));
    CHECK(scene.Changed(0, "", "One"));
}

TEST(AnimationGraphDebugState_KeepsTheLastRequest) {
    DebugMachineScene scene;
    REQUIRE(scene.StartMachine() && scene.Advance(0.25));
    REQUIRE(scene.Force("B") && scene.Force("C") && scene.Advance(0.25));
    CHECK(scene.IsIn("C") && scene.ChangeCount() == 1);

    // 되돌리면 버린다.
    REQUIRE(scene.Force("B"));
    scene.graph->Reset();
    REQUIRE(scene.Advance(0.25));
    CHECK(scene.IsIn("A"));
}

TEST(AnimationGraphDebugState_Errors) {
    DebugMachineScene scene;
    REQUIRE(scene.StartMachine());
    // 갱신한 적이 없다.
    CHECK(FailsWith(scene.Force("B"), ErrorCode::NotReady));
    REQUIRE(scene.Advance(0.25));
    CHECK(FailsWith(scene.Force("Nowhere"), ErrorCode::NotFound));
    CHECK(FailsWith(scene.Force("Junction"), ErrorCode::NotFound));
    CHECK(FailsWith(scene.graph->DebugSetState(scene.N(MainMachine), Name()), ErrorCode::NotFound));
    CHECK(FailsWith(scene.Force("B", "Other"), ErrorCode::NotFound));
    REQUIRE(scene.Advance(0.25));
    CHECK(scene.IsIn("A"));
}

// 돌지 않는 상태 기계는 바꿀 수 없고, 부탁한 뒤에 멈추면 버린다.
TEST(AnimationGraphDebugState_OnlyWhileItRuns) {
    MachineScene scene;
    const AnimationValueRef weight = scene.Float("Weight", 1.0f);
    (void)scene.Hold("A", 0.0f);
    (void)scene.Hold("B", 8.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    (void)scene.t.Pose(AnimationReferencePoseNodeKey, {});
    MachineOptions options;
    options.resetOnRelevant = false;
    (void)scene.AddMachine(0, options);
    REQUIRE(scene.Start() && scene.Advance(0.25));
    const Name main = scene.N(MainMachine);
    REQUIRE(scene.graph->DebugSetState(main, scene.N("B")));
    scene.Set(weight, 0.0f);
    REQUIRE(scene.Advance(0.25));
    CHECK(FailsWith(scene.graph->DebugSetState(main, scene.N("B")), ErrorCode::NotReady));
    scene.Set(weight, 1.0f);
    REQUIRE(scene.Advance(0.25));
    CHECK(scene.IsIn("A"));
}

TEST(AnimationGraphDebugState_InsideACalledGraph) {
    CallScene scene;
    (void)scene.Hold("One", 1.0f);
    (void)scene.Hold("Two", 2.0f);
    scene.AddStates();
    const uint32 inner = scene.TakeGraph();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(inner, "Upper");
    REQUIRE(scene.Start() && scene.Advance(0.25));
    CHECK(FailsWith(scene.graph->DebugSetState(scene.N(MainMachine), scene.N("Two")),
                    ErrorCode::NotFound));
    REQUIRE(scene.graph->DebugSetState(scene.N("Upper/Main"), scene.N("Two")));
    CHECK(scene.Step(0.25) == 2.0f && scene.IsIn("Two", "Upper/Main"));
}

// --- 재생 위치 ---

// 손으로 만든 자료의 프로그램 해시다.
constexpr ContentHash NoProgramHash{};

// 출력 <- 클립이다. 클립은 1초 동안 0에서 8로 가고 0.5초에 이벤트가 있다.
struct PositionScene : PlayScene {
    explicit PositionScene(bool loop = true) noexcept {
        CHECK(ready && AddSlide(0.0f, 8.0f) && clips.AddEvent(0, 0.5f));
        (void)t.Pose(AnimationOutputNodeKey, {1});
        PlayOptions options;
        options.loop = loop;
        (void)PlayClip(0, options);
        started = Start();
        CHECK(started);
    }

    Result<void> Move(double seconds, uint32 node = 1) noexcept {
        return graph->DebugSetPlaybackPosition(Name(), NoProgramHash, node, seconds);
    }

    bool started = false;
};

// 옮긴 자리에서 그 갱신의 시간만큼 간다. 건너뛴 이벤트는 나오지 않는다.
TEST(AnimationGraphDebugPosition_MovesAndGoesOn) {
    PositionScene scene;
    CHECK(scene.UpdateEvents(0.25) == 0);
    REQUIRE(scene.Move(0.75));
    CHECK(scene.UpdateEvents(0.125) == 0 && scene.Evaluate() && scene.X() == 7.0f);
    // 되돌아가면 앞의 이벤트를 다시 지난다.
    REQUIRE(scene.Move(0.25));
    CHECK(scene.UpdateEvents(0.0) == 0 && scene.Evaluate() && scene.X() == 2.0f);
    CHECK(scene.UpdateEvents(0.375) == 1);
    // 두 번 부르면 뒤의 것만 남는다.
    REQUIRE(scene.Move(0.125) && scene.Move(0.625));
    CHECK(scene.Slide(0.0) == 5.0f && scene.Slide(0.125) == 6.0f);
}

TEST(AnimationGraphDebugPosition_ClampsToTheClip) {
    PositionScene scene(false);
    REQUIRE(scene.Update(0.25) && scene.Move(100.0));
    CHECK(scene.Slide(0.0) == 8.0f);
    REQUIRE(scene.Move(-1.0));
    CHECK(scene.Slide(0.0) == 0.0f && scene.Slide(0.125) == 1.0f);
}

TEST(AnimationGraphDebugPosition_Errors) {
    PositionScene scene;
    CHECK(FailsWith(scene.Move(0.5), ErrorCode::NotReady));
    REQUIRE(scene.Update(0.25));
    const double broken[] = {platform::PlatformMath::Infinity<double>(),
                             -platform::PlatformMath::Infinity<double>(),
                             platform::PlatformMath::QuietNaN<double>()};
    for (const double seconds : broken) {
        CHECK(FailsWith(scene.Move(seconds), ErrorCode::InvalidArgument));
    }

    // 출력 노드와 없는 노드다.
    CHECK(FailsWith(scene.Move(0.5, 0), ErrorCode::NotFound));
    CHECK(FailsWith(scene.Move(0.5, 2), ErrorCode::NotFound));
    CHECK(FailsWith(scene.graph->DebugSetPlaybackPosition(scene.N("Upper"), NoProgramHash, 1, 0.5),
                    ErrorCode::NotFound));
    ContentHash other;
    other.bytes[0] = 1;
    CHECK(FailsWith(scene.graph->DebugSetPlaybackPosition(Name(), other, 1, 0.5),
                    ErrorCode::NotReady));
    CHECK(scene.Slide(0.25) == 4.0f);
}

// 되돌리거나 그 갱신에 돌지 않으면 버린다.
TEST(AnimationGraphDebugPosition_OnlyTheNextUpdate) {
    PositionScene reset;
    REQUIRE(reset.Update(0.25) && reset.Move(0.75));
    reset.graph->Reset();
    CHECK(reset.Slide(0.125) == 1.0f);

    PlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 8.0f) && scene.AddHold(0.0f));
    const AnimationValueRef weight = scene.Float("Weight", 0.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, weight);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start() && scene.Update(0.25));
    const auto move = [&]() noexcept {
        return scene.graph->DebugSetPlaybackPosition(Name(), NoProgramHash, 2, 0.75);
    };
    REQUIRE(move());
    scene.Set(weight, 1.0f);
    REQUIRE(scene.Update(0.125));
    CHECK(FailsWith(move(), ErrorCode::NotReady));
    scene.Set(weight, 0.0f);
    CHECK(scene.Slide(0.125) == 3.0f);
}

// 레이어를 바꾸면 앞의 레이어에 부탁한 것은 새 레이어에 오지 않는다.
TEST(AnimationGraphDebugPosition_LayersDropIt) {
    LayerScene scene;
    REQUIRE(scene.AddSlide(0.0f, 8.0f));
    const auto take = [&]() noexcept {
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        (void)scene.PlayClip(0);
        return scene.TakeGraph();
    };
    const uint32 idle = take();
    const uint32 rifle = take();
    REQUIRE(scene.StartLayer(idle) && scene.Update(0.25));
    const Name upper = scene.N(Upper);
    REQUIRE(scene.graph->DebugSetPlaybackPosition(upper, NoProgramHash, 1, 0.75));
    CHECK(scene.Slide(0.0) == 6.0f);

    REQUIRE(scene.graph->DebugSetPlaybackPosition(upper, NoProgramHash, 1, 0.25));
    REQUIRE(scene.SetLayer(Upper, rifle));
    CHECK(scene.Slide(0.125) == 1.0f);
}

// 옮긴 재생이 가중이 작아도 그 갱신을 이끈다. 나머지가 같은 지점으로 온다.
TEST(AnimationGraphDebugPosition_LeadsItsSyncGroup) {
    PlayScene two;
    REQUIRE(two.ready && two.AddSlide(0.0f, 8.0f) && two.AddSlide(0.0f, 8.0f));
    PlayOptions options;
    options.syncMethod = AnimationSyncMethod::Group;
    options.syncGroup = "Feet";
    const AnimationValueRef weight = two.Float("Weight", 0.25f);
    (void)two.t.Pose(AnimationOutputNodeKey, {1});
    (void)two.Blend(2, 3, weight);
    (void)two.PlayClip(0, options);
    (void)two.PlayClip(1, options);
    REQUIRE(two.Start() && two.Update(0.125));
    REQUIRE(two.graph->DebugSetPlaybackPosition(Name(), NoProgramHash, 3, 0.5));
    REQUIRE(two.Update(0.125));
    AnimationGraphTrace trace(two.Memory());
    REQUIRE(two.graph->CollectTrace(trace) && trace.playbacks.Size() == 2);
    for (const AnimationTracedPlayback& playback : trace.playbacks) {
        CHECK(Near(playback.position, 0.625, SyncTolerance));
        CHECK(playback.leadsSync == (trace.nodes[playback.node].node == 3));
    }

    // 다음 갱신에는 보통 때와 같이 가중이 큰 것이 이끈다.
    REQUIRE(two.Update(0.125) && two.graph->CollectTrace(trace));
    REQUIRE(trace.playbacks.Size() == 2);
    for (const AnimationTracedPlayback& playback : trace.playbacks) {
        CHECK(Near(playback.position, 0.75, SyncTolerance));
        CHECK(playback.leadsSync == (trace.nodes[playback.node].node == 2));
    }
}

// 노드 하나에 재생이 여럿이면 몫이 큰 것을 옮긴다.
TEST(AnimationGraphDebugPosition_MovesTheLargestShare) {
    SyncScene scene;
    const uint32 clip = scene.Short();
    for (uint32 slot = 0; slot < 3; ++slot) {
        SyncPlay& play = scene.board.plays[slot];
        play.isActive = true;
        play.clip = clip;
        play.weight = slot == 1 ? 0.5f : 0.25f;
    }

    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    REQUIRE(scene.graph->DebugSetPlaybackPosition(Name(), NoProgramHash, 1, 0.5));
    scene.Step(0.125);
    CHECK(scene.Went(0, 0.125, 0.25) && scene.Went(1, 0.5, 0.625) && scene.Went(2, 0.125, 0.25));
}

// 옮기는 갱신에 그룹에 들어가도 그룹이 기억한 지점이 아니라 옮긴 자리에서 시작한다.
TEST(AnimationGraphDebugPosition_IgnoresTheGroupsMemory) {
    SyncScene scene;
    const uint32 clip = scene.Short();
    scene.Join(0, clip, 0.25f);
    SyncPlay& alone = scene.board.plays[1];
    alone.isActive = true;
    alone.clip = clip;
    alone.weight = 0.75f;
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    REQUIRE(scene.graph->DebugSetPlaybackPosition(Name(), NoProgramHash, 1, 0.5));
    scene.Stop(0);
    scene.Join(1, clip, 0.75f);
    scene.Step(0.125);
    CHECK(scene.Went(1, 0.5, 0.625));
}

// 블렌드 재생은 클립 하나의 시간이 없다.
TEST(AnimationGraphDebugPosition_BlendsHaveNoClipPosition) {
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
    CHECK(FailsWith(scene.graph->DebugSetPlaybackPosition(Name(), NoProgramHash, 1, 0.5),
                    ErrorCode::NotFound));
}

// 끝나기 직전에 옮기면 다음 클립으로 넘어가지 않고 옮긴 자리에서 이어 간다.
TEST(AnimationGraphDebugPosition_KeepsTheRandomClip) {
    constexpr float Second = 64.0f;
    RandomEntry first;
    RandomEntry second;
    second.clip = 1;
    RandomPlayScene scene;
    REQUIRE(scene.ready && scene.AddSlide(0.0f, 8.0f) && scene.AddSlide(Second, Second + 8.0f) &&
            scene.BuildPair(first, second));
    const float before = scene.Slide(0.9375);
    const float start = before > Second * 0.5f ? Second : 0.0f;
    CHECK(Near(before, start + 7.5f, PlayTolerance));
    REQUIRE(scene.graph->DebugSetPlaybackPosition(Name(), NoProgramHash, 1, 0.25));
    CHECK(Near(scene.Slide(0.125), start + 3.0f, PlayTolerance));
    // 그 뒤에는 보통 때처럼 끝에서 바뀐다.
    CHECK(Near(scene.Slide(0.5), start + 7.0f, PlayTolerance));
    CHECK(Near(scene.Slide(0.25), Second - start + 2.0f, PlayTolerance));
}

} // namespace animation_graph_debug_tests

#endif
