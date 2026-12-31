#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Runtime/AnimationGraph/Tests/AnimationGraphCallTestScene.h"
#include "../../../Runtime/AnimationGraph/Tests/AnimationGraphRandomPlayTestScene.h"
#include "../../../Runtime/AnimationGraph/Tests/AnimationGraphSyncTestScene.h"
#include "../Private/Graph/Live/AnimationGraphLiveFrame.h"
#include "../Private/Graph/Live/AnimationGraphLiveNames.h"

#include <AnimationGraph/Trace/AnimationGraphTrace.h>

#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>

// 도는 그래프의 상태를 옮겨 적는 시험이다(Docs/Design/AnimationGraph 26.2절). 시간은 모두 이진
// 소수다.
namespace animation_graph_live_frame_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace animation_graph_play_test;

namespace {

// 장면의 상태를 모아 옮겨 적는다.
struct Reader {
    explicit Reader(Allocator& allocator) noexcept
        : trace(allocator), names(allocator), frame(allocator) {
    }

    bool Read(PlayScene& scene, uint32 graph = 0) noexcept {
        return scene.graph->CollectTrace(trace).IsOk() && frame.Read(trace, graph, names).IsOk();
    }

    // transition이 level과 progress로 한 번 있는지다. progress가 음수면 없어야 한다.
    bool HasTransition(uint32 transition, float level, float progress) const noexcept {
        uint32 found = 0;
        for (const AnimationGraphLiveFrame::Transition& each : frame.transitions) {
            if (each.transition == transition) {
                ++found;
                if (each.level != level || each.progress.HasValue() != (progress >= 0.0f) ||
                    (each.progress && !Near(*each.progress, progress, PlayTolerance))) {
                    return false;
                }
            }
        }

        return found == 1;
    }

    AnimationGraphTrace trace;
    AnimationGraphLiveNames names;
    AnimationGraphLiveFrame frame;
};

// A와 B 사이를 오가고 1초 동안 고르게 섞는다. 전이 0이 B로, 1이 A로 간다.
struct BackAndForth : MachineScene {
    explicit BackAndForth(const TransitionOptions& options = {}) noexcept : reader(Memory()) {
        toB = Switch("ToB");
        toA = Switch("ToA");
        const uint32 a = Hold("A", 0.0f);
        const uint32 b = Hold("B", 8.0f);
        (void)machine.Go(a, b, toB, options);
        (void)machine.Go(b, a, toA, options);
    }

    bool Step(double seconds) noexcept {
        return Advance(seconds) && reader.Read(*this);
    }

    AnimationValueRef toB;
    AnimationValueRef toA;
    Reader reader;
};

} // namespace

TEST(EditorAnimation_GraphLiveReadsNodes) {
    CallScene scene;
    REQUIRE(scene.AddHold(1.0f) && scene.AddHold(5.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(0.25f));
    (void)scene.PlayClip(0);
    (void)scene.InputPose("Base");
    const uint32 mix = scene.TakeGraph();
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.CallGraph(mix, "Mix", {{"Base", 2}});
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start());
    Reader reader(scene.Memory());
    // 첫 갱신 전에는 보일 것이 없다. 모두 돌지 않은 것이 아니다.
    REQUIRE(reader.Read(scene));
    CHECK(!reader.frame.isValid && reader.frame.poses.IsEmpty());

    REQUIRE(scene.Update(0.125) && reader.Read(scene));
    CHECK(reader.frame.isValid && reader.frame.poses.Size() == 3 &&
          reader.frame.playbacks.Size() == 1);
    CHECK(reader.frame.path == reader.trace.graphs[0].path &&
          reader.frame.playbacks[0].frameRate > 0.0);
    CHECK(reader.frame.poses[0].weight == 1.0f && reader.frame.poses[2].hasRun &&
          Near(reader.frame.poses[2].weight, 0.25f, PlayTolerance));

    // 불린 그래프의 재생은 그 그래프의 것에만 있다.
    const Name outer = reader.frame.path;
    REQUIRE(reader.Read(scene, 1));
    CHECK(!(reader.frame.path == outer));
    REQUIRE(reader.frame.poses.Size() == 4 && reader.frame.playbacks.Size() == 1);
    const AnimationGraphLiveFrame::Pose& blend = reader.frame.poses[1];
    CHECK(blend.inputCount == 2 && blend.topInput == 0 &&
          Near(blend.topInputWeight, 0.75f, PlayTolerance));
    CHECK(reader.frame.poses[2].playback == 0 &&
          reader.frame.poses[1].playback == NoAnimationGraphLiveIndex &&
          reader.frame.playbacks[0].syncGroup == NoAnimationGraphLiveIndex);

    // 같은 상태를 다시 적으면 같다.
    AnimationGraphLiveFrame again(scene.Memory());
    REQUIRE(again.Read(reader.trace, 1, reader.names));
    CHECK(again == reader.frame);

    // 갱신이 실패했으면 비운다. 그런 그래프가 없을 때도 같다.
    REQUIRE(reader.frame.Read(reader.trace, 2, reader.names));
    CHECK(!reader.frame.isValid);
    reader.trace.updateFailed = true;
    REQUIRE(again.Read(reader.trace, 1, reader.names));
    CHECK(!again.isValid && again.poses.IsEmpty() && again == reader.frame);
}

