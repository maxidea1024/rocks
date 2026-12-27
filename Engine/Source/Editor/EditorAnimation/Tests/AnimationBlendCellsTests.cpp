#include "AnimationBlendDetailsTestBench.h"

#include <Platform/PlatformMath.h>

// 블렌드의 값을 보이고 고치는 칸이다(Docs/Design/AnimationBlend 10.6.2절).
namespace rocks::editor::animation_blend_cells_tests {

using namespace animation_blend_details_test_support;

struct CellsBench : GridBenchBase {
    CellsBench() noexcept : cells(allocator) {
        ui = {.shaper = MakeShaper(), .fontSize = ui::SmallFontSize};
    }

    // 숫자 칸 하나를 화면에 놓는다.
    bool MakeNumber(bool isInteger = false) noexcept {
        auto made = cells.MakeNumber(
            allocator, ui,
            {.read =
                 Delegate<Optional<double>()>::CreateLambda([this]() noexcept { return number; }),
             .write = Delegate<void(double)>::CreateLambda([this](double value) noexcept {
                 ++writes;
                 number = accepts ? Optional<double>(value) : number;
             }),
             .enabled = Delegate<bool()>::CreateLambda([this]() noexcept { return isEnabled; }),
             .isInteger = isInteger});
        return made && Place(made.Value());
    }

    bool Place(const SharedPtr<ui::Element>& made) noexcept {
        cell = made;
        return SetRoot(cell);
    }

    // 칸을 눌러 text를 친다. 확정하지 않는다.
    bool Type(StringView text) noexcept {
        ui::SpinBox* const spin = Part<ui::NumericEntryBox>(cell)->Spin();
        const ui::Geometry& geometry = spin->GetGeometry();
        if (!Click(geometry.render.Apply(geometry.size * 0.5f)) || !spin->IsEditing()) {
            return false;
        }

        for (usize i = 0; i < text.ByteCount(); ++i) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])))) {
                return false;
            }
        }

        return Paint();
    }

    // 초점을 잃으면 친 글을 확정한다.
    bool Leave() noexcept {
        return app.SetFocus(0, SharedPtr<ui::Element>{}) && Paint();
    }

    AnimationBlendCells cells;
    InspectorRowUi ui;
    SharedPtr<ui::Element> cell;
    Optional<double> number{2.0};
    int32 writes = 0;
    bool accepts = true;
    bool isEnabled = true;
};

TEST(EditorAnimation_BlendCellsNumberFollowsTheValue) {
    CellsBench bench;
    REQUIRE(bench.MakeNumber());
    ui::Element* const cell = bench.cell.Get();
    CHECK(Number(cell) == Optional<double>(2.0));
    REQUIRE(Enter(cell, 3.5));
    CHECK(bench.writes == 1 && bench.number == Optional<double>(3.5));
    // 같은 값은 쓰지 않는다.
    REQUIRE(Enter(cell, 3.5));
    CHECK(bench.writes == 1);
    // 받지 않은 값은 앞의 값으로 돌아간다.
    bench.accepts = false;
    REQUIRE(Enter(cell, 0.0));
    CHECK(bench.writes == 2 && Number(cell) == Optional<double>(3.5));

    bench.number = 8.0;
    CHECK(Number(cell) == Optional<double>(3.5));
    bench.cells.Refresh();
    CHECK(Number(cell) == Optional<double>(8.0));
    // 없는 값이면 비고 꺼진다. 보일 수 없는 수는 고칠 수 있다.
    bench.number.Reset();
    bench.cells.Refresh();
    CHECK(!Number(cell) && !Part<ui::NumericEntryBox>(cell)->IsEnabled());
    bench.number = platform::PlatformMath::QuietNaN<double>();
    bench.cells.Refresh();
    CHECK(!Number(cell) && Part<ui::NumericEntryBox>(cell)->IsEnabled());
    bench.isEnabled = false;
    bench.cells.Refresh();
    CHECK(!Part<ui::NumericEntryBox>(cell)->IsEnabled());
}

// 범위를 주지 않은 칸은 화살표로 바꿔도 숫자 칸의 처음 범위(0–100)로 잘리지 않는다.
TEST(EditorAnimation_BlendCellsNumberHasNoRange) {
    CellsBench bench;
    bench.number = 600.0;
    REQUIRE(bench.MakeNumber() && bench.Type(""));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Up)));
    CHECK(bench.number == Optional<double>(601.0));
    bench.number = -180.0;
    bench.cells.Refresh();
    REQUIRE(bench.Type(""));
    REQUIRE(bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)));
    CHECK(bench.number == Optional<double>(-181.0));
}

