#include "AnimationBlendDetailsTestBench.h"

#include <Platform/PlatformMath.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>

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
             .mixed = Delegate<bool()>::CreateLambda([this]() noexcept { return isMixed; }),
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

    // 끄는 동안에도 쓰는 숫자 칸이다.
    bool MakeLiveNumber() noexcept {
        auto made = cells.MakeNumber(
            allocator, ui,
            {.read =
                 Delegate<Optional<double>()>::CreateLambda([this]() noexcept { return number; }),
             .write = Delegate<void(double)>::CreateLambda([this](double value) noexcept {
                 ++writes;
                 number = value;
             }),
             .isLive = true,
             .drag = Delegate<void(AnimationCellDrag)>::CreateLambda(
                 [this](AnimationCellDrag step) noexcept { OnDrag(step); })});
        return made && Place(made.Value());
    }

    // 축이 셋인 칸이다.
    bool MakeVector() noexcept {
        auto made = cells.MakeVector(
            allocator, ui,
            {.componentCount = AxisCount,
             .read = Delegate<Optional<double>(uint32)>::CreateLambda(
                 [this](uint32 axis) noexcept { return axes[axis]; }),
             .write = Delegate<void(uint32, double)>::CreateLambda(
                 [this](uint32 axis, double value) noexcept {
                     ++writes;
                     axes[axis] = value;
                 }),
             .enabled = Delegate<bool()>::CreateLambda([this]() noexcept { return isEnabled; }),
             .drag = Delegate<void(AnimationCellDrag)>::CreateLambda(
                 [this](AnimationCellDrag step) noexcept { OnDrag(step); })});
        return made && Place(made.Value());
    }

    void OnDrag(AnimationCellDrag step) noexcept {
        began += step == AnimationCellDrag::Began ? 1 : 0;
        ended += step == AnimationCellDrag::Ended ? 1 : 0;
        canceled += step == AnimationCellDrag::Canceled ? 1 : 0;
        writesAtEnd = writes;
    }

    Vec2 SpinCenter(uint32 index = 0) noexcept {
        const ui::Geometry& geometry =
            Part<ui::NumericEntryBox>(cell, index)->Spin()->GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    // 눌러 끌기를 시작하고 distance만큼 간다. 놓지 않는다. 처음 5px은 값을 바꾸지 않는다.
    bool StartDrag(Vec2 at, float distance) noexcept {
        constexpr float DragStart = 8.0f;
        return Down(at) && MoveTo(at + Vec2{DragStart, 0}) &&
               MoveTo(at + Vec2{DragStart + distance, 0});
    }

    // 초점을 잃으면 친 글을 확정한다.
    bool Leave() noexcept {
        return app.SetFocus(0, SharedPtr<ui::Element>{}) && Paint();
    }

    AnimationCells cells;
    InspectorRowUi ui;
    SharedPtr<ui::Element> cell;
    Optional<double> number{2.0};
    static constexpr uint32 AxisCount = 3;
    Optional<double> axes[AxisCount] = {1.0, 2.0, 3.0};
    int32 writes = 0;
    int32 began = 0;
    int32 ended = 0;
    int32 canceled = 0;
    // 마지막 끌기 알림이 왔을 때까지 쓴 횟수다.
    int32 writesAtEnd = 0;
    bool accepts = true;
    bool isEnabled = true;
    bool isMixed = false;

    // 값이 없는 숫자 칸을 눌러 text를 친다. 확정하지 않는다.
    bool TypeOver(StringView text) noexcept {
        const ui::Geometry& geometry = Part<ui::NumericEntryBox>(cell)->GetGeometry();
        if (!Click(geometry.render.Apply(geometry.size * 0.5f)) || !Key(input::Key::LeftControl) ||
            !Key(input::Key::A) || !Key(input::Key::A, false) ||
            !Key(input::Key::LeftControl, false)) {
            return false;
        }

        for (usize i = 0; i < text.ByteCount(); ++i) {
            if (!app.RouteKey(0, input::InputEvent::Text(static_cast<uint8>(text.Data()[i])))) {
                return false;
            }
        }

        return Paint();
    }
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

// 고른 것들의 값이 다르면 비어 있어도 고칠 수 있다. 친 것만 쓴다.
TEST(EditorAnimation_CellsNumberShowsMixedValues) {
    CellsBench bench;
    bench.number.Reset();
    bench.isMixed = true;
    REQUIRE(bench.MakeNumber());
    ui::NumericEntryBox* const box = Part<ui::NumericEntryBox>(bench.cell);
    CHECK(!box->Value() && box->IsEnabled());
    // 치지 않고 지나가면 쓰지 않는다.
    REQUIRE(bench.TypeOver("") && bench.Leave());
    CHECK(bench.writes == 0);
    // 초점을 잃는 확정도 친 것이면 쓴다.
    REQUIRE(bench.TypeOver("5") && bench.Leave());
    CHECK(bench.writes == 1 && bench.number == Optional<double>(5.0));
    CHECK(Number(bench.cell.Get()) == Optional<double>(5.0));

    // 수를 보이다가 섞이면, 칸을 떠나며 오는 앞의 수는 쓰지 않는다.
    REQUIRE(bench.Type("7"));
    bench.number.Reset();
    bench.cells.Refresh();
    REQUIRE(bench.Leave());
    CHECK(bench.writes == 1 && !box->Value() && box->IsEnabled());
    bench.isMixed = false;
    bench.cells.Refresh();
    CHECK(!box->IsEnabled());
}

// 바로 쓰는 칸은 끄는 동안 쓰고, 취소하면 끌기 전의 값을 쓴 뒤에 취소를 알린다.
TEST(EditorAnimation_BlendCellsLiveNumberDrags) {
    constexpr float Distance = 40.0f;
    CellsBench bench;
    REQUIRE(bench.MakeLiveNumber());
    const Vec2 at = bench.SpinCenter();
    REQUIRE(bench.StartDrag(at, Distance));
    CHECK(bench.began == 1 && bench.writes > 0 && *bench.number > 2.0);
    // 끄는 중에 맞춰도 끌던 값이 남는다.
    const double dragged = *bench.number;
    bench.cells.Refresh();
    CHECK(Number(bench.cell.Get()) == Optional<double>(dragged));
    REQUIRE(bench.Send(ui::PointerEventType::Cancel, at));
    CHECK(bench.number == Optional<double>(2.0) && bench.canceled == 1 && bench.ended == 0);
    CHECK(bench.writesAtEnd == bench.writes);
    CHECK(Number(bench.cell.Get()) == Optional<double>(2.0));

    // 놓으면 끝을 알리고 값이 남는다. 앞의 취소는 다음 끌기에 남지 않는다.
    REQUIRE(bench.StartDrag(at, Distance) && bench.Up(at + Vec2{Distance, 0}));
    CHECK(bench.began == 2 && bench.ended == 1 && bench.canceled == 1);
    CHECK(*bench.number > 2.0 && Number(bench.cell.Get()) == bench.number);
}

// 보통 숫자 칸은 놓을 때 한 번 쓴다.
TEST(EditorAnimation_BlendCellsNumberDragWritesOnce) {
    constexpr float Distance = 40.0f;
    CellsBench bench;
    REQUIRE(bench.MakeNumber());
    const Vec2 at = bench.SpinCenter();
    REQUIRE(bench.StartDrag(at, Distance));
    CHECK(bench.writes == 0 && bench.number == Optional<double>(2.0));
    REQUIRE(bench.Up(at + Vec2{Distance, 0}));
    CHECK(bench.writes == 1 && *bench.number > 2.0);
}

TEST(EditorAnimation_BlendCellsVector) {
    CellsBench bench;
    REQUIRE(bench.MakeVector());
    ui::Element* const cell = bench.cell.Get();
    CHECK(Number(cell, 0) == Optional<double>(1.0) && Number(cell, 2) == Optional<double>(3.0));
    REQUIRE(Enter(cell, 7.5, 1));
    CHECK(bench.writes == 1 && bench.axes[1] == Optional<double>(7.5));
    CHECK(bench.axes[0] == Optional<double>(1.0) && bench.axes[2] == Optional<double>(3.0));
    REQUIRE(Enter(cell, 7.5, 1));
    CHECK(bench.writes == 1);

    // 밖에서 바뀐 축만 따라간다.
    bench.axes[2] = -4.0;
    bench.cells.Refresh();
    CHECK(Number(cell, 1) == Optional<double>(7.5) && Number(cell, 2) == Optional<double>(-4.0));
    // 모르는 축은 비고, 모두 모르면 꺼진다.
    bench.axes[0].Reset();
    bench.cells.Refresh();
    CHECK(!Number(cell, 0) && cell->IsEnabled());
    bench.axes[1].Reset();
    bench.axes[2].Reset();
    bench.cells.Refresh();
    CHECK(!cell->IsEnabled() && bench.writes == 1);
}

// 벡터 칸은 정수로 붙지 않고, 끄는 축만 쓴다.
TEST(EditorAnimation_BlendCellsVectorDrags) {
    constexpr float ShortDistance = 3.0f;
    CellsBench bench;
    REQUIRE(bench.MakeVector());
    const Vec2 at = bench.SpinCenter(1);
    REQUIRE(bench.StartDrag(at, ShortDistance));
    CHECK(bench.began == 1 && bench.writes > 0);
    const double moved = *bench.axes[1];
    CHECK(moved > 2.0 && moved != static_cast<double>(static_cast<int64>(moved)));
    CHECK(bench.axes[0] == Optional<double>(1.0) && bench.axes[2] == Optional<double>(3.0));
    REQUIRE(bench.Send(ui::PointerEventType::Cancel, at));
    CHECK(bench.axes[1] == Optional<double>(2.0) && bench.canceled == 1 && bench.ended == 0);
    CHECK(bench.writesAtEnd == bench.writes);
    REQUIRE(bench.StartDrag(at, ShortDistance) && bench.Up(at + Vec2{ShortDistance, 0}));
    CHECK(*bench.axes[1] > 2.0 && bench.ended == 1 && bench.canceled == 1);
}

TEST(EditorAnimation_BlendCellsTextBox) {
    using ui::AccessibleAction;
    CellsBench bench;
    String text(bench.allocator);
    REQUIRE(text.TryAssign("Walk"));
    bool accepts = true;
    auto made = bench.cells.MakeTextBox(
        bench.allocator, bench.ui,
        {.read = Delegate<Result<void>(String&)>::CreateLambda(
             [&text](String& out) noexcept { return out.TryAssign(text.View()); }),
         .write = Delegate<void(StringView)>::CreateLambda([&](StringView typed) noexcept {
             ++bench.writes;
             CHECK(!accepts || text.TryAssign(typed));
         }),
         .enabled =
             Delegate<bool()>::CreateLambda([&bench]() noexcept { return bench.isEnabled; })});
    REQUIRE(made && bench.Place(made.Value()));
    ui::EditableTextBox* const box = Part<ui::EditableTextBox>(made.Value());
    REQUIRE(box != nullptr);
    ui::EditableText& editor = box->Editor();
    CHECK(editor.GetText() == "Walk");
    REQUIRE(editor.PerformAccessibleAction(AccessibleAction::SetText, {.text = "Run"}));
    CHECK(text.View() == "Run" && bench.writes == 1);
    // 받지 않은 글은 앞의 글로 돌아간다.
    accepts = false;
    REQUIRE(editor.PerformAccessibleAction(AccessibleAction::SetText, {.text = "Jump"}));
    CHECK(editor.GetText() == "Run" && bench.writes == 2);

    // 고치지 않고 떠나면 그 사이 밖에서 바뀐 글을 되쓰지 않는다.
    accepts = true;
    REQUIRE(bench.app.SetFocus(0, editor) && text.TryAssign("Idle"));
    bench.cells.Refresh();
    CHECK(editor.GetText() == "Idle");
    REQUIRE(bench.Leave());
    CHECK(text.View() == "Idle" && bench.writes == 2);

    // 고치던 글은 덮지 않고, Esc는 지금 글로 돌아간다.
    REQUIRE(bench.app.SetFocus(0, editor));
    REQUIRE(editor.PerformAccessibleAction(AccessibleAction::SetText, {.text = "Crouch"}));
    REQUIRE(text.TryAssign("Stand"));
    bench.cells.Refresh();
    CHECK(editor.GetText() == "Crouch");
    REQUIRE(bench.Key(input::Key::Escape) && bench.Paint());
    CHECK(editor.GetText() == "Stand" && bench.writes == 2);

    bench.isEnabled = false;
    bench.cells.Refresh();
    CHECK(!box->IsEnabled());
}

// 섞인 글 칸은 비어 있고 힌트를 보인다. 친 것만 쓴다.
TEST(EditorAnimation_CellsTextBoxShowsMixedValues) {
    using ui::AccessibleAction;
    CellsBench bench;
    String text(bench.allocator);
    REQUIRE(text.TryAssign("Walk"));
    bench.isMixed = true;
    auto made = bench.cells.MakeTextBox(
        bench.allocator, bench.ui,
        {.read = Delegate<Result<void>(String&)>::CreateLambda(
             [&text](String& out) noexcept { return out.TryAssign(text.View()); }),
         .mixed = Delegate<bool()>::CreateLambda([&bench]() noexcept { return bench.isMixed; }),
         .write = Delegate<void(StringView)>::CreateLambda([&](StringView typed) noexcept {
             ++bench.writes;
             bench.isMixed = false;
             CHECK(text.TryAssign(typed));
         })});
    REQUIRE(made && bench.Place(made.Value()));
    ui::EditableText& editor = Part<ui::EditableTextBox>(made.Value())->Editor();
    CHECK(editor.GetText().IsEmpty() && ShowsAs(editor.HintText(), "Multiple Values"));
    // 치지 않고 지나가면 쓰지 않는다.
    REQUIRE(bench.app.SetFocus(0, editor) && bench.Leave());
    CHECK(bench.writes == 0);
    REQUIRE(editor.PerformAccessibleAction(AccessibleAction::SetText, {.text = "Run"}));
    CHECK(bench.writes == 1 && text.View() == "Run" && editor.GetText() == "Run");
    CHECK(editor.HintText().IsEmpty());

    // 보이다가 섞이면 비운다. 앞의 글은 쓰지 않는다.
    bench.isMixed = true;
    bench.cells.Refresh();
    CHECK(editor.GetText().IsEmpty() && ShowsAs(editor.HintText(), "Multiple Values"));
    REQUIRE(bench.app.SetFocus(0, editor) && bench.Leave());
    CHECK(bench.writes == 1);
}

// 섞인 체크 칸을 누르면 켠다.
TEST(EditorAnimation_CellsCheckShowsMixedValues) {
    CellsBench bench;
    Optional<bool> isOn;
    auto made = bench.cells.MakeCheck(
        bench.allocator, bench.ui,
        {.read = Delegate<Optional<bool>()>::CreateLambda([&isOn]() noexcept { return isOn; }),
         .mixed = Delegate<bool()>::CreateLambda([&isOn]() noexcept { return !isOn; }),
         .write = Delegate<void(bool)>::CreateLambda([&](bool value) noexcept {
             ++bench.writes;
             isOn = value;
         })});
    REQUIRE(made && bench.Place(made.Value()));
    ui::CheckBox* const box = Part<ui::CheckBox>(made.Value());
    REQUIRE(box != nullptr && box->IsEnabled());
    CHECK(box->GetState() == ui::CheckState::Indeterminate);
    REQUIRE(Press(box));
    CHECK(bench.writes == 1 && isOn == Optional<bool>(false));
    CHECK(box->GetState() == ui::CheckState::Unchecked);
    isOn.Reset();
    bench.cells.Refresh();
    CHECK(box->GetState() == ui::CheckState::Indeterminate && bench.writes == 1);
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
