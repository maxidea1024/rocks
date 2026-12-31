#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Live/AnimationGraphLive.h"
#include "../Private/Graph/Live/AnimationGraphLiveCanvas.h"
#include "AnimationEditsTestSupport.h"
#include "AnimationGraphPreviewTestBench.h"

#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <GraphView/GraphTab.h>
#include <GraphView/GraphTabs.h>
#include <ToolElements/Docking/DockManager.h>

// 그래프 창이 미리 보기의 상태를 노드에 보이는 시험이다(Docs/Design/AnimationGraph 26.2절): 어느
// 판의 표로 보이는지, 남고 지워지는 때, 탭.
namespace animation_graph_live_window_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

using Command = AnimationPreviewCommand;
using LiveKind = GraphNodeActivityKind;

constexpr StringView NewTabId = "AnimationGraphEditor.Graph.1";

struct LiveBench : GraphPreviewBench {
    // 지금 문서의 프로그램을 재생하는 창이다. 결과와 클립 하나다.
    bool OpenLive() noexcept {
        if (!OpenPlayable()) {
            return false;
        }

        result = FindNode(AnimationOutputNodeKey);
        return LoadMesh() && PlayDocument() && Step();
    }

    // 재생하는 자료를 지금 문서의 프로그램으로 바꾼다.
    bool PlayDocument() noexcept {
        PlayedGraphSpec spec;
        spec.programHash = Checker().Map().program;
        return LoadGraph(spec);
    }

    // 클립 노드의 설정을 options의 비트로 정한다. 값이 다르면 프로그램도 다르다.
    bool SetPlayback(uint32 options) noexcept {
        const auto isOn = [options](uint32 bit) noexcept { return (options >> bit & 1u) != 0; };
        nodegraph::NodePropertyWriter writer(screen.allocator,
                                             GeneratedType<AnimationClipNodeProperties>::Schema());
        if (!writer.WriteGuid("clip", FixedId(WalkId).value) ||
            !writer.WriteBool("loop", !isOn(0)) || !writer.WriteBool("resetOnRelevant", isOn(1)) ||
            !writer.WriteBool("ignoreForAutomatic", isOn(2)) ||
            !writer.WriteBool("startAtOwnPosition", isOn(3))) {
            return false;
        }

        auto bytes = writer.Finish();
        nodegraph::GraphCommandList list(screen.allocator);
        return bytes && list.SetNodeProperties(Canvas().Graph(), clip, bytes.Value().View()) &&
               Execute(list);
    }

    LiveKind Shown(Guid node) noexcept {
        return Canvas().NodeActivity(node).kind;
    }

    bool Says(Guid node, StringView expected) noexcept {
        const auto text = graphWindow->Live().Values().Caption(node);
        return text && animation_edits_test_support::ShowsAs(text.Value(), expected);
    }

    Guid result{};
};

} // namespace

TEST(EditorAnimation_GraphLiveShowsThePreview) {
    LiveBench bench;
    REQUIRE(bench.OpenLive());
    // 모은 것은 다음 셸 프레임에 보인다.
    CHECK(bench.Shown(bench.clip) == LiveKind::Running &&
          bench.Shown(bench.result) == LiveKind::Running);
    CHECK(bench.Canvas().NodeActivity(bench.clip).level == 1.0f &&
          bench.Says(bench.result, "100%"));
    const uint32 caption = bench.Canvas().NodeActivity(bench.clip).caption;
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Canvas().NodeActivity(bench.clip).caption != caption);

    // 멈추면 그 자리의 값이 남고 할 일도 없다.
    REQUIRE(bench.Run(Command::PlayPause) && bench.Step() && bench.Step());
    const GraphNodeActivity paused = bench.Canvas().NodeActivity(bench.clip);
    const uint64 revision = bench.graphWindow->Live().Revision();
    REQUIRE(bench.Step() && bench.Step());
    CHECK(paused.kind == LiveKind::Running && bench.Canvas().NodeActivity(bench.clip) == paused &&
          bench.graphWindow->Live().Revision() == revision &&
          !bench.graphWindow->Live().NeedsUpdate());
}

