#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphPoseWatchTestBench.h"

#include <Core/Math/Color.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <TestSupport/Test.h>
#include <ToolElements/Colors/ColorArea.h>
#include <ToolElements/Colors/ColorPicker.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>

// 그래프 창의 Pose Watch 탭이다(Docs/Design/AnimationGraph 28.5절): 줄과 차례, 새 줄 고르기, 눈,
// 색 고르기, 노드로 가기, 키와 메뉴, 찾기, 흐린 줄, 빈 글, 탭과 창을 닫은 뒤.
namespace animation_graph_pose_watch_panel_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using namespace rocks::editor::inspector_rows_test_support;

namespace {

constexpr StringView EmptyText =
    "Right-click a pose node in the graph and choose Toggle Pose Watch";
constexpr StringView NoMatchText = "No matching pose watches";

struct PanelBench : PoseWatchBench {
    // 클립 둘을 남겨 두고 탭을 연다. second는 재생을 시작한 뒤에 놓아 프로그램에 없다.
    bool OpenTwo() noexcept {
        if (!ready || !OpenClip()) {
            return false;
        }

        second = AddClipNode(SecondSpot);
        return !(second == Guid{}) && Toggle(clip) && Toggle(second) && OpenTab() && Step() &&
               Row(clip) != nullptr && Row(second) != nullptr;
    }

    bool ShowsEmpty(StringView text) noexcept {
        const ui::TextLabel& label = *Lines().EmptyLabel();
        return label.GetVisibility() != ui::Visibility::Collapsed &&
               ShowsAs(label.BoundText(), text);
    }

    bool HidesEmpty() noexcept {
        return Lines().EmptyLabel()->GetVisibility() == ui::Visibility::Collapsed;
    }

    // node의 색 고르기를 연다.
    ui::ColorPicker* OpenColor(Guid node) noexcept {
        AnimationGraphPoseWatchRow* const row = Row(node);
        return row != nullptr && row->Color()->Open() && Frame() ? row->Color()->Picker() : nullptr;
    }

    // 색상환의 한 점을 눌렀다 놓는다. shift만큼 가운데에서 옆이다.
    bool PickHue(ui::ColorPicker& picker, float shift) noexcept {
        const ui::Geometry& geometry = picker.ActiveArea()->GetGeometry();
        const Vec2 center = geometry.size * 0.5f;
        return screen.Click(geometry.render.Apply(center + Vec2{center.x * shift, 0})) && Frame();
    }

    bool DoubleClickRow(Guid node) noexcept {
        AnimationGraphPoseWatchRow* const row = Row(node);
        if (row == nullptr) {
            return false;
        }

        const Vec2 at = CenterOf(*row->NameLabel());
        return screen.Click(at) &&
               screen.Send(ui::PointerEventType::Down, at, input::MouseButton::Left, 2) &&
               screen.Up(at) && Settle();
    }

    Guid second{};
};

} // namespace

// --- 줄 ---

