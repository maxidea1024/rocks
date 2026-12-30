#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Live/AnimationGraphMaps.h"
#include "AnimationGraphLiveTestBench.h"

#include <Base/InitializerList.h>

// 도는 프로그램의 번호를 문서의 노드와 선에 잇는 시험이다(Docs/Design/AnimationGraph 26.2절).
namespace animation_graph_live_plan_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_live_test_support;

namespace {

constexpr StringView Reroute = nodegraph::RerouteNodeTypeName;

} // namespace

// 재경유가 이어진 길은 자세를 보내는 노드의 값을 보인다. 값 노드의 선은 말하지 않는다.
TEST(EditorAnimation_GraphLiveReroutes) {
    LiveScene scene;
    REQUIRE(scene.ready);
    const Guid result = scene.AddPose(AnimationOutputNodeKey);
    const Guid clip = scene.AddPose(AnimationClipNodeKey);
    const Guid first = scene.Add(Reroute);
    const Guid second = scene.Add(Reroute);
    const Guid loose = scene.Add(Reroute);
    const Guid value = scene.Add(AnimationStateSecondsNodeKey);
    const Guid valueReroute = scene.Add(Reroute);
    const auto fromClip = scene.Connect(clip, "Pose", first, "In");
    const auto between = scene.Connect(first, "Out", second, "In");
    const auto toResult = scene.Connect(second, "Out", result, "Result");
    const auto fromValue = scene.Connect(value, "Seconds", valueReroute, "In");
    const auto toClip = scene.Connect(valueReroute, "Out", clip, "Speed");
    REQUIRE(scene.Build());

    (void)scene.Run(0, 1.0f);
    (void)scene.Run(1, 0.25f);
    CHECK(scene.Update());
    for (const nodegraph::GraphEdge* const edge : {&fromClip, &between, &toResult}) {
        CHECK(scene.ShowsWire(*edge, WireKind::Weight, 0.25f));
    }

    CHECK(scene.Shows(first, LiveKind::Running, 0.25f) &&
          scene.Shows(second, LiveKind::Running, 0.25f));
    // 결과는 프로그램의 자기 가중이 아니라 들어오는 선의 값이다.
    CHECK(scene.Shows(result, LiveKind::Running, 0.25f) && scene.Says(result, "25%"));
    CHECK(scene.Says(first, {}) && scene.Shows(loose, LiveKind::None));
    CHECK(scene.Shows(value, LiveKind::None) && scene.Shows(valueReroute, LiveKind::None));
    CHECK(scene.ShowsWire(fromValue, WireKind::None) && scene.ShowsWire(toClip, WireKind::None));

    scene.frame.poses[1] = {};
    CHECK(scene.Update());
    CHECK(scene.Shows(clip, LiveKind::Idle) && scene.Shows(first, LiveKind::Idle) &&
          scene.Shows(result, LiveKind::Idle) && scene.Says(result, {}));
    CHECK(scene.ShowsWire(toResult, WireKind::Idle));
    CHECK(!scene.Update());
}

