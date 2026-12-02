#include <TestSupport/Test.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <ToolElements/ToolBars/ToolBarButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Tests/BasicsBench.h>

// 툴바 시험이다(Docs/Design/UiToolkit 32.4절 — UE FToolBarBuilder·SToolBarButtonBlock): 블록 구성과
// 구분선 규칙, 명령 버튼 실행·활성·툴팁 단축키, 토글 묶음, 넘침 메뉴, ↑·↓ 블록 이동, 접근성.

namespace rocks::ui {

namespace {

constexpr Guid SaveId{0x5442, 1};
constexpr Guid GridId{0x5442, 2};
constexpr Guid UndoId{0x5442, 3};

// 명령 셋(저장 Ctrl+S, 격자 체크, 되돌리기)과 툴바를 둔 시험대다.
struct ToolBarFixture {
    BasicsBench bench;
    CommandSet set{bench.allocator};
    BindingManager bindings{bench.allocator};
    SharedPtr<CommandList> commands;
    SharedPtr<ToolBar> toolbar;
    int saves = 0;
    int undos = 0;
    bool canSave = true;
    bool grid = false;

    bool MakeCommands() noexcept {
        bench.shaper = MakeShaper(bench.allocator);
        const KeyChord ctrlS{.key = input::Key::S, .control = true};
        if (!bench.shaper || !set.Add(SaveId, "Save", "Save the level", {ctrlS, {}}) ||
            !set.Add(GridId, "Grid", "Toggle the grid") || !set.Add(UndoId, "Undo", "Undo")) {
            return false;
        }

        auto made =
            SharedPtr<CommandList>::TryMake(bench.allocator, bench.allocator, set, bindings);
        if (!made) {
            return false;
        }

        commands = made.Value();
        return commands->Map(
                   SaveId,
                   {.execute = Delegate<void()>::CreateLambda([this]() noexcept { ++saves; }),
                    .canExecute =
                        Delegate<bool()>::CreateLambda([this]() noexcept { return canSave; })}) &&
               commands->Map(
                   GridId,
                   {.execute = Delegate<void()>::CreateLambda([this]() noexcept { grid = !grid; }),
                    .isChecked =
                        Delegate<bool()>::CreateLambda([this]() noexcept { return grid; })}) &&
               commands->Map(UndoId, {.execute = Delegate<void()>::CreateLambda(
                                          [this]() noexcept { ++undos; })});
    }

    ToolBarButton* Button(usize index) const noexcept {
        Element* element = toolbar->BlockElement(index);
        return element ? ElementCast<ToolBarButton>(element) : nullptr;
    }

    bool Click(Element& element) noexcept {
        const Vec2 at = BasicsBench::Center(element);
        return bench.Pointer(PointerEventType::Move, at) &&
               bench.Pointer(PointerEventType::Down, at) && bench.Pointer(PointerEventType::Up, at);
    }
};

} // namespace

TEST(ToolElements_ToolBarBuilderMergesSeparatorsAndKeepsTrailingOne) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.AddSeparator();
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddSeparator();
    builder.BeginSection("Edit");
    builder.AddCommand(GridId);
    // 라벨도 아이콘도 없는 버튼은 로그와 함께 빠진다.
    builder.AddButton({}, {}, {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
    builder.AddSeparator();
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    const ToolBar& toolbar = *made.Value();
    REQUIRE(toolbar.BlockCount() == 4);
    CHECK(toolbar.BlockAt(0)->kind == ToolBarBlockKind::Button);
    CHECK(toolbar.BlockAt(1)->kind == ToolBarBlockKind::Separator);
    CHECK(toolbar.BlockAt(2)->kind == ToolBarBlockKind::Toggle);
    CHECK(toolbar.BlockAt(3)->kind == ToolBarBlockKind::Separator);
    CHECK(toolbar.GetAccessibleRole() == AccessibleRole::Toolbar);

    // 정의에 없는 명령은 첫 실패로 남는다.
    ToolBarBuilder missing(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Normal);
    missing.AddCommand(Guid{9, 9});
    missing.AddCommand(SaveId);
    auto failed = missing.MakeToolBar();
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::NotFound);
}

TEST(ToolElements_ToolBarCommandButtonsFollowCommandState) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    // 시험대 폭(100)에 들도록 글자를 숨긴다(잘린 블록은 누를 수 없다).
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddCommand(GridId, MenuCheckKind::None, icons::Search);
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    ToolBarButton* save = fixture.Button(0);
    ToolBarButton* grid = fixture.Button(1);
    REQUIRE(save && grid);
    REQUIRE(!fixture.toolbar->IsOverflowing());

    REQUIRE(fixture.Click(*save));
    CHECK(fixture.saves == 1);
    // 실행 불가가 되면 다음 속성 갱신에서 비활성이다.
    fixture.canSave = false;
    REQUIRE(fixture.bench.Frame());
    CHECK(!save->IsEnabled());
    fixture.canSave = true;
    REQUIRE(fixture.bench.Frame());
    CHECK(save->IsEnabled());

