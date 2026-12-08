#include <TestSupport/Test.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <ToolElements/ToolBars/ToolBarButton.h>
#include <UiCore/Styles/CoreIcons.h>
#include <UiCore/Styles/ToolBarStyle.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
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

TEST(ToolElements_ToolBarBuilderAppliesSectionsLikeUnreal) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    // 첫 묶음 구분선은 앞 블록이 없어 넣지 않는다(UE ApplySectionBeginning).
    builder.BeginSection("File");
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.BeginSection("Edit");
    builder.AddCommand(GridId);
    // 라벨도 아이콘도 없는 버튼은 로그와 함께 빠진다.
    builder.AddButton({}, {}, {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
    // 명시한 구분선은 늘 들어가고, 빈 묶음은 아무것도 남기지 않는다.
    builder.AddSeparator();
    builder.BeginSection("Empty");
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    const ToolBar& toolbar = *made.Value();
    REQUIRE(toolbar.BlockCount() == 4);
    CHECK(toolbar.BlockAt(0)->kind == ToolBarBlockKind::Button);
    CHECK(toolbar.BlockAt(1)->kind == ToolBarBlockKind::Separator);
    CHECK(toolbar.BlockAt(2)->kind == ToolBarBlockKind::Toggle);
    CHECK(toolbar.BlockAt(3)->kind == ToolBarBlockKind::Separator);
    CHECK(toolbar.GetAccessibleRole() == AccessibleRole::Toolbar);

    // 맨 앞 명시 구분선도 남는다(UE와 같다).
    ToolBarBuilder leading(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    leading.AddSeparator();
    leading.AddCommand(SaveId);
    auto leadingMade = leading.MakeToolBar();
    REQUIRE(leadingMade);
    REQUIRE(leadingMade.Value()->BlockCount() == 2);
    CHECK(leadingMade.Value()->BlockAt(0)->kind == ToolBarBlockKind::Separator);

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
    REQUIRE(fixture.bindings.Override(*fixture.set.Find(SaveId), {{}, {.key = input::Key::F5}}));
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
    CHECK(overflow->DefaultAccessibleText().SourcePattern() == "More");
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
    CHECK(save->DefaultAccessibleText().SourcePattern() == "Save");
}

TEST(ToolElements_ToolBarLabelVisibilityAndIconPadding) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    const auto saveWidth = [&fixture](Optional<bool> labels, const ToolBarStyle& style) noexcept {
        ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                               ToolBarKind::Slim, style);
        builder.SetLabelVisibility(labels);
        builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
        auto made = builder.MakeToolBar();
        if (!made || !fixture.bench.Make(made.Value())) {
            return -1.0f;
        }

        fixture.toolbar = made.Value();
        return fixture.Button(0)->GetDesiredSize().x;
    };
    const ToolBarStyle slim = DefaultSlimToolBarStyle();
    ToolBarStyle hidden = slim;
    hidden.showLabels = false;
    ToolBarStyle padded = slim;
    padded.iconPadding = {5.0f, 0.0f, 5.0f, 0.0f};
    const float shown = saveWidth({}, slim);
    const float overrideHidden = saveWidth(false, slim);
    const float styleHidden = saveWidth({}, hidden);
    const float overrideShown = saveWidth(true, hidden);
    const float withPadding = saveWidth(false, padded);
    REQUIRE(shown > 0 && overrideHidden > 0);
    // 덮어쓰기 > 스타일 showLabels > 보임(32.4절).
    CHECK(shown > overrideHidden);
    CHECK(styleHidden == overrideHidden);
    CHECK(overrideShown == shown);
    // 글자가 안 보이면 iconPadding이 그대로 더해진다.
    CHECK(withPadding == overrideHidden + 10.0f);
}