// 접은 그래프의 안팎의 선은 저쪽의 노드를 찾는다. 노드와 입출구는 지나는 것 가운데 가장 큰 값이다.
TEST(EditorAnimation_GraphLiveCollapsedGraphs) {
    LiveScene scene;
    REQUIRE(scene.ready);
    const Guid result = scene.AddPose(AnimationOutputNodeKey);
    const Guid blend = scene.AddPose(AnimationTwoWayBlendNodeKey);
    const Guid walk = scene.AddPose(AnimationClipNodeKey);
    const Guid run = scene.AddPose(AnimationClipNodeKey);
    const LiveScene::Folded outer = scene.AddFolded();
    const LiveScene::Folded inner = scene.AddFolded(outer.graph);
    const Guid inside = scene.AddPose(AnimationSlotNodeKey, inner.graph);

    const auto walkIn = scene.Connect(walk, "Pose", outer.node, "Walk");
    const auto runIn = scene.Connect(run, "Pose", outer.node, "Run");
    // Walk는 그대로 지나고, Run은 안의 접은 그래프에서 슬롯을 거친다.
    const auto walkThrough =
        scene.Connect(outer.input, "Walk", outer.output, "WalkOut", outer.graph);
    const auto runInner = scene.Connect(outer.input, "Run", inner.node, "In", outer.graph);
    const auto toSlot = scene.Connect(inner.input, "In", inside, "Source", inner.graph);
    const auto fromSlot = scene.Connect(inside, "Pose", inner.output, "Out", inner.graph);
    const auto innerOut = scene.Connect(inner.node, "Out", outer.output, "RunOut", outer.graph);
    const auto walkOut = scene.Connect(outer.node, "WalkOut", blend, "A");
    const auto runOut = scene.Connect(outer.node, "RunOut", blend, "B");
    (void)scene.Connect(blend, "Pose", result, "Result");
    REQUIRE(scene.Build());

    (void)scene.Run(0, 1.0f);
    (void)scene.Run(1, 1.0f);
    (void)scene.Run(2, 0.25f);
    (void)scene.Run(3, 0.5f);
    (void)scene.Run(4, 0.75f);
    CHECK(scene.Update());
    CHECK(scene.ShowsWire(walkIn, WireKind::Weight, 0.25f) &&
          scene.ShowsWire(walkThrough, WireKind::Weight, 0.25f) &&
          scene.ShowsWire(walkOut, WireKind::Weight, 0.25f));
    CHECK(scene.ShowsWire(runIn, WireKind::Weight, 0.5f) &&
          scene.ShowsWire(runInner, WireKind::Weight, 0.5f) &&
          scene.ShowsWire(toSlot, WireKind::Weight, 0.5f));
    CHECK(scene.ShowsWire(fromSlot, WireKind::Weight, 0.75f) &&
          scene.ShowsWire(innerOut, WireKind::Weight, 0.75f) &&
          scene.ShowsWire(runOut, WireKind::Weight, 0.75f));
    CHECK(scene.Shows(outer.node, LiveKind::Running, 0.75f) &&
          scene.Shows(outer.output, LiveKind::Running, 0.75f) &&
          scene.Shows(outer.input, LiveKind::Running, 0.5f));
    CHECK(scene.Shows(inner.node, LiveKind::Running, 0.75f) &&
          scene.Shows(inner.input, LiveKind::Running, 0.5f));
    CHECK(scene.Says(outer.node, {}) && scene.Says(outer.output, {}));

    // 하나라도 돌면 도는 것이다. 모두 돌지 않으면 흐리다.
    scene.frame.poses[4] = {};
    scene.frame.poses[3] = {};
    CHECK(scene.Update());
    CHECK(scene.Shows(outer.node, LiveKind::Running, 0.25f) &&
          scene.Shows(inner.node, LiveKind::Idle) && scene.ShowsWire(runOut, WireKind::Idle));
    scene.frame.poses[2] = {};
    CHECK(scene.Update() && scene.Shows(outer.node, LiveKind::Idle));
}

// 깨진 문서의 고리를 따라 돌지 않는다.
TEST(EditorAnimation_GraphLiveCycles) {
    LiveScene scene;
    REQUIRE(scene.ready);
    const Guid result = scene.AddPose(AnimationOutputNodeKey);
    const Guid first = scene.Add(Reroute);
    const Guid second = scene.Add(Reroute);
    const auto around = scene.Connect(first, "Out", second, "In");
    (void)scene.Connect(second, "Out", first, "In");
    const auto out = scene.Connect(second, "Out", result, "Result");

    // 자기 입구가 자기 출구로 이어지고, 바깥에서도 자기에게 돌아온다.
    const LiveScene::Folded folded = scene.AddFolded();
    (void)scene.Connect(folded.input, "In", folded.output, "Out", folded.graph);
    const auto loop = scene.Connect(folded.node, "Out", folded.node, "In");
    // 주인이 없는 접은 그래프다.
    constexpr Guid Orphan{4, 1};
    REQUIRE(scene.AddGraph(Orphan, nodegraph::GraphRole::Collapsed, Guid{9, 9}));
    const Guid entry = scene.Add(nodegraph::GraphInputNodeTypeName, Orphan);
    const Guid exit = scene.Add(nodegraph::GraphOutputNodeTypeName, Orphan);
    const auto lost = scene.Connect(entry, "In", exit, "Out", Orphan);
    REQUIRE(scene.Build());

    (void)scene.Run(0, 1.0f);
    (void)scene.Update();
    CHECK(scene.Shows(first, LiveKind::None) && scene.Shows(second, LiveKind::None) &&
          scene.Shows(result, LiveKind::None) && scene.Shows(folded.node, LiveKind::None) &&
          scene.Shows(exit, LiveKind::None));
    CHECK(scene.ShowsWire(around, WireKind::None) && scene.ShowsWire(out, WireKind::None) &&
          scene.ShowsWire(loop, WireKind::None) && scene.ShowsWire(lost, WireKind::None));
}