TEST(EditorAnimation_BlendCellsNumberKeepsTypedText) {
    CellsBench bench;
    REQUIRE(bench.MakeNumber() && bench.Type("7"));
    // 에셋의 값이 그대로면 치던 글을 지킨다.
    bench.cells.Refresh();
    REQUIRE(bench.Leave());
    CHECK(bench.writes == 1 && bench.number == Optional<double>(7.0));
    // 밖에서 바뀌면 치던 글을 버린다.
    REQUIRE(bench.Type("9"));
    bench.number = 4.0;
    bench.cells.Refresh();
    REQUIRE(bench.Leave());
    CHECK(bench.writes == 1 && Number(bench.cell.Get()) == Optional<double>(4.0));
    // 보일 수 없는 값으로 바뀌어도 앞에 보이던 수를 쓰지 않는다.
    REQUIRE(bench.Type("5"));
    bench.number = platform::PlatformMath::QuietNaN<double>();
    bench.cells.Refresh();
    REQUIRE(bench.Leave());
    CHECK(bench.writes == 1);
}

TEST(EditorAnimation_BlendCellsCheckAndChoice) {
    CellsBench bench;
    bool isOn = false;
    bool accepts = true;
    auto check = bench.cells.MakeCheck(
        bench.allocator, bench.ui,
        {.read = Delegate<Optional<bool>()>::CreateLambda(
             [&isOn]() noexcept { return Optional<bool>(isOn); }),
         .write = Delegate<void(bool)>::CreateLambda([&](bool value) noexcept {
             ++bench.writes;
             isOn = accepts ? value : isOn;
         })});
    REQUIRE(check && bench.Place(check.Value()));
    ui::Element* const box = check.Value().Get();
    REQUIRE(Press(Part<ui::CheckBox>(box)));
    CHECK(isOn && IsChecked(box) && bench.writes == 1);
    accepts = false;
    REQUIRE(Press(Part<ui::CheckBox>(box)));
    CHECK(isOn && IsChecked(box) && bench.writes == 2);
    isOn = false;
    bench.cells.Refresh();
    CHECK(!IsChecked(box) && bench.writes == 2);

    uint32 choice = 1;
    const Text options[] = {Text::FromValue("One"), Text::FromValue("Two"),
                            Text::FromValue("Three")};
    bench.writes = 0;
    auto combo = bench.cells.MakeChoice(
        bench.allocator, bench.ui,
        {.options = options,
         .read = Delegate<Optional<uint32>()>::CreateLambda(
             [&choice]() noexcept { return Optional<uint32>(choice); }),
         .write = Delegate<void(uint32)>::CreateLambda([&](uint32 value) noexcept {
             ++bench.writes;
             choice = accepts ? value : choice;
         })});
    REQUIRE(combo && bench.Place(combo.Value()));
    ui::TextComboBox* const list = Part<ui::TextComboBox>(combo.Value());
    REQUIRE(list != nullptr && list->SelectedIndex() == 1 && bench.writes == 0);
    // 거절하면 앞의 것으로 돌아가고, 받으면 바뀐다.
    REQUIRE(list->Select(2));
    CHECK(list->SelectedIndex() == 1 && bench.writes == 1);
    accepts = true;
    REQUIRE(list->Select(2));
    CHECK(choice == 2 && bench.writes == 2);
    // 밖에서 바뀐 것을 맞추는 것은 사용자가 고른 것이 아니다.
    choice = 0;
    bench.cells.Refresh();
    CHECK(list->SelectedIndex() == 0 && bench.writes == 2);
}

TEST(EditorAnimation_BlendCellsButtonAndText) {
    CellsBench bench;
    int32 runs = 0;
    Text title = Text::FromValue("Before");
    auto button = bench.cells.MakeButton(
        bench.allocator, bench.ui,
        {.text = Delegate<Text()>::CreateLambda([&title]() noexcept { return title.Clone(); }),
         .toolTip = Delegate<Text()>::CreateLambda([&title]() noexcept { return title.Clone(); }),
         .enabled = Delegate<bool()>::CreateLambda([&bench]() noexcept { return bench.isEnabled; }),
         .run = Delegate<void()>::CreateLambda([&runs]() noexcept { ++runs; })});
    REQUIRE(button && bench.Place(button.Value()));
    ui::Button* const shown = Part<ui::Button>(button.Value());
    CHECK(HasText(shown, "Before") && Press(shown) && runs == 1);
    // 글과 켜짐은 Refresh에서, 툴팁은 열 때 다시 묻는다.
    title = Text::FromValue("After");
    bench.isEnabled = false;
    CHECK(HasText(shown, "Before") && TipShows(shown, "After"));
    // 아직 켜져 보여도 꺼진 일은 하지 않는다.
    CHECK(Press(shown) && runs == 1);
    bench.cells.Refresh();
    CHECK(HasText(shown, "After") && !shown->IsEnabled());
}

TEST(EditorAnimation_BlendCellsClearedCellsDoNothing) {
    CellsBench bench;
    REQUIRE(bench.MakeNumber());
    ui::Element* const cell = bench.cell.Get();
    bench.cells.Clear();
    REQUIRE(Enter(cell, 6.0));
    bench.number = 9.0;
    bench.cells.Refresh();
    CHECK(bench.writes == 0 && Number(cell) == Optional<double>(6.0));
}

} // namespace rocks::editor::animation_blend_cells_tests