    // 툴팁은 설명 + 첫 유효 chord이고, 바인딩이 바뀌면 따라온다.
    String tip(fixture.bench.allocator);
    REQUIRE(save->BuildToolTipText(tip));
    CHECK(tip.View() == "Save the level (Ctrl+S)");
    REQUIRE(fixture.bindings.Override(SaveId, {{}, {.key = input::Key::F5}}));
    tip.Clear();
    REQUIRE(save->BuildToolTipText(tip));
    CHECK(tip.View() == "Save the level (F5)");

    // 체크 명령은 토글이다 — 단축키 등으로 상태가 바뀌어도 모양이 따라온다.
    CHECK(grid->IsToggle() && !grid->IsChecked());
    REQUIRE(fixture.commands->Execute(GridId));
    REQUIRE(fixture.bench.Frame());
    CHECK(grid->IsChecked());
    CHECK(grid->GetAccessibleState().checked == AccessibleCheck::Checked);
    REQUIRE(fixture.Click(*grid));
    REQUIRE(fixture.bench.Frame());
    CHECK(!fixture.grid && !grid->IsChecked());
    // Slim 버튼은 초점을 받지 않는다.
    CHECK(!save->SupportsKeyboardFocus());
}

TEST(ToolElements_ToolBarToggleReportsNewValue) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    bool playing = false;
    int changes = 0;
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.AddToggle("Play", icons::Plus,
                      Delegate<bool()>::CreateLambda([&playing]() noexcept { return playing; }),
                      Delegate<void(bool)>::CreateLambda([&playing, &changes](bool value) noexcept {
                          playing = value;
                          ++changes;
                      }),
                      "Start or stop");
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    ToolBarButton* play = fixture.Button(0);
    REQUIRE(play);
    REQUIRE(fixture.Click(*play));
    REQUIRE(fixture.bench.Frame());
    CHECK(changes == 1 && playing && play->IsChecked());
    String tip(fixture.bench.allocator);
    REQUIRE(play->BuildToolTipText(tip));
    CHECK(tip.View() == "Start or stop");
}

TEST(ToolElements_ToolBarOverflowMenuHoldsClippedBlocks) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    // Normal 툴바(아이콘 40)는 100 폭에 다 들지 않는다.
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Normal);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Recent);
    builder.AddSeparator();
    builder.AddCommand(GridId, MenuCheckKind::None, icons::Search);
    builder.AddComboButton(
        "Options", icons::Ellipsis,
        MenuFill::CreateLambda([](MenuBuilder&) noexcept { return Result<void>::Success(); }));
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    REQUIRE(fixture.bench.Frame());
    ToolBar& toolbar = *fixture.toolbar;
    REQUIRE(toolbar.IsOverflowing());
    usize clipped = 0;
    for (usize i = 0; i < toolbar.BlockCount(); ++i) {
        clipped += toolbar.IsBlockClipped(i) ? 1 : 0;
    }

    REQUIRE(clipped > 0);
    ToolBarComboButton* overflow = toolbar.OverflowButton();
    REQUIRE(overflow);
    CHECK(overflow->DefaultAccessibleText() == "More");
    CHECK(overflow->SupportsKeyboardFocus());
    REQUIRE(fixture.Click(*overflow));
    REQUIRE(fixture.bench.Frame());
    CHECK(overflow->GetAccessibleState().expanded && *overflow->GetAccessibleState().expanded);
    auto* panel = StaticElementCast<MenuPanel>(overflow->MenuContent());
    REQUIRE(panel);
    // 잘린 블록마다 항목 하나(앞에 오는 구분선은 메뉴가 버린다).
    CHECK(panel->ChildCount() >= 1 && panel->ChildCount() <= clipped);
}

TEST(ToolElements_ToolBarArrowKeysMoveBetweenBlocks) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    ToolBarStyle style = DefaultToolBarStyle();
    // 넘치지 않게 아이콘을 줄인다.
    style.iconSize = 8;
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Normal, style);
    builder.SetLabelVisibility(false);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddSeparator();
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Recent);
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(!fixture.toolbar->IsOverflowing());
    ToolBarButton* save = fixture.Button(0);
    ToolBarButton* undo = fixture.Button(2);
    REQUIRE(save && undo && save->SupportsKeyboardFocus());
    Application& app = fixture.bench.app;
    REQUIRE(app.SetFocus(0, *save, FocusCause::Navigation));
    // ↓는 다음 블록(구분선은 건너뛴다), ↑는 이전 블록이다.
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Down)));
    CHECK(app.GetFocus(0).Get() == undo);
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Up)));
    CHECK(app.GetFocus(0).Get() == save);
    // 아이콘만 보여도 접근 이름은 명령 이름이다.
    CHECK(save->DefaultAccessibleText() == "Save");
}

} // namespace rocks::ui