// 돌지 않은 노드는 자리를 지키고, 가중이 0인 입력도 도는 노드다.
TEST(EditorAnimation_GraphLiveReadsNodesThatDidNotRun) {
    PlayScene scene;
    REQUIRE(scene.ready && scene.AddHold(1.0f) && scene.AddHold(5.0f));
    const AnimationValueRef amount = scene.Float("Amount", 1.0f);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, amount);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start() && scene.Update(0.125));
    Reader reader(scene.Memory());
    REQUIRE(reader.Read(scene) && reader.frame.poses.Size() == 4);
    CHECK(!reader.frame.poses[2].hasRun && reader.frame.poses[3].hasRun &&
          reader.frame.poses[1].topInput == 1 && reader.frame.poses[1].topInputWeight == 1.0f);
}

// 두 클립을 섞는 동안에는 가중이 큰 재생을 보인다.
TEST(EditorAnimation_GraphLiveReadsTheHeavierPlayback) {
    RandomPlayScene scene;
    REQUIRE(scene.ready && scene.AddHolds(2));
    RandomEntry first;
    first.blendSeconds = 0.5f;
    RandomEntry second = first;
    second.clip = 1;
    REQUIRE(scene.BuildPair(first, second));
    Reader reader(scene.Memory());
    bool hasBlended = false;
    constexpr uint32 Steps = 16;
    for (uint32 step = 0; step < Steps; ++step) {
        REQUIRE(scene.Update(0.125) && reader.Read(scene));
        const uint32 shown = reader.frame.poses[1].playback;
        REQUIRE(shown < reader.frame.playbacks.Size());
        for (const AnimationGraphLiveFrame::Playback& each : reader.frame.playbacks) {
            CHECK(each.weight <= reader.frame.playbacks[shown].weight);
        }

        hasBlended = hasBlended || reader.frame.playbacks.Size() == 2;
    }

    CHECK(hasBlended);
}

TEST(EditorAnimation_GraphLiveReadsSyncGroups) {
    SyncScene scene;
    scene.Join(0, scene.Short(), 0.75f);
    scene.Join(1, scene.Long(), 0.25f);
    REQUIRE(scene.StartProbe());
    scene.Step(0.125);
    Reader reader(scene.Memory());
    REQUIRE(reader.Read(scene) && reader.frame.playbacks.Size() == 2);
    for (const AnimationGraphLiveFrame::Playback& each : reader.frame.playbacks) {
        REQUIRE(each.syncGroup != NoAnimationGraphLiveIndex);
        CHECK(reader.names.View(each.syncGroup) == "Feet" && each.leadsSync == (each.asset == 0));
    }
}

TEST(EditorAnimation_GraphLiveReadsTransitions) {
    BackAndForth scene;
    REQUIRE(scene.StartMachine() && scene.Step(0.25));
    const AnimationGraphLiveFrame& frame = scene.reader.frame;
    REQUIRE(frame.machines.Size() == 1);
    CHECK(frame.machines[0].state == 0 && frame.transitions.IsEmpty() && frame.states.Size() == 1);

    scene.On(scene.toB);
    REQUIRE(scene.Step(0.25));
    CHECK(frame.machines[0].state == 1 && frame.states.Size() == 2);
    CHECK(frame.transitions.Size() == 1 && scene.reader.HasTransition(0, 1.0f, 0.25f));

    // 돌아가는 전이가 겹친다. 섞는 시간은 A의 남은 몫인 0.5초다.
    REQUIRE(scene.Step(0.25));
    scene.Off(scene.toB);
    scene.On(scene.toA);
    REQUIRE(scene.Step(0.125));
    CHECK(frame.transitions.Size() == 2 && scene.reader.HasTransition(0, 1.0f, 0.625f) &&
          scene.reader.HasTransition(1, 1.0f, 0.25f));

    // 같은 전이를 다시 타면 나중에 시작한 것만 보인다. B의 남은 몫은 0.53125초다.
    scene.Off(scene.toA);
    scene.On(scene.toB);
    REQUIRE(scene.Step(0.125));
    CHECK(frame.transitions.Size() == 2 && scene.reader.HasTransition(0, 1.0f, 4.0f / 17.0f) &&
          scene.reader.HasTransition(1, 1.0f, 0.5f));
}

// 섞는 시간이 없는 전이는 마지막 길로 0.5초 동안 보인다.
TEST(EditorAnimation_GraphLiveReadsInstantTransitions) {
    TransitionOptions inertial;
    inertial.mode = AnimationTransitionMode::Inertial;
    BackAndForth scene(inertial);
    REQUIRE(scene.StartMachine() && scene.Step(0.25));
    scene.On(scene.toB);
    REQUIRE(scene.Step(0.125));
    const AnimationGraphLiveFrame& frame = scene.reader.frame;
    REQUIRE(frame.machines.Size() == 1 && frame.transitions.Size() == 1);
    const auto levelAt = [](double seconds) noexcept {
        return static_cast<float>(1.0 - seconds / AnimationGraphEndedTransitionSeconds);
    };
    CHECK(frame.machines[0].seconds < AnimationGraphEndedTransitionSeconds &&
          scene.reader.HasTransition(0, levelAt(frame.machines[0].seconds), -1.0f));
    const float before = frame.transitions[0].level;
    REQUIRE(scene.Step(0.125) && frame.transitions.Size() == 1);
    CHECK(frame.transitions[0].level < before);

    REQUIRE(scene.Step(0.5));
    CHECK(frame.transitions.IsEmpty() && frame.machines[0].state == 1);
}