TEST(EditorAnimation_PoseWatchTabListsLastingOnes) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.OpenTab());
    CHECK(bench.Lines().RootCount() == 0 && bench.ShowsEmpty(EmptyText));
    CHECK(!bench.Panel().NeedsUpdate());

    REQUIRE(bench.Toggle(bench.clip) && bench.Step());
    CHECK(bench.Lists({bench.clip}) && bench.HidesEmpty() && bench.IsRowSelected(bench.clip));
    AnimationGraphPoseWatchRow* const row = bench.Row(bench.clip);
    REQUIRE(row != nullptr);
    CHECK(ShowsAs(row->NameLabel()->BoundText(), bench.NameOf(bench.clip)) &&
          !bench.NameOf(bench.clip).IsEmpty());
    CHECK(ShowsAs(row->GraphLabel()->BoundText(), "Moves"));
    CHECK((row->Color()->GetColor() == bench.Watched(bench.clip)->color));

    // 새로 켠 줄만 고른다. 이름이 같으면 뒤에 켠 것에 번호가 붙는다.
    bench.second = bench.AddClipNode(PoseWatchBench::SecondSpot);
    REQUIRE(bench.second != Guid{} && bench.Toggle(bench.second) && bench.Step());
    CHECK(bench.Lists({bench.clip, bench.second}));
    CHECK(bench.IsRowSelected(bench.second) && !bench.IsRowSelected(bench.clip));
    CHECK(bench.NameOf(bench.second).EndsWith(" (2)") &&
          !bench.NameOf(bench.clip).EndsWith(" (2)"));

    // 앞의 것을 껐다 켜면 번호도 줄도 바뀐다.
    REQUIRE(bench.Toggle(bench.clip) && bench.Step());
    CHECK(bench.Lists({bench.second}) && !bench.NameOf(bench.second).EndsWith(" (2)"));
    REQUIRE(bench.Toggle(bench.clip) && bench.Step());
    CHECK(bench.Lists({bench.second, bench.clip}) && bench.IsRowSelected(bench.clip));
}

// 고른 동안만 보는 것은 줄이 없고, 남게 하면 생긴다.
TEST(EditorAnimation_PoseWatchTabHidesTemporaryOnes) {
    PanelBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.OpenTab());
    REQUIRE(Press(bench.Panel().FollowSwitch()) && bench.Settle());
    CHECK(bench.preferences.WatchesSelectedNodes() &&
          bench.Panel().FollowSwitch()->GetState() == ui::CheckState::Checked);
    REQUIRE(bench.Select(bench.clip) && bench.Settle());
    CHECK(bench.IsTemporary(bench.clip) && bench.Lines().RootCount() == 0 &&
          bench.ShowsEmpty(EmptyText));
    REQUIRE(bench.ToggleSelected() && bench.Step());
    CHECK(bench.Lists({bench.clip}) && bench.IsRowSelected(bench.clip));

    // 켜진 채로 다시 뒤집으면 임시로 돌아간다. 끄면 사라진다.
    REQUIRE(bench.ToggleSelected() && bench.Step());
    CHECK(bench.IsTemporary(bench.clip) && bench.Lines().RootCount() == 0);
    REQUIRE(Press(bench.Panel().FollowSwitch()) && bench.Settle());
    CHECK(bench.Watched(bench.clip) == nullptr && !bench.preferences.WatchesSelectedNodes());
    CHECK(bench.Panel().FollowSwitch()->GetState() == ui::CheckState::Unchecked);
}

TEST(EditorAnimation_PoseWatchTabSearches) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo());
    REQUIRE(bench.Panel().Search()->SetText(" (2) ") && bench.Settle());
    CHECK(bench.Lists({bench.second}) && bench.Lines().SearchWords().Size() == 1);
    // 그래프의 이름도 본다. 대소문자는 가리지 않는다.
    REQUIRE(bench.Panel().Search()->SetText("mOVES") && bench.Settle());
    CHECK(bench.Lines().RootCount() == 2);
    REQUIRE(bench.Panel().Search()->SetText("nothing") && bench.Settle());
    CHECK(bench.Lines().RootCount() == 0 && bench.ShowsEmpty(NoMatchText));
    REQUIRE(bench.Panel().Search()->SetText("") && bench.Settle());
    CHECK(bench.Lines().RootCount() == 2 && bench.HidesEmpty());
}

// 탭을 열기 전에 켠 것은 고르지 않는다.
TEST(EditorAnimation_PoseWatchTabOpensWithoutASelection) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo());
    CHECK(!bench.Lines().HasSelection());
}

