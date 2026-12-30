#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPoseWatchTestBench.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <Core/Math/Color.h>
#include <Core/Optional.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <GraphView/GraphNodeMark.h>
#include <GraphView/GraphTab.h>
#include <GraphView/GraphTabs.h>
#include <TestSupport/Test.h>

// 그래프 창에서 노드를 지켜보기로 켜고 끄기다(Docs/Design/AnimationGraph 28.3절): 볼 수 있는 노드,
// 고른 노드 따라가기, 문서가 바뀔 때, 이름, 여러 탭과 창.
namespace animation_graph_pose_watch_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

constexpr StringView NewTabId = "AnimationGraphEditor.Graph.1";
constexpr LinearColor ChosenColor{0.25f, 0.5f, 0.75f, 1.0f};

bool HasMark(PoseWatchBench& bench, const GraphTab& tab, Guid node) noexcept {
    const AnimationGraphLiveCanvas* const live = bench.graphWindow->LiveCanvas(tab);
    return live != nullptr && !(live->Mark(node).icon == ui::VectorImageKey{}) &&
           tab.Canvas()->NodeMarkBounds(node).HasValue();
}

} // namespace

// 결과와 값의 노드에는 자세가 없다. 섞어 고르면 볼 수 있는 것만 켠다.
TEST(EditorAnimation_PoseWatchTakesPoseNodesOnly) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenPausedWithSpeed());
    const Guid speed = bench.FindNode("Animation.Parameter.Float");
    REQUIRE(speed != Guid{});
    bench.Canvas().ClearSelection();
    CHECK(!bench.CanToggle());
    REQUIRE(bench.SelectAll({bench.output, speed}));
    CHECK(!bench.CanToggle());
    REQUIRE(bench.SelectAll({bench.output, speed, bench.clip}) && bench.ToggleSelected());
    CHECK(bench.Watches().Items().Size() == 1 && bench.IsLasting(bench.clip));

    // 출력 핀이 없는 저장한 pose도, 상태 기계도 자세가 있다.
    const Guid saved = bench.Add("Save Pose", PoseWatchBench::SecondSpot);
    const Guid machine = bench.Add("State Machine", {-900, 0});
    REQUIRE(saved != Guid{} && machine != Guid{} && bench.SelectAll({saved, machine}) &&
            bench.ToggleSelected());
    CHECK(bench.IsLasting(saved) && bench.IsLasting(machine));

    // 상태의 상자는 아니다.
    REQUIRE(bench.DoubleClick(machine) && bench.Settle());
    const Guid state = bench.AddState("Idle", {200, 0});
    REQUIRE(state != Guid{} && bench.Select(state));
    CHECK(!bench.CanToggle());
}

// 문서를 바꾸는 일이 아니라 읽기 전용이어도 된다.
TEST(EditorAnimation_PoseWatchOfAReadOnlyGraph) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenClip());
    AssetDocument* const document = bench.editing.FindDocument(bench.graphAsset);
    REQUIRE(document != nullptr);
    document->SetReadOnly(true);
    const usize undos = bench.UndoCount();
    CHECK(bench.Toggle(bench.clip) && bench.IsLasting(bench.clip));
    CHECK(bench.Toggle(bench.clip) && bench.Watched(bench.clip) == nullptr);
    CHECK(bench.UndoCount() == undos);
    document->SetReadOnly(false);
}

TEST(EditorAnimation_PoseWatchFollowsTheSelection) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenClip());
    const Guid second = bench.AddClipNode(PoseWatchBench::SecondSpot);
    REQUIRE(second != Guid{} && bench.Toggle(second));

    // 켜면 이미 고른 노드에 바로 적용한다. 남는 것은 그대로다.
    REQUIRE(bench.SelectAll({bench.output, bench.clip, second}));
    CHECK(bench.Watched(bench.clip) == nullptr);
    bench.Watching().SetFollowsSelection(true);
    CHECK(bench.IsTemporary(bench.clip) && bench.IsLasting(second) &&
          bench.Watched(bench.output) == nullptr);
    // 눈은 화면에 보이는 노드에만 있다.
    REQUIRE(bench.Canvas().FitAll() && bench.Step() && bench.Step());
    CHECK(HasMark(bench, bench.graphWindow->Tabs().FirstTab(), second));

    bench.Canvas().ClearSelection();
    REQUIRE(bench.Frame());
    CHECK(bench.Watched(bench.clip) == nullptr && bench.IsLasting(second));

    // 같은 프레임에 고르고 뒤집어도 임시인 것으로 알고 남긴다.
    bench.Canvas().SetSelection(Span<const Guid>(&bench.clip, 1));
    REQUIRE(bench.ToggleSelected());
    CHECK(bench.IsLasting(bench.clip));
    REQUIRE(bench.ToggleSelected());
    CHECK(bench.IsTemporary(bench.clip));
    bench.Watching().SetFollowsSelection(false);
    CHECK(bench.Watched(bench.clip) == nullptr && bench.IsLasting(second));
}