// 바로 이어서 돌아가면 마지막 길만 남는다. 앞의 전이가 다 흐려지기 전이어도 그렇다.
TEST(EditorAnimation_GraphLiveReadsChainedInstantTransitions) {
    TransitionOptions inertial;
    inertial.mode = AnimationTransitionMode::Inertial;
    BackAndForth scene(inertial);
    REQUIRE(scene.StartMachine() && scene.Step(0.25));
    scene.On(scene.toB);
    REQUIRE(scene.Step(0.125));
    const AnimationGraphLiveFrame& frame = scene.reader.frame;
    REQUIRE(frame.transitions.Size() == 1 && frame.transitions[0].transition == 0);

    scene.Off(scene.toB);
    scene.On(scene.toA);
    REQUIRE(scene.Step(0.125) && frame.machines.Size() == 1);
    CHECK(frame.machines[0].state == 0 && frame.transitions.Size() == 1 &&
          frame.transitions[0].transition == 1 && frame.transitions[0].level > 0.0f &&
          !frame.transitions[0].progress);
}

// 셀 수 없는 수는 0이다. 그대로 두면 멈춰 있어도 자료가 앞의 것과 늘 다르다.
TEST(EditorAnimation_GraphLiveReadsNumbersThatAreNotFinite) {
    CallScene scene;
    REQUIRE(scene.AddHold(1.0f) && scene.AddHold(5.0f));
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    (void)scene.Blend(2, 3, scene.t.Constant(0.25f));
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    REQUIRE(scene.Start() && scene.Update(0.125));
    Reader reader(scene.Memory());
    REQUIRE(reader.Read(scene) && reader.trace.playbacks.Size() == 2);
    for (AnimationTracedNode& node : reader.trace.nodes) {
        node.weight = platform::PlatformMath::QuietNaN<float>();
    }

    reader.trace.playbacks[0].weight = platform::PlatformMath::Infinity<float>();
    reader.trace.playbacks[0].blendInput.y = platform::PlatformMath::QuietNaN<double>();
    REQUIRE(reader.frame.Read(reader.trace, 0, reader.names));
    CHECK(reader.frame.poses[1].hasRun && reader.frame.poses[1].weight == 0.0f &&
          reader.frame.poses[1].topInputWeight == 0.0f);
    CHECK(reader.frame.playbacks[0].weight == 0.0f &&
          reader.frame.playbacks[0].blendInput.y == 0.0);
    AnimationGraphLiveFrame again(scene.Memory());
    REQUIRE(again.Read(reader.trace, 0, reader.names));
    CHECK(again == reader.frame);
}

// 분기점을 거친 길은 모두 보인다. 마지막 길에도 있지만 섞는 중인 쪽을 보인다.
TEST(EditorAnimation_GraphLiveReadsJunctionPaths) {
    MachineScene scene;
    const AnimationValueRef go = scene.Switch("Go");
    const uint32 a = scene.Hold("A", 0.0f);
    const uint32 b = scene.Hold("B", 8.0f);
    const uint32 middle = scene.machine.Junction("Middle", scene.always);
    const uint32 toMiddle = scene.machine.Go(a, middle, go);
    const uint32 toB = scene.machine.Go(middle, b, scene.always);
    REQUIRE(scene.StartMachine() && scene.Advance(0.25));
    scene.On(go);
    REQUIRE(scene.Advance(0.25));
    Reader reader(scene.Memory());
    REQUIRE(reader.Read(scene));
    CHECK(reader.frame.transitions.Size() == 2 && reader.HasTransition(toMiddle, 1.0f, 0.25f) &&
          reader.HasTransition(toB, 1.0f, 0.25f));
}

// 분기점에 머물면 비율이 있는 상태가 없고 지금 번호가 분기점이다.
TEST(EditorAnimation_GraphLiveReadsAWaitingJunction) {
    MachineScene scene;
    const uint32 entry = scene.machine.Junction("Entry", ConstantBool(scene.t, false));
    const uint32 one = scene.Hold("One", 1.0f);
    (void)scene.machine.Go(entry, one, ConstantBool(scene.t, false));
    REQUIRE(scene.StartMachine(entry) && scene.Advance(0.125));
    Reader reader(scene.Memory());
    REQUIRE(reader.Read(scene) && reader.frame.machines.Size() == 1);
    CHECK(reader.frame.machines[0].state == entry && reader.frame.states.IsEmpty() &&
          reader.frame.isValid);
}

} // namespace animation_graph_live_frame_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
