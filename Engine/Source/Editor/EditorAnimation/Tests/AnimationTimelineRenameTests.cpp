#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Timeline/AnimationTimelineReveal.h"
#include "AnimationTimelineRowsTestBench.h"

// 타임라인에서 줄의 이름을 고치는 시험이다(Docs/Design/AnimationComposition 13.16.6·13.16.11절).
namespace animation_timeline_rename_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_timeline_rows_test_support;

// 줄의 번호다.
constexpr usize Combat = 1;
constexpr usize Speed = 2;

TEST(EditorAnimation_TimelineRenameByDoubleClick) {
    RenameBench bench;
    REQUIRE(bench.ready && bench.IsShown(Combat, "Combat"));
    REQUIRE(bench.screen.Click(bench.NameOf(Combat)));
    CHECK(!bench.Cell(Combat)->IsRenaming());
    REQUIRE(bench.DoubleClick(Combat) && bench.Type(Combat, "  Hits "));
    REQUIRE(bench.screen.Key(input::Key::Enter));
    CHECK(!bench.Cell(Combat)->IsRenaming() && bench.events.renames == 1);
    CHECK(bench.events.rows[1].name.View() == "Hits");
    REQUIRE(bench.Refresh());
    CHECK(bench.IsShown(Combat, "Hits"));

    // Esc와 고치지 않은 이름은 쓰지 않는다.
    REQUIRE(bench.DoubleClick(Combat) && bench.Type(Combat, "Other"));
    REQUIRE(bench.screen.Key(input::Key::Escape));
    CHECK(!bench.Cell(Combat)->IsRenaming() && bench.IsShown(Combat, "Hits"));
    REQUIRE(bench.DoubleClick(Combat) && bench.screen.Key(input::Key::Enter));
    CHECK(!bench.Cell(Combat)->IsRenaming() && bench.events.renames == 1);
}

// 받을 수 없는 이름은 Enter에 머물고, 초점을 잃으면 앞의 이름이다. 받을 수 있으면 쓴다.
TEST(EditorAnimation_TimelineRenameChecksTheName) {
    RenameBench bench;
    REQUIRE(bench.ready && bench.DoubleClick(Combat) && bench.Type(Combat, "  "));
    REQUIRE(bench.screen.Key(input::Key::Enter));
    CHECK(bench.Cell(Combat)->IsRenaming() && bench.events.renames == 0);
    REQUIRE(bench.screen.Click(bench.NameOf(Speed)));
    CHECK(!bench.Cell(Combat)->IsRenaming() && bench.events.renames == 0);
    CHECK(bench.IsShown(Combat, "Combat"));

    REQUIRE(bench.DoubleClick(Combat) && bench.Type(Combat, "Hits"));
    REQUIRE(bench.screen.Click(bench.NameOf(Speed)));
    CHECK(bench.events.renames == 1 && bench.events.rows[1].name.View() == "Hits");
}

// 고칠 수 없는 줄은 레이블이다.
TEST(EditorAnimation_TimelineRenameOnlyWhereAllowed) {
    RenameBench bench;
    REQUIRE(bench.ready && bench.DoubleClick(Combat));
    REQUIRE(bench.Cell(Combat)->IsRenaming());
    // 치는 동안 고칠 수 없게 되면 닫는다.
    bench.events.canRename = false;
    ++bench.events.revision;
    REQUIRE(bench.Refresh());
    CHECK(!bench.Cell(Combat)->IsRenaming() && bench.events.renames == 0);
    CHECK(bench.Cell(Combat)->NameLabel()->GetVisibility() == ui::Visibility::Visible);
    CHECK(bench.Cell(Combat)->NameEditor()->GetVisibility() == ui::Visibility::Collapsed);
    bench.view->RenameRow(bench.events.Row(2));
    REQUIRE(bench.Refresh());
    CHECK(!bench.Cell(Combat)->IsRenaming());
}

// 치는 동안 줄이 밀리면 칸이 그 줄을 따라가고, 줄이 없어지면 쓰지 않고 닫는다.
TEST(EditorAnimation_TimelineRenameFollowsTheRow) {
    RenameBench bench;
    REQUIRE(bench.ready && bench.DoubleClick(Speed) && bench.Type(Speed, "Pace"));
    REQUIRE(bench.events.Add(3, "Sounds"));
    REQUIRE(bench.Refresh());
    REQUIRE(bench.Cell(Speed + 1)->IsRenaming());
    CHECK(!bench.Cell(Speed)->IsRenaming() && bench.IsShown(Speed, "Sounds"));
    REQUIRE(bench.screen.Key(input::Key::Enter));
    CHECK(bench.curves.renames == 1 && bench.curves.rows[0].name.View() == "Pace");
    CHECK(bench.events.renames == 0);
    REQUIRE(bench.Refresh());

    REQUIRE(bench.DoubleClick(Speed + 1) && bench.Type(Speed + 1, "Gone"));
    REQUIRE(bench.curves.rows.TryRemoveAt(0));
    ++bench.curves.revision;
    REQUIRE(bench.Refresh());
    for (usize lane = 0; lane < bench.rows.LaneCount(); ++lane) {
        CHECK(!bench.Cell(lane)->IsRenaming());
    }

    CHECK(bench.curves.renames == 1 && bench.IsShown(Speed + 1, "Blend"));
}

// 마지막에 누른 줄을 기억하고, 트랙을 누르면 잊는다.
TEST(EditorAnimation_TimelineRenameThePressedRow) {
    RenameBench bench;
    REQUIRE(bench.ready);
    CHECK(!bench.view->CanRenamePressedRow());
    REQUIRE(bench.screen.Click(bench.NameOf(Speed)));
    CHECK(bench.view->PressedRow() == bench.curves.Row(1) && bench.view->CanRenamePressedRow());
    bench.view->RenameRow(bench.view->PressedRow());
    CHECK(!bench.Cell(Speed)->IsRenaming());
    REQUIRE(bench.Refresh());
    CHECK(bench.Cell(Speed)->IsRenaming());
    REQUIRE(bench.screen.Key(input::Key::Escape));

    const ui::Geometry& lanes = bench.view->Lanes().GetGeometry();
    REQUIRE(bench.screen.Click(lanes.render.Apply({lanes.size.x * 0.5f, lanes.size.y * 0.9f})));
    CHECK(bench.view->PressedRow() == ui::TrackItemId::None);
    CHECK(!bench.view->CanRenamePressedRow());
}

// 접은 줄의 이름을 고치면 펼쳐서 연다. 이름을 고치는 중에 놓아도 된다.
TEST(EditorAnimation_TimelineRenameShowsTheRow) {
    RenameBench bench;
    REQUIRE(bench.ready);
    bench.rows.SetCollapsed(Speed, true);
    REQUIRE(bench.Refresh());
    REQUIRE(bench.rows.LaneCount() == 3);
    bench.view->RenameRow(bench.curves.Row(3));
    REQUIRE(bench.Refresh());
    const auto lane = FindAnimationTimelineRow(bench.rows, bench.curves.Row(3));
    REQUIRE(lane && bench.Cell(*lane) != nullptr);
    CHECK(bench.Cell(*lane)->IsRenaming());
    bench.view->Release();
    CHECK(bench.curves.renames == 0 && bench.view->Rows()->CellCount() == 0);
}

} // namespace animation_timeline_rename_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
