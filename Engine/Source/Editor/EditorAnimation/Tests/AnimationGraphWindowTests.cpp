#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphEditorTestBench.h"

#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <GraphView/GraphDetails.h>
#include <GraphView/GraphFindResults.h>
#include <Localization/Loc.h>
#include <UiFramework/Controls/SearchBox.h>
#include <ToolElements/Docking/DockManager.h>

// 애니메이션 그래프 창의 시험이다(Docs/Design/AnimationGraph 24.4절).
namespace animation_graph_window_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

constexpr Guid WindowCommands[] = {AnimationGraphEditorCompileCommand,
                                   AnimationGraphEditorFindCommand, AnimationGraphEditorHomeCommand,
                                   AnimationGraphEditorCurveWiresCommand,
                                   AnimationGraphEditorLineWiresCommand};

// 클립을 여는 종류다. 연 id를 적고 result를 준다.
struct ClipOpener {
    bool Register(AssetKindRegistry& kinds) noexcept {
        auto made = kinds.Register({.type = ObjectTypeIdOf<AnimationClip>(),
                                    .displayName = Text(Invariant("Clip")),
                                    .open = AssetOpener::CreateLambda([this](AssetId id) noexcept {
                                        ++opens;
                                        opened = id;
                                        return result == ErrorCode::None
                                                   ? Result<void>::Success()
                                                   : Result<void>::Failure(result);
                                    })});
        if (!made) {
            return false;
        }

        token = Move(made.Value());
        return true;
    }

    AssetKindToken token;
    AssetId opened{};
    int32 opens = 0;
    ErrorCode result = ErrorCode::None;
};

} // namespace

TEST(EditorAnimation_GraphWindowOpens) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    CHECK(bench.content.element.Get() == bench.content.docks.Get());
    REQUIRE(bench.content.commands && bench.content.elementCommands);
    const ui::DockManager& docks = *bench.content.docks;
    CHECK(docks.IsOpen(AnimationGraphEditorGraphTab) &&
          docks.IsTabWellHidden(AnimationGraphEditorGraphTab));
    CHECK(docks.IsOpen(AnimationGraphEditorViewportTab) &&
          docks.IsTabWellHidden(AnimationGraphEditorViewportTab));
    // 조명 설정을 맡은 모듈이 없는 셸이다.
    CHECK(!docks.IsOpen(AnimationGraphEditorPreviewSceneTab));
    CHECK(docks.IsOpen(AnimationGraphEditorMembersTab));
    CHECK(docks.IsOpen(AnimationGraphEditorDetailsTab));
    CHECK(docks.IsOpen(AnimationGraphEditorPreviewParametersTab));
    CHECK(docks.IsOpen(AnimationGraphEditorAssetBrowserTab) &&
          docks.IsActive(AnimationGraphEditorPreviewParametersTab));
    CHECK(!docks.IsOpen(AnimationGraphEditorFindResultsTab));
    CHECK(!docks.IsOpen(AnimationGraphEditorMessagesTab));
    CHECK(!docks.IsOpen(AnimationGraphEditorCurvesTab) &&
          !docks.IsOpen(AnimationGraphEditorSkeletonTreeTab));
    // Members 뒤에 겹쳐 있다.
    CHECK(docks.IsOpen(AnimationGraphEditorPoseWatchTab) &&
          docks.IsActive(AnimationGraphEditorMembersTab));
    CHECK(bench.NodeCount() == 1 && bench.graphDetailsMade == 1);
    CHECK(bench.graphWindow->TitleBar()->Trail()->CrumbCount() == 1);
    CHECK(bench.Crumb(0) == "Moves");
    for (const Guid id : WindowCommands) {
        CHECK(bench.content.commands->IsEnabled(id));
    }

    CHECK(!bench.registration.FindWindow(nullptr));
    CHECK(!bench.registration.FindWindow(bench.root.Get()));
}

// 노드를 놓고 잇고 저장한 뒤 창을 다시 열어도 그대로다.
TEST(EditorAnimation_GraphWindowEditsAndReopens) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    const Guid clip = bench.AddClip(WalkId);
    REQUIRE(clip != Guid{});
    CHECK(bench.NodeCount() == 2 && bench.EdgeCount() == 1);
    REQUIRE(bench.Canvas().Model()->Undo().IsSuccess() && bench.Frame());
    CHECK(bench.EdgeCount() == 0);
    REQUIRE(bench.Canvas().Model()->Redo().IsSuccess() && bench.Frame());
    REQUIRE(bench.EdgeCount() == 1 && bench.Save());

    bench.CloseContent();
    CHECK(bench.graphDetailsReleased == 1);
    CHECK(bench.editing.CloseDocument(*bench.editing.FindDocument(bench.graphAsset)));
    REQUIRE(bench.assets.Packages().Close(bench.graphAsset));
    CHECK(bench.graphs.SessionCount() == 0);
    REQUIRE(bench.Open());
    CHECK(bench.NodeCount() == 2 && bench.EdgeCount() == 1);
    CHECK(bench.FindNode(AnimationClipNodeKey) == clip);
}