// 위젯 칸 라벨과 위젯 사이는 widgetLabelPadding 오른쪽 값이고(UE SWidgetBlock 6 + 4), 칸 안 검색
// 상자는 누르면 초점을 받아 글자를 입력받는다 — Slim(키보드 초점 없는 툴바)도 같다(32.2절,
// 2026-12-08 사람 확인).
TEST(ToolElements_ToolBarWidgetLabelGapAndSearchInput) {
    const ToolBarKind kinds[] = {ToolBarKind::Normal, ToolBarKind::Slim};
    for (const ToolBarKind kind : kinds) {
        ToolBarFixture fixture;
        REQUIRE(fixture.MakeCommands());
        SearchBox* search = nullptr;
        ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                               kind);
        builder.AddWidget(
            "Find",
            ToolBarWidgetFactory::CreateLambda(
                [&fixture, &search](Allocator& allocator) noexcept -> Result<SharedPtr<Element>> {
                    auto made = SharedPtr<SearchBox>::TryMake(allocator, allocator,
                                                              fixture.bench.shaper, Platform{});
                    if (!made) {
                        return Result<SharedPtr<Element>>::Failure(made.Error());
                    }

                    auto ready = made.Value()->Initialize({.fontSize = 10.0f});
                    if (!ready) {
                        return Result<SharedPtr<Element>>::Failure(ready.Error());
                    }

                    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
                    if (!box || !box.Value()->SetWidthOverride(50.0f) ||
                        !box.Value()->TryAddChild(made.Value())) {
                        return Result<SharedPtr<Element>>::Failure(ErrorCode::OutOfMemory);
                    }

                    search = made.Value().Get();
                    return Result<SharedPtr<Element>>::Success(box.Value());
                }),
            true);
        auto made = builder.MakeToolBar();
        REQUIRE(made);
        fixture.toolbar = made.Value();
        REQUIRE(fixture.bench.Make(fixture.toolbar));
        REQUIRE(fixture.bench.Frame());
        REQUIRE(search);
        Element* row = fixture.toolbar->BlockElement(0);
        REQUIRE(row && row->ChildCount() == 2 && row->ChildAt(0)->ChildCount() == 1);
        const Element& label = *row->ChildAt(0)->ChildAt(0);
        const float labelRight =
            label.GetGeometry().render.Apply({label.GetGeometry().size.x, 0}).x;
        const float searchLeft = search->GetGeometry().render.Apply({}).x;
        const ToolBarStyle& style =
            kind == ToolBarKind::Normal ? DefaultToolBarStyle() : DefaultSlimToolBarStyle();
        CHECK(searchLeft - labelRight == style.widgetLabelPadding.z);
        CHECK(style.widgetLabelPadding == ToolBarWidgetLabelPadding);
        // 상자를 누르면 편집 칸이 초점을 받고 글자가 들어간다.
        REQUIRE(fixture.Click(search->Box()->Editor()));
        CHECK(fixture.bench.app.GetFocus(0).Get() == &search->Box()->Editor());
        REQUIRE(fixture.bench.app.RouteKey(0, input::InputEvent::Text('a')));
        REQUIRE(fixture.bench.app.RouteKey(0, input::InputEvent::Text('b')));
        CHECK(search->Box()->Editor().GetText() == "ab");
    }
}

TEST(ToolElements_ToolBarOverflowMenuMapsBlockKinds) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    int widgets = 0;
    bool playing = false;
    // Normal(아이콘 40)이라 100 폭에서 첫 블록 뒤는 잘린다.
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Normal);
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Recent);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddToggle(
        "Play", icons::Search,
        Delegate<bool()>::CreateLambda([&playing]() noexcept { return playing; }),
        Delegate<void(bool)>::CreateLambda([&playing](bool value) noexcept { playing = value; }));
    builder.AddComboButton("Options", icons::Ellipsis,
                           MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
                               menu.AddEntry(Text::FromValue("Inner"), {});
                               return Result<void>::Success();
                           }));
    builder.AddWidget("Search",
                      ToolBarWidgetFactory::CreateLambda(
                          [&widgets](Allocator& allocator) noexcept -> Result<SharedPtr<Element>> {
                              ++widgets;
                              auto box = SharedPtr<Frame>::TryMake(allocator, allocator);
                              if (!box) {
                                  return Result<SharedPtr<Element>>::Failure(box.Error());
                              }

                              box.Value()->SetDesiredSize({60.0f, 20.0f});
                              return Result<SharedPtr<Element>>::Success(box.Value());
                          }));
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    REQUIRE(fixture.bench.Frame());
    ToolBar& toolbar = *fixture.toolbar;
    REQUIRE(!toolbar.IsBlockClipped(0) && toolbar.IsBlockClipped(1));
    CHECK(widgets == 1);
    ToolBarComboButton* overflow = toolbar.OverflowButton();
    REQUIRE(overflow && fixture.Click(*overflow));
    REQUIRE(fixture.bench.Frame());
    auto* panel = StaticElementCast<MenuPanel>(overflow->MenuContent());
    REQUIRE(panel);
    // 명령 → 명령 항목, 토글 → 체크 항목, 콤보 → 하위 메뉴, 위젯 → 위젯 항목(factory 두 번째 호출).
    REQUIRE(panel->ChildCount() == 4);
    auto* save = panel->FindRow(panel->ChildAt(0));
    auto* play = panel->FindRow(panel->ChildAt(1));
    auto* options = panel->FindRow(panel->ChildAt(2));
    REQUIRE(save && play && options);
    CHECK(save->LabelText() == "Save" && !save->HasSubMenu());
    CHECK(save->GetAccessibleRole() == AccessibleRole::MenuItem);
    CHECK(play->LabelText() == "Play" && play->GetAccessibleState().checked);
    CHECK(options->HasSubMenu());
    CHECK(panel->FindRow(panel->ChildAt(3)) == nullptr);
    CHECK(widgets == 2);
}

