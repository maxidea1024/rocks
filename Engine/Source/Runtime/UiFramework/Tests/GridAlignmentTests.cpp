#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>
#include <UiFramework/Layout/Grid.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Layout/UniformGrid.h>

namespace rocks::ui {

TEST(UiFramework_GridNudgeOffsetsContentWithoutChangingTrackSize) {
    SystemAllocator allocator;
    auto item = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    REQUIRE(item);
    REQUIRE(item.Value()->SetWidthOverride(10));
    REQUIRE(item.Value()->SetHeightOverride(6));

    Grid grid(allocator);
    REQUIRE(grid.SetColumnFill(0, 1));
    REQUIRE(grid.SetRowFill(0, 1));
    REQUIRE(grid.TryAddSlot(item.Value(), {.padding = {2, 4, 6, 8},
                                           .horizontal = StackAlignment::End,
                                           .vertical = StackAlignment::Center,
                                           .nudge = {-3, 1}}));
    REQUIRE(grid.Prepass(1));
    CHECK(grid.GetDesiredSize() == Vec2(18, 18));
    REQUIRE(grid.Arrange(Geometry::Root({64, 40}, {})));
    CHECK(item.Value()->GetGeometry().size == Vec2(10, 6));
    // 세로 가운데는 UE AlignChild 가운데: 여백 차이(앞 - 뒤)의 절반만큼 더 민다(LayoutUtils.h
    // 664행).
    CHECK(item.Value()->GetGeometry().layout.Apply({0, 0}) == Vec2(45, 16 + (4 - 8) / 2));
    auto other = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    REQUIRE(other && grid.TryAddSlot(other.Value(), {.layer = 1}));
    REQUIRE(!grid.SetSlot(*item.Value(), {.rowSpan = 0}));
    CHECK(grid.ChildAt(0) == item.Value().Get());
    REQUIRE(grid.SetSlot(*item.Value(), {.layer = 2}));
    CHECK(grid.ChildAt(0) == other.Value().Get());
    CHECK(grid.ChildAt(1) == item.Value().Get());
    CHECK(item.Value()->Parent() == &grid);
    REQUIRE(grid.RemoveChild(*item.Value()));

    UniformGrid uniform(allocator);
    REQUIRE(uniform.SetCellPadding({2, 4, 6, 8}));
    REQUIRE(uniform.TryAddSlot(item.Value(), 0, 1, StackAlignment::End, StackAlignment::Center));
    REQUIRE(uniform.Prepass(1));
    CHECK(uniform.GetDesiredSize() == Vec2(36, 18));
    REQUIRE(uniform.Arrange(Geometry::Root({128, 40}, {})));
    CHECK(item.Value()->GetGeometry().size == Vec2(10, 6));
    CHECK(item.Value()->GetGeometry().layout.Apply({0, 0}) == Vec2(112, 15 + (4 - 8) / 2));
}

namespace grid_alignment_tests_file {

// 실패하면 빈 포인터다(시험이 REQUIRE로 본다).
SharedPtr<SizeBox> MakeFixedBox(Allocator& allocator, float width, float height) {
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    if (!box || !box.Value()->SetWidthOverride(width) || !box.Value()->SetHeightOverride(height)) {
        return {};
    }

    return box.Value();
}

} // namespace grid_alignment_tests_file

// UE SGridPanel은 보이기와 관계없이 slot이 칸을 만든다(NotifySlotChanged). 접힌 자식만 있는 열도
// 비중이 있으면 공간을 받는다(UE 기준값 GridCollapsedColumn — 47.6절).
TEST(UiFramework_GridCollapsedSlotStillCountsColumn) {
    SystemAllocator allocator;
    auto first = grid_alignment_tests_file::MakeFixedBox(allocator, 30, 10);
    auto second = grid_alignment_tests_file::MakeFixedBox(allocator, 20, 10);
    auto gone = grid_alignment_tests_file::MakeFixedBox(allocator, 40, 40);
    REQUIRE(first && second && gone);
    gone->SetVisibility(Visibility::Collapsed);

    Grid grid(allocator);
    REQUIRE(grid.SetColumnFill(1, 1));
    REQUIRE(grid.SetColumnFill(2, 1));
    REQUIRE(grid.TryAddSlot(first, {.column = 0}));
    REQUIRE(grid.TryAddSlot(second, {.column = 1}));
    REQUIRE(grid.TryAddSlot(gone, {.column = 2, .row = 1}));
    REQUIRE(grid.Prepass(1));
    CHECK(grid.GetDesiredSize() == Vec2(50, 10));
    REQUIRE(grid.Arrange(Geometry::Root({200, 60}, {})));
    CHECK(second->GetGeometry().size == Vec2(85, 10));
    CHECK(second->GetGeometry().layout.Apply({0, 0}) == Vec2(30, 0));
}

// 공간이 모자라면 비중 칸은 음수 폭이 되어 뒤 칸이 앞으로 겹친다. 자식 크기만 0에서 자른다(UE
// CalculateStretchedCellSizes·AlignChild — 기준값 GridFillShort).
TEST(UiFramework_GridShortSpaceOverlapsFollowingTracks) {
    SystemAllocator allocator;
    auto big = grid_alignment_tests_file::MakeFixedBox(allocator, 120, 50);
    auto filled = grid_alignment_tests_file::MakeFixedBox(allocator, 10, 10);
    auto last = grid_alignment_tests_file::MakeFixedBox(allocator, 10, 10);
    REQUIRE(big && filled && last);

    Grid grid(allocator);
    REQUIRE(grid.SetColumnFill(1, 1));
    REQUIRE(grid.TryAddSlot(big, {.column = 0}));
    REQUIRE(grid.TryAddSlot(filled, {.column = 1}));
    REQUIRE(grid.TryAddSlot(last, {.column = 2, .horizontal = StackAlignment::Center}));
    REQUIRE(grid.Prepass(1));
    REQUIRE(grid.Arrange(Geometry::Root({100, 50}, {})));
    // 비중 열 폭 = 100 - 120 - 10 = -30.
    CHECK(filled->GetGeometry().size == Vec2(0, 50));
    CHECK(filled->GetGeometry().layout.Apply({0, 0}) == Vec2(120, 0));
    CHECK(last->GetGeometry().layout.Apply({0, 0}) == Vec2(90, 0));
}

// 칸 수와 같은 번호(끝 경계)의 비중은 보이지 않는 빈 칸처럼 몫을 가져가고, 그보다 큰 번호의 비중은
// 쓰지 않는다(UE SGridPanel 칸 배열은 끝 번호 + 1 — 기준값 GridFillEnd).
TEST(UiFramework_GridFillOnEndBoundaryTakesShare) {
    SystemAllocator allocator;
    auto first = grid_alignment_tests_file::MakeFixedBox(allocator, 30, 10);
    auto filled = grid_alignment_tests_file::MakeFixedBox(allocator, 20, 10);
    auto last = grid_alignment_tests_file::MakeFixedBox(allocator, 10, 10);
    REQUIRE(first && filled && last);

    Grid grid(allocator);
    REQUIRE(grid.SetColumnFill(1, 1));
    REQUIRE(grid.SetColumnFill(3, 1));
    REQUIRE(grid.SetColumnFill(6, 5));
    REQUIRE(grid.TryAddSlot(first, {.column = 0}));
    REQUIRE(grid.TryAddSlot(filled, {.column = 1}));
    REQUIRE(grid.TryAddSlot(last, {.column = 2}));
    REQUIRE(grid.Prepass(1));
    REQUIRE(grid.Arrange(Geometry::Root({200, 40}, {})));
    // 비중 열 폭 = (200 - 30 - 10) / 2 = 80. 나머지 80은 끝 경계가 가져간다.
    CHECK(filled->GetGeometry().size == Vec2(80, 10));
    CHECK(last->GetGeometry().layout.Apply({0, 0}) == Vec2(110, 0));
}

} // namespace rocks::ui