// 찾는 글에 걸러진 채로 켠 것은 글을 지워도 고르지 않는다. 사용자가 고른 줄이 남는다.
TEST(EditorAnimation_PoseWatchTabKeepsTheSelectionAfterSearching) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo() && bench.Toggle(bench.clip) && bench.Step());
    REQUIRE(bench.Lists({bench.second}) && bench.SelectOnlyRow(bench.second));
    REQUIRE(bench.Panel().Search()->SetText("nothing") && bench.Settle());
    REQUIRE(bench.Toggle(bench.clip) && bench.Step());
    CHECK(bench.Lines().RootCount() == 0);
    REQUIRE(bench.Panel().Search()->SetText("") && bench.Settle());
    CHECK(bench.Lines().RootCount() == 2 && !bench.IsRowSelected(bench.clip));
}

// --- 눈과 색 ---

TEST(EditorAnimation_PoseWatchTabEyeTogglesItsRow) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo() && bench.SelectOnlyRow(bench.clip) && bench.SelectRow(bench.second));
    const uint64 taken = bench.Watching().Poses().PoseRevision();
    REQUIRE(Press(bench.Row(bench.clip)->Eye()) && bench.Step());
    CHECK(!bench.Watched(bench.clip)->isVisible && bench.Watched(bench.second)->isVisible);
    // 숨겨도 자세는 계속 온다.
    CHECK(bench.Watching().Poses().PoseRevision() > taken);

    // 노드의 눈을 눌러도 바뀐다. 노드를 고르지는 않는다.
    REQUIRE(bench.ShowNode(bench.clip));
    const Optional<Box2<float>> mark = bench.Canvas().NodeMarkBounds(bench.clip);
    REQUIRE(mark);
    REQUIRE(bench.screen.Click(bench.Canvas().GetGeometry().render.Apply(mark->Center())) &&
            bench.Settle());
    CHECK(bench.Watched(bench.clip)->isVisible && !bench.Canvas().IsSelected(bench.clip));
}

TEST(EditorAnimation_PoseWatchTabPicksColors) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo());
    const LinearColor first = bench.Watched(bench.clip)->color;
    const LinearColor other = bench.Watched(bench.second)->color;
    ui::ColorPicker* picker = bench.OpenColor(bench.clip);
    REQUIRE(picker != nullptr && bench.PickHue(*picker, 0.5f));
    // 고르는 동안 바로 바뀐다. 취소하면 앞의 색이다.
    CHECK(!(bench.Watched(bench.clip)->color == first));
    CHECK(bench.Watched(bench.second)->color == other);
    picker->Cancel();
    REQUIRE(bench.Settle());
    CHECK(bench.Watched(bench.clip)->color == first && !bench.Row(bench.clip)->Color()->IsOpen());

    picker = bench.OpenColor(bench.clip);
    REQUIRE(picker != nullptr && bench.PickHue(*picker, -0.5f));
    const LinearColor chosen = bench.Watched(bench.clip)->color;
    picker->Ok();
    REQUIRE(bench.Settle());
    CHECK(!(chosen == first) && bench.Watched(bench.clip)->color == chosen);
    CHECK((bench.Row(bench.clip)->Color()->GetColor() == chosen));
}

// 색을 고르는 동안 지켜보기가 사라지면 고르기도 닫힌다.
TEST(EditorAnimation_PoseWatchTabClosesStaleColors) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo());
    const LinearColor other = bench.Watched(bench.second)->color;
    REQUIRE(bench.OpenColor(bench.clip) != nullptr);
    REQUIRE(bench.Toggle(bench.clip) && bench.Settle());
    CHECK(bench.Watched(bench.clip) == nullptr && bench.Lists({bench.second}));
    CHECK(bench.Watched(bench.second)->color == other);
    bool isOpen = false;
    ui::Element* const list = bench.Lines().List();
    for (uint32 number = 0;; ++number) {
        const ui::ColorPickerButton* const found = Part<ui::ColorPickerButton>(list, number);
        if (found == nullptr) {
            break;
        }

        isOpen = isOpen || found->IsOpen();
    }

    CHECK(!isOpen);
}

// --- 고른 줄 ---