// 활성 탭의 고르기를 따른다. 노드의 눈은 그 그래프를 보이는 탭마다 있다.
TEST(EditorAnimation_PoseWatchFollowsTheActiveTab) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenClip());
    const Guid second = bench.AddClipNode(PoseWatchBench::SecondSpot);
    REQUIRE(second != Guid{} && bench.Toggle(second));
    const Guid main = bench.Canvas().Graph();
    REQUIRE(bench.AddFromMenu("State Machine", {-300, 200}) &&
            bench.DoubleClick(bench.FindNode(AnimationStateMachineNodeKey)));
    const Guid machine = bench.Canvas().Graph();
    GraphTabs& tabs = bench.graphWindow->Tabs();
    REQUIRE(machine != main && tabs.FirstTab().Navigator().Open(main) && bench.Settle());
    bench.Watching().SetFollowsSelection(true);
    REQUIRE(bench.Select(bench.clip) && bench.IsTemporary(bench.clip));

    // 이미 보이는 그래프는 새 탭을 만들지 않으므로 다른 그래프로 연 뒤에 옮긴다.
    REQUIRE(tabs.OpenInNewTab(machine) && bench.Settle() &&
            tabs.ActiveTab().Navigator().Open(main) && bench.Settle());
    REQUIRE(tabs.Count() == 2 && bench.Canvas().Graph() == main &&
            bench.Canvas().Selection().IsEmpty());
    CHECK(bench.Watched(bench.clip) == nullptr && bench.IsLasting(second));
    REQUIRE(bench.ShowNode(second));
    CHECK(HasMark(bench, tabs.ActiveTab(), second));

    REQUIRE(bench.content.docks->OpenTab(AnimationGraphEditorGraphTab) && bench.Settle());
    CHECK(bench.IsTemporary(bench.clip));
    REQUIRE(bench.Canvas().JumpToNode(second) && bench.Settle());
    CHECK(HasMark(bench, tabs.FirstTab(), second));

    // 탭 하나를 닫아도 다른 탭의 눈은 남는다.
    REQUIRE(bench.content.docks->CloseTab(NewTabId) && bench.Settle());
    bench.Watching().SetVisible(second, false);
    REQUIRE(bench.Frame());
    CHECK(tabs.Count() == 1 && HasMark(bench, tabs.FirstTab(), second));
}

// 스위치는 사용자의 설정이라 열린 다른 창도 따른다.
TEST(EditorAnimation_PoseWatchSwitchReachesEveryWindow) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenClip());
    bench.SwapWindow();
    const bool opened = bench.OpenMembers(TargetBench::OuterPath) && bench.Watch();
    const Guid other = opened ? bench.AddClip(WalkId) : Guid{};
    const bool selected = other != Guid{} && bench.Select(other);
    bench.SwapWindow();
    REQUIRE(selected && bench.Select(bench.clip));

    bench.Watching().SetFollowsSelection(true);
    REQUIRE(bench.Frame());
    CHECK(bench.IsTemporary(bench.clip));
    bench.SwapWindow();
    const bool followed = bench.IsTemporary(other) && bench.Watching().FollowsSelection();
    bench.Watching().SetFollowsSelection(false);
    bench.SwapWindow();
    CHECK(followed);
    REQUIRE(bench.Frame());
    CHECK(bench.Watched(bench.clip) == nullptr);
}

// --- 문서가 바뀔 때 ---

TEST(EditorAnimation_PoseWatchReturnsWithItsNode) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.Toggle(bench.clip) && bench.OpenTab());
    bench.Watching().SetColor(bench.clip, ChosenColor);
    bench.Watching().SetVisible(bench.clip, false);
    REQUIRE(bench.RemoveNode(bench.clip));
    REQUIRE(bench.Watched(bench.clip) != nullptr);
    CHECK(!bench.Watched(bench.clip)->isPresent && bench.NameOf(bench.clip).IsEmpty());
    CHECK(bench.Lines().RootCount() == 0);

    REQUIRE(bench.Undo() && bench.Step());
    REQUIRE(bench.IsLasting(bench.clip) && bench.Watched(bench.clip)->isPresent);
    CHECK((bench.Watched(bench.clip)->color == ChosenColor) &&
          !bench.Watched(bench.clip)->isVisible && bench.Lists({bench.clip}));
}

// 고른 노드가 실행 취소로 사라지면 임시인 것도 사라진다.
TEST(EditorAnimation_PoseWatchFollowsUndo) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenClip());
    bench.Watching().SetFollowsSelection(true);
    const Guid second = bench.AddClipNode(PoseWatchBench::SecondSpot);
    REQUIRE(second != Guid{} && bench.Select(second) && bench.IsTemporary(second));
    // 속성을 넣은 것과 노드를 놓은 것이다.
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(!bench.Canvas().NodeBounds(second) && bench.Watched(second) == nullptr);
}

// 이름은 노드를 따라간다.
TEST(EditorAnimation_PoseWatchNamesFollowTheNode) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenClip());
    const Guid saved = bench.Add("Save Pose", PoseWatchBench::SecondSpot);
    REQUIRE(saved != Guid{} && bench.SetName(saved, AnimationSavePoseNodeKey, "Upper") &&
            bench.Toggle(saved));
    CHECK(bench.NameOf(saved).Contains("Upper"));
    const uint64 named = bench.Watching().Names().Revision();
    REQUIRE(bench.MoveNode(saved, {-300, 900}) && bench.Settle());
    CHECK(bench.Watching().Names().Revision() == named);
    REQUIRE(bench.SetName(saved, AnimationSavePoseNodeKey, "Lower") && bench.Settle());
    CHECK(bench.NameOf(saved).Contains("Lower") && !bench.NameOf(saved).Contains("Upper"));
    CHECK(bench.Watching().Names().Revision() > named && bench.GraphNameOf(saved) == "Moves");
}

// 하위 그래프의 노드는 그 그래프의 이름을 보인다.
TEST(EditorAnimation_PoseWatchNamesTheInnerGraph) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenMachine());
    const Guid state = bench.AddState("Running", {200, 0});
    REQUIRE(state != Guid{} && bench.DoubleClick(state) && bench.Settle());
    const Guid inner = bench.AddClipNode({-300, 0});
    REQUIRE(inner != Guid{} && bench.Toggle(inner));
    CHECK(bench.GraphNameOf(inner) == "Running");
}

} // namespace animation_graph_pose_watch_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