// Realtime을 끄거나 viewport가 가려지면 캐릭터가 그 자리에 멈추고 표시도 남는다.
TEST(EditorAnimation_GraphLiveStaysWhileThePreviewWaits) {
    LiveBench bench;
    REQUIRE(bench.OpenLive() && bench.Preview().IsPlaying());
    bench.View().SetRealtime(false);
    REQUIRE(bench.Step() && bench.Step());
    const GraphNodeActivity waiting = bench.Canvas().NodeActivity(bench.clip);
    const uint64 stopped = bench.graphWindow->Live().Revision();
    REQUIRE(bench.Step() && bench.Step());
    CHECK(waiting.kind == LiveKind::Running && bench.Canvas().NodeActivity(bench.clip) == waiting &&
          bench.graphWindow->Live().Revision() == stopped);

    bench.View().SetRealtime(true);
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.graphWindow->Live().Revision() != stopped);
    ui::DockManager& docks = *bench.content.docks;
    REQUIRE(docks.CloseTab(AnimationGraphEditorViewportTab) && bench.Settle());
    const GraphNodeActivity hidden = bench.Canvas().NodeActivity(bench.clip);
    const uint64 closed = bench.graphWindow->Live().Revision();
    REQUIRE(bench.Step() && bench.Step());
    CHECK(hidden.kind == LiveKind::Running && bench.Canvas().NodeActivity(bench.clip) == hidden &&
          bench.graphWindow->Live().Revision() == closed);
    REQUIRE(docks.OpenTab(AnimationGraphEditorViewportTab) && bench.Settle() && bench.Step() &&
            bench.Step());
    CHECK(bench.graphWindow->Live().Revision() != closed);
}

// 캐릭터의 상태를 읽을 수 없으면 앞의 표시가 남지 않는다.
TEST(EditorAnimation_GraphLiveClearsWithoutAGraph) {
    LiveBench bench;
    REQUIRE(bench.OpenLive() && bench.Shown(bench.clip) == LiveKind::Running);
    const SoftObjectRef<AnimationGraph> none(bench.screen.allocator);
    REQUIRE(bench.With([&none](SkeletalMeshComponent& mesh) noexcept {
        return mesh.SetAnimationGraph(none).IsOk();
    }));
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Shown(bench.clip) == LiveKind::None &&
          bench.Shown(bench.result) == LiveKind::None && !bench.graphWindow->Live().NeedsUpdate());
}

// 저장해 적용한 판은 그 뒤에 몇 번을 고쳐 검사해도 남는다.
TEST(EditorAnimation_GraphLiveKeepsTheAppliedProgram) {
    constexpr uint32 Edits = AnimationGraphMaps::MaxRecent + 2;
    LiveBench bench;
    REQUIRE(bench.OpenLive());
    const ContentHash applied = bench.Checker().Map().program;
    ContentHash first{};
    // 1부터라 처음 문서와 같은 설정이 없다.
    for (uint32 edit = 1; edit <= Edits; ++edit) {
        REQUIRE(bench.SetPlayback(edit) && bench.Settle() && bench.Checker().ErrorCount() == 0);
        const ContentHash checked = bench.Checker().Map().program;
        REQUIRE(!(checked == applied));
        first = edit == 1 ? checked : first;
    }

    const AnimationGraphMaps& maps = bench.graphWindow->Live().Maps();
    CHECK(maps.Find(applied) != nullptr && maps.Find(first) == nullptr);
    REQUIRE(bench.Step());
    CHECK(bench.Shown(bench.clip) == LiveKind::Running);
}

// 고친 뒤 새 판이 들어올 때까지 앞의 표로 보인다.
TEST(EditorAnimation_GraphLiveFollowsOlderPrograms) {
    LiveBench bench;
    REQUIRE(bench.OpenLive());
    REQUIRE(bench.AddFromMenu("Play Clip", {-300, 200}));
    REQUIRE(bench.Canvas().Selection().Count() == 1);
    const Guid added = *bench.Canvas().Selection().begin();
    REQUIRE(bench.Settle() && bench.Step());
    CHECK(bench.Shown(bench.clip) == LiveKind::Running && bench.Shown(added) == LiveKind::None);

    // 오류가 있는 동안에도 앞의 그래프가 돈다.
    REQUIRE(bench.SetClip(bench.clip, AssetId{}) && bench.Settle() && bench.Step());
    REQUIRE(bench.Checker().ErrorCount() != 0);
    CHECK(bench.Shown(bench.clip) == LiveKind::Running && bench.Says(bench.result, "100%"));

    // 모르는 프로그램이면 모두 평소 모양이다. 흐려지지 않는다.
    PlayedGraphSpec unknown;
    unknown.programHash.bytes[0] = 0xAB;
    REQUIRE(bench.LoadGraph(unknown) && bench.Step() && bench.Step());
    CHECK(bench.Shown(bench.clip) == LiveKind::None && bench.Shown(bench.result) == LiveKind::None);

    // 고쳐서 새 판이 들어오면 다시 보인다.
    REQUIRE(bench.SetClip(bench.clip, FixedId(WalkId)) && bench.Settle() && bench.PlayDocument() &&
            bench.Step());
    CHECK(bench.Shown(bench.clip) == LiveKind::Running);
}

// 지운 노드를 되돌리면 다시 보인다. 선의 출처도 지금 문서를 따른다.
TEST(EditorAnimation_GraphLiveFollowsTheDocument) {
    LiveBench bench;
    REQUIRE(bench.OpenLive() && bench.Run(Command::PlayPause) && bench.Step());
    nodegraph::GraphCommandList list(bench.screen.allocator);
    REQUIRE(list.RemoveNodes(bench.Canvas().Graph(), Span<const Guid>(&bench.clip, 1)) &&
            bench.Execute(list) && bench.Settle());
    // 결과로 오는 자세가 없으니 말할 것이 없다.
    CHECK(bench.Shown(bench.result) == LiveKind::None);
    REQUIRE(bench.Undo() && bench.Settle());
    CHECK(bench.Shown(bench.clip) == LiveKind::Running &&
          bench.Shown(bench.result) == LiveKind::Running);
}