TEST(EditorAnimation_PoseWatchTabGoesToTheNode) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo());
    const Guid main = bench.Canvas().Graph();
    bench.Canvas().ClearSelection();
    REQUIRE(bench.DoubleClickRow(bench.second));
    CHECK(bench.Canvas().IsSelected(bench.second) && !bench.Canvas().IsSelected(bench.clip));

    // 다른 그래프를 보는 동안이면 그 그래프를 연다.
    const Guid machine = bench.Add("State Machine", {-900, 0});
    REQUIRE(machine != Guid{} && bench.DoubleClick(machine) && bench.Settle());
    REQUIRE(bench.Canvas().Graph() != main && bench.SelectOnlyRow(bench.clip) &&
            bench.PressKey(input::Key::Enter));
    CHECK(bench.Canvas().Graph() == main && bench.Canvas().IsSelected(bench.clip));
}

TEST(EditorAnimation_PoseWatchTabKeys) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo() && bench.SelectOnlyRow(bench.clip) && bench.SelectRow(bench.second));
    // 하나라도 숨었으면 모두 보인다.
    bench.Watching().SetVisible(bench.second, false);
    REQUIRE(bench.PressKey(input::Key::Space));
    CHECK(bench.Watched(bench.clip)->isVisible && bench.Watched(bench.second)->isVisible);
    REQUIRE(bench.PressKey(input::Key::Space));
    CHECK(!bench.Watched(bench.clip)->isVisible && !bench.Watched(bench.second)->isVisible);

    const usize nodes = bench.NodeCount();
    const usize undos = bench.UndoCount();
    REQUIRE(bench.SelectOnlyRow(bench.clip) && bench.PressKey(input::Key::Backspace));
    CHECK(bench.Lists({bench.second}));
    REQUIRE(bench.SelectOnlyRow(bench.second) && bench.PressKey(input::Key::Delete));
    CHECK(bench.Watches().Items().IsEmpty() && bench.ShowsEmpty(EmptyText));
    // 노드도 실행 취소도 그대로다.
    CHECK(bench.NodeCount() == nodes && bench.UndoCount() == undos);
    // 고른 줄이 없으면 할 일이 없다.
    CHECK(!bench.Lines().HasSelection());
    bench.Lines().GoToSelected();
    bench.Lines().ToggleSelectedVisible();
    bench.Lines().DeleteSelected();
}

TEST(EditorAnimation_PoseWatchTabDeletesSeveral) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo() && bench.SelectOnlyRow(bench.clip) && bench.SelectRow(bench.second));
    REQUIRE(bench.PressKey(input::Key::Delete));
    CHECK(bench.Watches().Items().IsEmpty() && bench.Lines().RootCount() == 0);
    // 지운 것은 실행 취소로 돌아오지 않는다.
    REQUIRE(bench.Undo());
    CHECK(bench.Watches().Items().IsEmpty());
}

// 오른쪽을 누르면 그 줄을 고르고 메뉴를 연다. 고른 줄 위면 여럿이 그대로다.
TEST(EditorAnimation_PoseWatchTabContextMenu) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo() && bench.SelectOnlyRow(bench.clip));
    const auto openMenu = [&bench](Guid node) noexcept {
        return bench.screen.Click(PanelBench::CenterOf(*bench.Row(node)->NameLabel()),
                                  input::MouseButton::Right) &&
               bench.Frame() && bench.Lines().ContextMenu()->IsOpen();
    };
    REQUIRE(openMenu(bench.second));
    CHECK(bench.IsRowSelected(bench.second) && !bench.IsRowSelected(bench.clip));
    ui::Element* const menu = bench.Lines().ContextMenu()->MenuContent();
    CHECK(HasText(menu, "Go to Node") && HasText(menu, "Hide") &&
          HasText(menu, "Delete Pose Watch") && !HasText(menu, "Show"));
    bench.Lines().ContextMenu()->Close();

    REQUIRE(bench.SelectRow(bench.clip));
    bench.Watching().SetVisible(bench.clip, false);
    REQUIRE(bench.Settle() && openMenu(bench.clip));
    CHECK(bench.IsRowSelected(bench.second) && bench.IsRowSelected(bench.clip));
    CHECK(HasText(bench.Lines().ContextMenu()->MenuContent(), "Show"));
    bench.Lines().ContextMenu()->Close();
}