// 이어지지 않은 노드와 적용한 뒤에 더한 노드는 돌지 않은 것이 아니라 모르는 것이다.
TEST(EditorAnimation_GraphLiveUnknownNodes) {
    LiveScene scene;
    REQUIRE(scene.ready);
    const Guid result = scene.AddPose(AnimationOutputNodeKey);
    const Guid known = scene.AddPose(AnimationClipNodeKey);
    const Guid added = scene.Add(AnimationClipNodeKey);
    const Guid missingType = scene.Add("Animation.NoSuchNode");
    const Guid reroute = scene.Add(Reroute);
    const Guid other = scene.Add(Reroute);
    const LiveScene::Folded folded = scene.AddFolded();
    const auto edge = scene.Connect(added, "Pose", reroute, "In");
    const auto missing = scene.Connect(missingType, "Pose", other, "In");
    const auto toNode = scene.Connect(reroute, "Out", folded.node, "New");
    const auto toKnown = scene.Connect(known, "Pose", folded.node, "Old");
    (void)scene.Connect(folded.input, "New", folded.output, "NewOut", folded.graph);
    (void)scene.Connect(folded.input, "Old", folded.output, "OldOut", folded.graph);
    REQUIRE(scene.Build());

    (void)scene.Run(0, 1.0f);
    CHECK(scene.Update());
    CHECK(scene.Shows(added, LiveKind::None) && scene.Shows(missingType, LiveKind::None) &&
          scene.Shows(reroute, LiveKind::None) && scene.Shows(other, LiveKind::None));
    CHECK(scene.ShowsWire(edge, WireKind::None) && scene.ShowsWire(missing, WireKind::None) &&
          scene.ShowsWire(toNode, WireKind::None) && scene.ShowsWire(toKnown, WireKind::Idle));
    CHECK(scene.Shows(result, LiveKind::None));
    // 하나는 돌지 않고 하나는 모르면 말하지 않는다. 하나가 돌면 그 값이다.
    CHECK(scene.Shows(folded.input, LiveKind::None) && scene.Shows(folded.output, LiveKind::None));
    (void)scene.Run(1, 0.5f);
    CHECK(scene.Update() && scene.Shows(folded.output, LiveKind::Running, 0.5f));
}

// 저장한 pose는 저장하는 쪽과 읽는 쪽이 따로 도는 노드다.
TEST(EditorAnimation_GraphLiveSavedPoses) {
    LiveScene scene;
    REQUIRE(scene.ready);
    const Guid result = scene.AddPose(AnimationOutputNodeKey);
    const Guid blend = scene.AddPose(AnimationTwoWayBlendNodeKey);
    const Guid first = scene.AddPose(AnimationUsePoseNodeKey);
    const Guid second = scene.AddPose(AnimationUsePoseNodeKey);
    const Guid save = scene.AddPose(AnimationSavePoseNodeKey);
    const Guid clip = scene.AddPose(AnimationClipNodeKey);
    const auto toA = scene.Connect(first, "Pose", blend, "A");
    const auto toB = scene.Connect(second, "Pose", blend, "B");
    const auto toSave = scene.Connect(clip, "Pose", save, "Pose");
    (void)scene.Connect(blend, "Pose", result, "Result");
    REQUIRE(scene.Build());
    (void)scene.Run(0, 1.0f);
    (void)scene.Run(1, 1.0f);
    (void)scene.Run(2, 0.25f);
    (void)scene.Run(3, 0.75f);
    (void)scene.Run(4, 0.75f);
    (void)scene.Run(5, 0.75f);
    CHECK(scene.Update());
    CHECK(scene.ShowsWire(toA, WireKind::Weight, 0.25f) &&
          scene.ShowsWire(toB, WireKind::Weight, 0.75f) &&
          scene.ShowsWire(toSave, WireKind::Weight, 0.75f));
    CHECK(scene.Shows(save, LiveKind::Running, 0.75f) && scene.Says(first, "25%"));
}