// 상태 기계의 노드를 두 번 누르면 그 안으로 들어간다. Home은 그래프마다 맞는 노드로 간다.
TEST(EditorAnimation_GraphWindowGoesIntoSubgraphs) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    const Guid main = bench.Canvas().Graph();
    REQUIRE(bench.AddFromMenu("State Machine", {-300, 0}));
    REQUIRE(bench.DoubleClick(bench.FindNode(AnimationStateMachineNodeKey)));
    CHECK(bench.Canvas().Graph() != main);
    CHECK(bench.graphWindow->TitleBar()->Trail()->CrumbCount() == 2);
    const Guid entry = bench.FindNode(AnimationStateEntryNodeKey);
    REQUIRE(entry != Guid{});
    bench.Canvas().ClearSelection();
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorHomeCommand) && bench.Frame());
    CHECK(bench.Canvas().IsSelected(entry));

    REQUIRE(bench.graphWindow->Navigator().GoToParent() && bench.Frame());
    CHECK(bench.Canvas().Graph() == main);
    REQUIRE(bench.content.commands->Execute(AnimationGraphEditorHomeCommand) && bench.Frame());
    CHECK(bench.Canvas().IsSelected(bench.FindNode(AnimationOutputNodeKey)));
    CHECK(bench.graphWindow->Navigator().CanGoBack());
}

TEST(EditorAnimation_GraphWindowCommands) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    ui::CommandList& commands = *bench.content.commands;
    REQUIRE(commands.Execute(AnimationGraphEditorFindCommand) && bench.Frame());
    CHECK(bench.content.docks->IsActive(AnimationGraphEditorFindResultsTab));
    // 검색 칸이나 그 안의 입력 칸이 초점을 가진다.
    const ui::Element* focus = bench.screen.app.GetFocus(0).Get();
    const ui::Element* const search = bench.graphWindow->FindResults()->SearchField();
    while (focus != nullptr && focus != search) {
        focus = focus->Parent();
    }

    CHECK(focus != nullptr);

    CHECK(commands.IsChecked(AnimationGraphEditorCurveWiresCommand));
    REQUIRE(commands.Execute(AnimationGraphEditorLineWiresCommand));
    CHECK(bench.Canvas().WireShape() == GraphWireShape::Line);
    CHECK(commands.IsChecked(AnimationGraphEditorLineWiresCommand) &&
          !commands.IsChecked(AnimationGraphEditorCurveWiresCommand));
}

// 에셋의 이름을 바꾸면 이동 줄의 첫 조각이 따라간다.
TEST(EditorAnimation_GraphWindowShowsTheNewName) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    AssetOperationReport report(bench.screen.allocator);
    REQUIRE(bench.assets.assets.session.Rename(GraphPath, "Runs", report));
    REQUIRE(bench.Frame());
    CHECK(bench.Crumb(0) == "Runs");
}

TEST(EditorAnimation_GraphWindowOpensTheAssetOfANode) {
    GraphEditorBench bench;
    ClipOpener clips;
    REQUIRE(bench.ready && bench.Register() && clips.Register(bench.kinds) && bench.OpenNew());
    const Guid main = bench.Canvas().Graph();
    const Guid clip = bench.AddClip(WalkId);
    REQUIRE(clip != Guid{} && bench.DoubleClick(clip));
    CHECK(clips.opens == 1 && clips.opened == FixedId(WalkId));
    CHECK(bench.Canvas().Graph() == main && bench.window.notices == 0);

    // 에셋을 쓰지 않는 노드와 아직 고르지 않은 노드는 할 일이 없다.
    REQUIRE(bench.DoubleClick(bench.FindNode(AnimationOutputNodeKey)));
    REQUIRE(bench.SetClip(clip, AssetId{}) && bench.DoubleClick(clip));
    CHECK(clips.opens == 1 && bench.window.notices == 0);

    // 열다가 실패한 것은 여는 쪽이 알린다.
    clips.result = ErrorCode::Busy;
    REQUIRE(bench.SetClip(clip, FixedId(RunId)) && bench.DoubleClick(clip));
    CHECK(clips.opens == 2 && bench.window.notices == 0);

    // 여는 것이 없으면 창이 알린다.
    clips.token = {};
    REQUIRE(bench.DoubleClick(clip));
    CHECK(clips.opens == 2 && bench.window.notices == 1);
    CHECK(ShowsAs(bench.window.notice, "Run could not be opened"));
    CHECK(bench.window.state == ui::NotificationCompletionState::Fail);

    // 지운 에셋이다. 종류를 찾을 수 없으므로 여는 함수를 부르지 않는다.
    constexpr uint64 DeletedId = 0x9298;
    REQUIRE(bench.SetClip(clip, FixedId(DeletedId)) && bench.DoubleClick(clip));
    CHECK(clips.opens == 2 && bench.window.notices == 2);
    CHECK(ShowsAs(bench.window.notice, "The asset of this node is missing"));
}