// 같은 그래프를 두 탭에서 본다. 가려진 탭은 보일 때 맞춘다.
TEST(EditorAnimation_GraphLiveInTwoTabs) {
    LiveBench bench;
    REQUIRE(bench.OpenLive());
    GraphTabs& tabs = bench.graphWindow->Tabs();
    const Guid main = bench.Canvas().Graph();
    REQUIRE(bench.AddFromMenu("State Machine", {-300, 200}));
    const Guid machine = bench.FindNode(AnimationStateMachineNodeKey);
    REQUIRE(bench.DoubleClick(machine) && bench.Canvas().Graph() != main);
    REQUIRE(tabs.OpenInNewTab(main) && bench.Settle() && bench.Step());
    REQUIRE(tabs.Count() == 2 && bench.Canvas().Graph() == main);
    CHECK(bench.Shown(bench.clip) == LiveKind::Running);

    GraphCanvas& first = *tabs.FirstTab().Canvas();
    REQUIRE(tabs.FirstTab().Navigator().Open(main) && bench.Settle() && bench.Step());
    REQUIRE(bench.content.docks->OpenTab(AnimationGraphEditorGraphTab) && bench.Settle() &&
            bench.Step());
    REQUIRE(tabs.IsShown(tabs.FirstTab()) && first.Graph() == main);
    CHECK(first.NodeActivity(bench.clip).kind == LiveKind::Running);

    REQUIRE(bench.content.docks->OpenTab(NewTabId) && bench.Settle() && bench.Step());
    CHECK(bench.Shown(bench.clip) == LiveKind::Running);
    REQUIRE(bench.content.docks->CloseTab(NewTabId) && bench.Settle() && bench.Step());
    CHECK(tabs.Count() == 1 && bench.Shown(bench.clip) == LiveKind::Running);
}

// 후처리로 재생하면 후처리 그래프의 상태를 본다.
TEST(EditorAnimation_GraphLiveOfThePostProcess) {
    LiveBench bench;
    REQUIRE(bench.OpenPlayable() && bench.LoadMesh(bench.graphAsset) &&
            bench.Preview().IsPostProcess());
    PlayedGraphSpec spec;
    spec.passesInput = true;
    spec.programHash = bench.Checker().Map().program;
    REQUIRE(bench.LoadGraph(spec) && bench.Step());
    CHECK(bench.Shown(bench.clip) == LiveKind::Running);
}

// 놓은 창은 값을 남기지 않는다.
TEST(EditorAnimation_GraphLiveAfterRelease) {
    LiveBench bench;
    REQUIRE(bench.OpenLive());
    const SharedPtr<GraphCanvas> canvas = bench.graphWindow->Tabs().FirstTab().Canvas();
    const SharedPtr<AnimationGraphWindow> window = bench.graphWindow;
    const Guid clip = bench.clip;
    bench.CloseContent();
    CHECK(canvas->NodeActivity(clip).kind == LiveKind::None);
    CHECK(!window->Live().NeedsUpdate() &&
          window->Live().Values().Activity(clip).kind == LiveKind::None);
}

// 뗀 처리기는 캔버스에 남지 않는다.
TEST(EditorAnimation_GraphLiveDetaches) {
    LiveBench bench;
    REQUIRE(bench.OpenLive());
    GraphTab& tab = bench.graphWindow->Tabs().FirstTab();
    auto own = SharedPtr<AnimationGraphLiveCanvas>::TryMake(bench.screen.allocator,
                                                            bench.screen.allocator);
    REQUIRE(own);
    AnimationGraphLiveCanvas& live = *own.Value();
    CHECK(!live.IsOf(tab) && !live.NeedsRefresh(bench.graphWindow->Tabs()));
    REQUIRE(live.Attach(tab, bench.graphWindow->Live(), *bench.graphWindow->LiveControl(), {},
                        bench.screen.MakeShaper()));
    REQUIRE(live.IsOf(tab) && live.NeedsRefresh(bench.graphWindow->Tabs()));
    live.Refresh(bench.graphWindow->Tabs());
    CHECK(bench.Shown(bench.clip) == LiveKind::Running &&
          !live.NeedsRefresh(bench.graphWindow->Tabs()));

    live.Detach();
    live.Detach();
    CHECK(!live.IsOf(tab) && bench.Shown(bench.clip) == LiveKind::None);
    // 떼고 나면 창의 값이 바뀌어도 그대로다.
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Shown(bench.clip) == LiveKind::None);
}

} // namespace animation_graph_live_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