// 상태의 결과는 상태 기계 안의 비율이 아니라 전체에서의 비율이다. 안의 선과 같은 기준이다.
TEST(EditorAnimation_GraphLiveStateResults) {
    constexpr Guid Inside{4, 1};
    LiveScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddPose(AnimationOutputNodeKey);
    const Guid machine = scene.AddPose(AnimationStateMachineNodeKey);
    const Guid state = scene.Add(AnimationStateNodeKey);
    REQUIRE(scene.AddGraph(Inside, nodegraph::GraphRole::DomainDefined, state));
    const Guid result = scene.Add(AnimationOutputNodeKey, Inside);
    const Guid clip = scene.AddPose(AnimationClipNodeKey, Inside);
    const auto toResult = scene.Connect(clip, "Pose", result, "Result", Inside);
    scene.AddMachine(machine, Span<const Guid>(&state, 1), {});
    REQUIRE(scene.Build());

    (void)scene.Run(0, 1.0f);
    (void)scene.Run(1, 0.5f);
    (void)scene.Run(2, 0.25f);
    CHECK(scene.frame.machines.TryPushBack({.machine = 0, .state = 0, .seconds = 1.0}));
    CHECK(scene.frame.states.TryPushBack({.machine = 0, .state = 0, .weight = 0.5f}));
    CHECK(scene.Update());
    CHECK(scene.Shows(result, LiveKind::Running, 0.25f) && scene.Says(result, "25%") &&
          scene.ShowsWire(toResult, WireKind::Weight, 0.25f));
    CHECK(scene.Shows(state, LiveKind::Running, 0.5f));
}

// 같은 해시의 표는 새것으로 바뀌고, 적용한 것은 최근의 것에 밀려도 남는다.
TEST(EditorAnimation_GraphLiveMaps) {
    LiveScene scene;
    REQUIRE(scene.ready);
    AnimationGraphMaps maps(scene.allocator);
    const auto hashOf = [](uint32 number) noexcept {
        ContentHash hash;
        hash.bytes[0] = static_cast<uint8>(number + 1);
        return hash;
    };
    // 오류가 있는 문서의 빈 표다.
    CHECK(maps.Add(scene.map) && maps.LastVersion() == 0);

    const Guid before = scene.AddPose(AnimationOutputNodeKey);
    scene.map.program = hashOf(0);
    REQUIRE(maps.Add(scene.map) && maps.Find(hashOf(0)) != nullptr);
    CHECK(maps.Find(hashOf(0))->map.poses[0].node == before && maps.LastVersion() == 1);

    // 노드의 id만 바뀐 문서는 프로그램이 같다.
    const Guid after{5, 5};
    scene.map.poses[0].node = after;
    REQUIRE(maps.Add(scene.map));
    CHECK(maps.Find(hashOf(0))->map.poses[0].node == after &&
          maps.Find(hashOf(0))->version == maps.LastVersion() && maps.LastVersion() == 2);

    maps.SetApplied(hashOf(0));
    constexpr uint32 Added = AnimationGraphMaps::MaxRecent + 2;
    for (uint32 number = 1; number <= Added; ++number) {
        scene.map.program = hashOf(number);
        REQUIRE(maps.Add(scene.map));
    }

    CHECK(maps.Find(hashOf(0)) != nullptr && maps.Find(hashOf(2)) == nullptr &&
          maps.Find(hashOf(3)) != nullptr && maps.Find(hashOf(Added)) != nullptr);

    // 새로 적용하면 앞의 것은 오래된 하나일 뿐이다.
    maps.SetApplied(hashOf(Added));
    scene.map.program = hashOf(Added + 1);
    REQUIRE(maps.Add(scene.map));
    CHECK(maps.Find(hashOf(0)) == nullptr && maps.Find(hashOf(3)) != nullptr &&
          maps.Find(hashOf(Added)) != nullptr);
    maps.Clear();
    CHECK(maps.Find(hashOf(Added)) == nullptr && maps.LastVersion() != 0);
}

} // namespace animation_graph_live_plan_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