// 읽을 수 없는 노드를 두 번 눌러도 아무것도 열지 않는다.
TEST(EditorAnimation_GraphWindowIgnoresUnreadableNodes) {
    GraphEditorBench bench;
    ClipOpener clips;
    REQUIRE(bench.ready && bench.Register() && clips.Register(bench.kinds) && bench.OpenNew());
    const Name type =
        bench.registration.Nodes().Documents().Names().TryIntern("Game.Missing").Value();
    nodegraph::GraphNode node(bench.screen.allocator);
    node.id = {1, 1};
    node.type = type;
    node.typeSchemaVersion = 1;
    nodegraph::NodeLayout layout(bench.screen.allocator);
    layout.node = node.id;
    nodegraph::GraphCommandList list(bench.screen.allocator);
    REQUIRE(list.InsertNode(bench.Canvas().Graph(), node, layout) && bench.Execute(list));
    REQUIRE(bench.DoubleClick(node.id));
    CHECK(clips.opens == 0 && bench.window.notices == 0);
}

// 세부 내용을 만들지 못하면 창도 열리지 않고 그래프 세션도 생기지 않는다.
TEST(EditorAnimation_GraphWindowNeedsDetails) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register());
    bench.nodeDetails.Reset();
    CHECK(!bench.OpenNew());
    CHECK(bench.graphs.SessionCount() == 0);
}

// 창이 열린 채 에셋 세션의 NamePool이 바뀌면 옛 세션만 닫힌다. 열린 창은 비고 안전하게 닫힌다.
TEST(EditorAnimation_GraphWindowSurvivesANewNamePool) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    NamePool other(bench.screen.allocator);
    REQUIRE(other.Initialize());
    REQUIRE(bench.registration.Nodes().Prepare(&other, &bench.graphs));
    CHECK(bench.graphs.SessionCount() == 0);
    CHECK(bench.Frame());
    for (const Guid id : WindowCommands) {
        (void)bench.content.commands->Execute(id);
    }

    CHECK(bench.Frame());
    bench.CloseContent();
    CHECK(bench.graphDetailsReleased == 1);
    bench.registration.Release();
}

TEST(EditorAnimation_GraphWindowDetailsFollowTheSelection) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    const Guid clip = bench.AddClip(WalkId);
    REQUIRE(clip != Guid{});
    GraphDetails* const details = bench.graphWindow->NodeDetails();
    REQUIRE(details != nullptr);
    bench.Canvas().SetSelection(Span<const Guid>(&clip, 1));
    details->Flush();
    CHECK(details->ShowsNodes() && bench.targets == 1);
    // 고른 것이 없으면 빈 대상으로 바꿔 에셋을 보이게 한다.
    const int32 retargets = bench.retargets;
    bench.Canvas().ClearSelection();
    details->Flush();
    CHECK(!details->ShowsNodes() && bench.retargets == retargets + 1 && bench.targets == 0);
}

// 창을 닫으면 내용이 남아 있어도 문서와 셸을 쓰지 않는다. 등록을 놓으면 세션도 닫는다.
TEST(EditorAnimation_GraphWindowRelease) {
    GraphEditorBench bench;
    REQUIRE(bench.ready && bench.Register() && bench.OpenNew());
    AssetEditorContent& content = bench.content;
    content.release.Execute();
    CHECK(bench.graphDetailsReleased == 1 && !bench.Canvas().Model());
    CHECK(!bench.graphWindow->Navigator().IsStarted());
    for (const Guid id : WindowCommands) {
        CHECK(!content.commands->IsEnabled(id) && !content.commands->Execute(id));
    }

    CHECK(bench.Frame());
    content.release.Execute();
    CHECK(bench.graphDetailsReleased == 1);

    CHECK(bench.graphs.SessionCount() == 1);
    bench.registration.Release();
    CHECK(bench.graphs.SessionCount() == 0 && !bench.registration.Nodes().IsReady());
    CHECK(!bench.registration.FindWindow(content.docks.Get()));
    CHECK(bench.Frame());
}

} // namespace animation_graph_window_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