// --- 자세가 없는 줄 ---

TEST(EditorAnimation_PoseWatchTabSaysWhyItIsDim) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo());
    const ui::ColorRef shown{ui::ColorSource::Foreground};
    const ui::ColorRef dim{ui::ColorSource::SubduedForeground};
    CHECK(bench.Row(bench.clip)->NameLabel()->GetColor() == shown &&
          !bench.Row(bench.clip)->HasToolTip());
    // 도는 판에 없는 노드다.
    CHECK(bench.Row(bench.second)->NameLabel()->GetColor() == dim);
    CHECK(TipShows(bench.Row(bench.second),
                   "This pose watch is disabled because it is not being evaluated"));

    // 창이 모르는 판이다.
    PlayedGraphSpec spec;
    REQUIRE(bench.LoadGraph(spec) && bench.Step() && bench.Step());
    CHECK(bench.Row(bench.clip)->NameLabel()->GetColor() == dim);
    CHECK(TipShows(bench.Row(bench.clip), "The character does not play this version of the graph"));

    bench.Control().ChooseTarget(AnimationGraphLiveTargetKind::None);
    REQUIRE(bench.Step());
    CHECK(TipShows(bench.Row(bench.clip), "No debug target is selected"));
}

// --- 닫은 뒤 ---

TEST(EditorAnimation_PoseWatchTabKeepsWatchesWhenClosed) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo());
    REQUIRE(bench.content.docks->CloseTab(AnimationGraphEditorPoseWatchTab) && bench.Step());
    CHECK(bench.Watches().Items().Size() == 2);
    CHECK(bench.StateOf(bench.clip) == AnimationGraphPoseWatchState::Captured);
    bench.Watching().SetVisible(bench.clip, false);
    REQUIRE(bench.Toggle(bench.second) && bench.OpenTab());
    CHECK(bench.Lists({bench.clip}) && !bench.Watched(bench.clip)->isVisible);
}

// 탭이나 메뉴가 요소를 더 쥐고 있을 때 늦게 온 입력이다.
TEST(EditorAnimation_PoseWatchTabAfterTheWindowCloses) {
    PanelBench bench;
    REQUIRE(bench.OpenTwo());
    const SharedPtr<AnimationGraphWindow> window = bench.graphWindow;
    AnimationGraphPoseWatchPanel& panel = *window->PoseWatch();
    AnimationGraphPoseWatchRow& line = *bench.Row(bench.clip);
    const SharedPtr<ui::Element> row = bench.Lines().List()->FindChild(&line);
    REQUIRE(row);
    bench.CloseContent();
    CHECK(window->Watching()->Watches().Items().IsEmpty() && panel.List()->RootCount() == 0);
    CHECK(!panel.NeedsUpdate() && !window->Watching()->NeedsUpdate());
    (void)Press(line.Eye());
    (void)Press(panel.FollowSwitch());
    line.CloseStaleColor();
    panel.List()->GoToSelected();
    panel.List()->ToggleSelectedVisible();
    panel.List()->DeleteSelected();
    panel.Update();
    window->Watching()->ToggleSelected();
    window->Watching()->Update();
    CHECK(!window->Watching()->CanToggleSelected() && !window->Watching()->FollowsSelection());
    CHECK(window->Watching()->Watches().Items().IsEmpty() &&
          !bench.preferences.WatchesSelectedNodes());
}

} // namespace animation_graph_pose_watch_panel_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