TEST(ToolElements_ToolBarClosesClippedMenus) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddComboButton("Options", icons::Ellipsis,
                           MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
                               menu.AddEntry(Text::FromValue("Inner"), {});
                               return Result<void>::Success();
                           }),
                           "Toolbar options");
    auto made = builder.MakeToolBar();
    auto box = SharedPtr<SizeBox>::TryMake(fixture.bench.allocator, fixture.bench.allocator);
    REQUIRE(made && box);
    fixture.toolbar = made.Value();
    REQUIRE(box.Value()->SetWidthOverride(100.0f));
    // 시험대 Overlay가 폭 상자를 늘리지 않게 왼쪽에 둔다.
    REQUIRE(box.Value()->SetSlotPlacement({.horizontal = StackAlignment::Start}));
    REQUIRE(box.Value()->TryAddChild(fixture.toolbar));
    REQUIRE(fixture.bench.Make(box.Value()));
    REQUIRE(fixture.bench.Frame());
    ToolBar& toolbar = *fixture.toolbar;
    REQUIRE(!toolbar.IsOverflowing());
    auto* options = ElementCast<ToolBarComboButton>(toolbar.BlockElement(1));
    REQUIRE(options && fixture.Click(*options));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(options->IsOpen());
    CHECK(options->GetAccessibleState().expanded && *options->GetAccessibleState().expanded);

    // 열린 콤보가 잘리면 다음 프레임 정리가 메뉴를 닫는다.
    REQUIRE(box.Value()->SetWidthOverride(40.0f));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(toolbar.IsBlockClipped(1));
    REQUIRE(fixture.bench.Frame());
    CHECK(!options->IsOpen());

    // 넘침 메뉴를 연 채 넓히면 넘침 버튼이 사라지며 메뉴도 닫힌다.
    ToolBarComboButton* overflow = toolbar.OverflowButton();
    REQUIRE(overflow && fixture.Click(*overflow));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(overflow->IsOpen());
    REQUIRE(box.Value()->SetWidthOverride(100.0f));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(!toolbar.IsOverflowing());
    REQUIRE(fixture.bench.Frame());
    CHECK(!overflow->IsOpen());
}

TEST(ToolElements_ToolBarLeavesArrowKeysToWidgetBlocks) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    SharedPtr<Button> inner;
    ToolBarStyle style = DefaultToolBarStyle();
    style.iconSize = 8;
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Normal, style);
    builder.SetLabelVisibility(false);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddWidget({},
                      ToolBarWidgetFactory::CreateLambda(
                          [&inner](Allocator& allocator) noexcept -> Result<SharedPtr<Element>> {
                              auto button = SharedPtr<Button>::TryMake(allocator, allocator);
                              if (!button) {
                                  return Result<SharedPtr<Element>>::Failure(button.Error());
                              }

                              button.Value()->SetDesiredSize({20.0f, 20.0f});
                              if (!inner) {
                                  inner = button.Value();
                              }

                              return Result<SharedPtr<Element>>::Success(button.Value());
                          }),
                      true);
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(inner && !fixture.toolbar->IsOverflowing());
    Application& app = fixture.bench.app;
    // 위젯 칸 안 초점의 ↑는 툴바가 가로채지 않는다(위젯이 받는다 — 위에 갈 곳이 없어 그대로).
    REQUIRE(app.SetFocus(0, *inner, FocusCause::Navigation));
    REQUIRE(app.RouteKey(0, input::InputEvent::KeyDown(input::Key::Up)));
    CHECK(app.GetFocus(0).Get() == inner.Get());
}

TEST(ToolElements_ToolBarToggleUsesCheckedForeground) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    builder.AddCommand(GridId, MenuCheckKind::None, icons::Search);
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    ToolBarButton* grid = fixture.Button(0);
    REQUIRE(grid);
    const CheckBoxStyle& toggle = DefaultSlimToolBarStyle().toggleButton;
    CHECK(grid->GetForegroundColor() == toggle.foreground);
    REQUIRE(fixture.commands->Execute(GridId));
    REQUIRE(fixture.bench.Frame());
    CHECK(grid->GetForegroundColor() == toggle.checkedForeground);
    // 툴팁이 없는 비명령 버튼은 툴팁을 만들지 않는다(UE와 같다).
    ToolBarBuilder plain(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                         ToolBarKind::Slim);
    plain.AddButton("Plain", icons::Plus,
                    {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
    auto plainMade = plain.MakeToolBar();
    REQUIRE(plainMade);
    CHECK(!plainMade.Value()->BlockElement(0)->HasToolTip());

    // 동작의 툴팁 문구는 블록 툴팁이 된다(블록이 Text를 쥐기 전까지 원문 문맥으로 푼 글자).
    ToolBarBuilder described(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                             ToolBarKind::Slim);
    described.AddButton("Run", icons::Plus,
                        {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                         .toolTip = Text::FromValue("Runs the preview")});
    auto describedMade = described.MakeToolBar();
    REQUIRE(describedMade);
    REQUIRE(fixture.bench.Make(describedMade.Value()));
    auto* run = ElementCast<ToolBarButton>(describedMade.Value()->BlockElement(0));
    REQUIRE(run);
    String tip(fixture.bench.allocator);
    REQUIRE(run->BuildToolTipText(tip));
    CHECK(tip.View() == "Runs the preview");
}

} // namespace rocks::ui
