#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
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
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>
#include <UiFramework/Tests/BasicsBench.h>
#include <UiFramework/Tests/TextContextTestSupport.h>

// 툴바 시험이다(Docs/Design/UiToolkit 32.4절 — UE FToolBarBuilder·SToolBarButtonBlock): 블록 구성과
// 구분선 규칙, 명령 버튼 실행·활성·툴팁 단축키, 토글 묶음, 넘침 메뉴, ↑·↓ 블록 이동, 접근성.

namespace rocks::ui {

namespace {

constexpr Guid SaveId{0x5442, 1};
constexpr Guid GridId{0x5442, 2};
constexpr Guid UndoId{0x5442, 3};
// 번역되는 명령(원문 Build, 독일어 Erstellen — Ctrl+B)이다.
constexpr Guid BuildId{0x5442, 4};
constexpr TextId BuildLabelId{0x4C5A324331415442ULL, 1};
constexpr TextId BuildToolTipId{0x4C5A324331415442ULL, 2};
constexpr uint64 BuildTextRevision = 1;
constexpr char BuildLabelSource[] = "Build";
constexpr char BuildLabelGerman[] = "Erstellen";
constexpr char BuildToolTipSource[] = "Build the lighting";
constexpr char BuildToolTipGerman[] = "Beleuchtung erstellen";

// 버튼 툴팁 문구(설명 + 단축키)를 그 버튼의 언어로 푼 글자다.
bool ShownToolBarToolTip(const ToolBarButton& button, String& out) noexcept {
    auto text = button.BuildToolTipText();
    return text && button.ResolveDisplayText(text.Value(), out);
}

// element 아래(자신 포함) 첫 TextLabel이다(없으면 null).
TextLabel* FindToolBarLabel(Element& element) noexcept {
    if (TextLabel* label = ElementCast<TextLabel>(&element)) {
        return label;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (TextLabel* found = FindToolBarLabel(*element.ChildAt(i))) {
            return found;
        }
    }

    return nullptr;
}

// frame이 보이는 아이콘이다(아이콘 바탕이 아니면 빈 키).
VectorImageKey ShownToolBarIcon(const Frame& frame) noexcept {
    const Optional<StyleBrush>& brush = frame.GetStyleBrush();
    return brush ? brush->vectorImage : VectorImageKey{};
}

// element 아래 첫 아이콘 칸이다(없으면 null).
const Frame* FindToolBarIcon(Element& element) noexcept {
    const Frame* frame = ElementCast<Frame>(&element);
    if (frame != nullptr && !(ShownToolBarIcon(*frame) == VectorImageKey{})) {
        return frame;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (const Frame* found = FindToolBarIcon(*element.ChildAt(i))) {
            return found;
        }
    }

    return nullptr;
}

// element 아래(자신 포함)에서 글이 text인 TextLabel을 센다.
void CountToolBarLabels(Element& element, StringView text, usize& count) noexcept {
    const TextLabel* label = ElementCast<TextLabel>(&element);
    count += label != nullptr && label->GetText() == text ? 1 : 0;
    for (usize i = 0; i < element.ChildCount(); ++i) {
        CountToolBarLabels(*element.ChildAt(i), text, count);
    }
}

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
        if (!bench.shaper ||
            !set.Add(SaveId, Invariant("Save"), Invariant("Save the level"), {ctrlS, {}}) ||
            !set.Add(GridId, Invariant("Grid"), Invariant("Toggle the grid")) ||
            !set.Add(UndoId, Invariant("Undo"), Invariant("Undo"))) {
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

// 칸이 없는 툴바는 바탕 여백도 차지하지 않는다(상태 표시줄의 빈 구획 — RocksStrata 44.4.3 1).
TEST(ToolElements_EmptyToolBarTakesNoSpace) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    ToolBarBuilder empty(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                         ToolBarKind::Normal);
    auto made = empty.MakeToolBar();
    REQUIRE(made && fixture.bench.Make(made.Value()) && fixture.bench.Frame());
    CHECK(made.Value()->GetDesiredSize().x == 0.0f && made.Value()->GetDesiredSize().y == 0.0f);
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
    REQUIRE(ShownToolBarToolTip(*save, tip));
    CHECK(tip.View() == "Save the level (Ctrl+S)");
    REQUIRE(fixture.bindings.Override(*fixture.set.Find(SaveId), {{}, {.key = input::Key::F5}}));
    REQUIRE(ShownToolBarToolTip(*save, tip));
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

// 동작이 상태를 말하면(describe) 툴팁이 명령 설명 대신 그 글이다. 비면 설명으로 돌아간다.
TEST(ToolElements_ToolBarToolTipFollowsDescribe) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    bool blocked = true;
    REQUIRE(fixture.commands->Unmap(SaveId));
    REQUIRE(fixture.commands->Map(
        SaveId, {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                 .describe = Delegate<Text()>::CreateLambda([&blocked]() noexcept {
                     return blocked ? Text(Invariant("Nothing to save")) : Text();
                 })}));
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Recent);
    builder.AddButton({}, icons::Search,
                      {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                       .toolTip = Text(Invariant("Search")),
                       .describe = Delegate<Text()>::CreateLambda([&blocked]() noexcept {
                           return blocked ? Text(Invariant("Nothing to find")) : Text();
                       })});
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    ToolBarButton* save = fixture.Button(0);
    ToolBarButton* undo = fixture.Button(1);
    ToolBarButton* search = fixture.Button(2);
    REQUIRE(save && undo && search);
    String tip(fixture.bench.allocator);
    REQUIRE(ShownToolBarToolTip(*save, tip));
    CHECK(tip.View() == "Nothing to save (Ctrl+S)");
    REQUIRE(ShownToolBarToolTip(*undo, tip));
    CHECK(tip.View() == "Undo");
    REQUIRE(ShownToolBarToolTip(*search, tip));
    CHECK(tip.View() == "Nothing to find");
    blocked = false;
    REQUIRE(ShownToolBarToolTip(*save, tip));
    CHECK(tip.View() == "Save the level (Ctrl+S)");
    REQUIRE(ShownToolBarToolTip(*search, tip));
    CHECK(tip.View() == "Search");
}

// 아이콘이 상태에 따라 바뀌는 명령(icon)은 단추 아이콘이 따라온다. 빈 키면 항목이 정한 아이콘이다.
TEST(ToolElements_ToolBarIconFollowsState) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    VectorImageKey shown = icons::Stop;
    REQUIRE(fixture.commands->Unmap(SaveId));
    REQUIRE(fixture.commands->Map(
        SaveId,
        {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
         .icon = Delegate<VectorImageKey()>::CreateLambda([&shown]() noexcept { return shown; })}));
    CHECK(fixture.commands->HasLiveIcon(SaveId) && !fixture.commands->HasLiveIcon(UndoId));
    CHECK(fixture.commands->IconOf(SaveId) == icons::Stop &&
          fixture.commands->IconOf(UndoId) == VectorImageKey{});
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Plus);
    // 아이콘 칸이 없는 단추에는 아이콘이 생기지 않는다.
    builder.AddCommand(SaveId, MenuCheckKind::None);
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    ToolBarButton* live = fixture.Button(0);
    ToolBarButton* fixed = fixture.Button(1);
    ToolBarButton* plain = fixture.Button(2);
    REQUIRE(live && fixed && plain);
    const Frame* icon = FindToolBarIcon(*live);
    REQUIRE(icon != nullptr);
    const auto wideFrame = [&fixture]() noexcept {
        fixture.bench.app.BeginFrame();
        return fixture.bench.app.PrepareLayout(Geometry::Root({800, 100}, {}), 1).IsOk();
    };
    REQUIRE(wideFrame() && wideFrame());
    CHECK(live->Block()->ShownIcon() == icons::Stop && ShownToolBarIcon(*icon) == icons::Stop);
    shown = VectorImageKey{};
    REQUIRE(wideFrame());
    CHECK(live->Block()->ShownIcon() == icons::Plus && ShownToolBarIcon(*icon) == icons::Plus);
    CHECK(!fixed->Block()->liveIcon.IsBound() && !plain->Block()->liveIcon.IsBound());
}

// 글이 상태에 따라 바뀌는 명령(label)은 단추 글과 접근 이름이 따라온다. 항목이 글을 정했으면 그
// 글이 남고, 빈 글이면 명령 이름이다.
TEST(ToolElements_ToolBarLabelFollowsState) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    StringView shown = "Activate";
    REQUIRE(fixture.commands->Unmap(SaveId));
    REQUIRE(
        fixture.commands->Map(SaveId, {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                                       .label = Delegate<Text()>::CreateLambda([&shown]() noexcept {
                                           return shown.IsEmpty() ? Text() : Text::FromValue(shown);
                                       })}));
    CHECK(fixture.commands->HasLiveLabel(SaveId) && !fixture.commands->HasLiveLabel(UndoId));
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus, Text(Invariant("Fixed")));
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    ToolBarButton* live = fixture.Button(0);
    ToolBarButton* fixed = fixture.Button(1);
    REQUIRE(live && fixed);
    const TextLabel* label = FindToolBarLabel(*live);
    const TextLabel* fixedLabel = FindToolBarLabel(*fixed);
    REQUIRE(label != nullptr && fixedLabel != nullptr);
    // 시험대의 폭에서는 글이 있는 단추가 넘침 메뉴로 들어간다. 잘린 단추의 글은 갱신하지 않으므로
    // 넓은 화면으로 본다. 첫 배치가 단추를 다시 보이고, 글은 그다음 배치부터 따라온다.
    const auto wideFrame = [&fixture]() noexcept {
        fixture.bench.app.BeginFrame();
        return fixture.bench.app.PrepareLayout(Geometry::Root({800, 100}, {}), 1).IsOk();
    };
    REQUIRE(wideFrame() && wideFrame());
    CHECK(label->GetText() == "Activate");
    const float narrow = label->GetDesiredSize().x;
    shown = "Deactivate the tool";
    REQUIRE(wideFrame());
    CHECK(label->GetText() == "Deactivate the tool");
    CHECK(label->GetDesiredSize().x > narrow);
    CHECK(live->DefaultAccessibleText().IsIdentical(Text::FromValue("Deactivate the tool")));
    CHECK(fixedLabel->GetText() == "Fixed");
    shown = {};
    REQUIRE(wideFrame());
    CHECK(label->GetText() == "Save");
}

// 메뉴의 명령 항목도 같은 상태 글을 툴팁으로 보인다. 툴팁은 열 때마다 새로 만든다.
TEST(ToolElements_MenuToolTipFollowsDescribe) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    bool blocked = true;
    REQUIRE(fixture.commands->Unmap(SaveId));
    REQUIRE(fixture.commands->Map(
        SaveId, {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                 .describe = Delegate<Text()>::CreateLambda([&blocked]() noexcept {
                     return blocked ? Text(Invariant("Nothing to save")) : Text();
                 })}));
    Allocator* labels = &fixture.bench.allocator;
    SharedPtr<TextShaper> shaper = fixture.bench.shaper;
    auto context = SharedPtr<MenuContext>::TryMake(
        fixture.bench.allocator, fixture.bench.allocator, fixture.bench.app,
        MenuLabelFactory::CreateLambda(
            [labels, shaper](const Text& text, const FontStyle& style) noexcept {
                return MakeStyledLabel(*labels, shaper, text, style);
            }));
    REQUIRE(context);
    MenuBuilder builder(context.Value(), nullptr);
    builder.AddCommand(SaveId, *fixture.commands);
    auto panel = builder.MakePanel();
    REQUIRE(panel && panel.Value()->ChildCount() == 1);
    Element& row = *panel.Value()->ChildAt(0);
    auto blockedTip = row.MakeToolTip();
    REQUIRE(blockedTip);
    const TextLabel* label = FindToolBarLabel(*blockedTip.Value());
    REQUIRE(label != nullptr);
    CHECK(label->GetText() == "Nothing to save");
    blocked = false;
    auto usualTip = row.MakeToolTip();
    REQUIRE(usualTip);
    label = FindToolBarLabel(*usualTip.Value());
    REQUIRE(label != nullptr);
    CHECK(label->GetText() == "Save the level");
}

// 키가 아닌 조작의 글은 단축키 칸에 보이고, 단축키보다 앞선다.
TEST(ToolElements_MenuEntryShowsKeybindingText) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    Allocator* labels = &fixture.bench.allocator;
    SharedPtr<TextShaper> shaper = fixture.bench.shaper;
    auto context = SharedPtr<MenuContext>::TryMake(
        fixture.bench.allocator, fixture.bench.allocator, fixture.bench.app,
        MenuLabelFactory::CreateLambda(
            [labels, shaper](const Text& text, const FontStyle& style) noexcept {
                return MakeStyledLabel(*labels, shaper, text, style);
            }));
    REQUIRE(context);
    MenuBuilder builder(context.Value(), nullptr);
    const KeyChord chord{.key = input::Key::S, .control = true};
    builder.AddEntry(Invariant("Toggle"), {.keybinding = Text(Invariant("Dbl-Click"))}, chord);
    builder.AddEntry(Invariant("Plain"), {});
    auto panel = builder.MakePanel();
    REQUIRE(panel && panel.Value()->ChildCount() == 2);
    usize shown = 0;
    CountToolBarLabels(*panel.Value()->ChildAt(0), "Dbl-Click", shown);
    CHECK(shown == 1);
    shown = 0;
    CountToolBarLabels(*panel.Value()->ChildAt(0), "Ctrl+S", shown);
    CountToolBarLabels(*panel.Value()->ChildAt(1), "Dbl-Click", shown);
    CHECK(shown == 0);
}

// 항목마다 목록을 주는 명령 버튼이다(메뉴 등록부가 채우기 문맥에서 찾은 목록 — UE ToolMenus
// PushCommandList). 빌더에 목록이 없어도 그 목록의 동작·켜짐을 따른다.
TEST(ToolElements_ToolBarCommandFromGivenList) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, {}, ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    CHECK(builder.Commands() == nullptr);
    builder.AddCommand(SaveId, *fixture.commands, MenuCheckKind::None, icons::Plus);
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    ToolBarButton* save = fixture.Button(0);
    REQUIRE(save);
    REQUIRE(fixture.Click(*save));
    CHECK(fixture.saves == 1);
    fixture.canSave = false;
    REQUIRE(fixture.bench.Frame());
    CHECK(!save->IsEnabled());

    // 목록 없는 빌더의 목록 없는 AddCommand는 여전히 NotFound다.
    ToolBarBuilder missing(fixture.bench.allocator, fixture.bench.shaper, {}, ToolBarKind::Slim);
    missing.AddCommand(SaveId);
    auto failed = missing.MakeToolBar();
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::NotFound);
}

TEST(ToolElements_ToolBarToggleReportsNewValue) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    bool playing = false;
    int changes = 0;
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.AddToggle(Invariant("Play"), icons::Plus,
                      Delegate<bool()>::CreateLambda([&playing]() noexcept { return playing; }),
                      Delegate<void(bool)>::CreateLambda([&playing, &changes](bool value) noexcept {
                          playing = value;
                          ++changes;
                      }),
                      Invariant("Start or stop"));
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
    REQUIRE(ShownToolBarToolTip(*play, tip));
    CHECK(tip.View() == "Start or stop");
}

// 보이기 묶음이 거짓인 토글은 칸이 없고, 참이 되면 다시 나온다.
TEST(ToolElements_ToolBarToggleFollowsVisibility) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    bool shown = false;
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.AddToggle(Invariant("Play"), icons::Plus,
                      Delegate<bool()>::CreateLambda([]() noexcept { return false; }),
                      Delegate<void(bool)>::CreateLambda([](bool) noexcept {}),
                      Invariant("Start or stop"),
                      Delegate<bool()>::CreateLambda([&shown]() noexcept { return shown; }));
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    ToolBarButton* play = fixture.Button(0);
    REQUIRE(play);
    CHECK(play->GetVisibility() == Visibility::Collapsed);
    shown = true;
    REQUIRE(fixture.bench.Frame());
    CHECK(play->GetVisibility() == Visibility::Visible && play->GetGeometry().size.x > 0.0f);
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
        Invariant("Options"), icons::Ellipsis,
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

// 아이콘만 두는 콤보는 툴바에 글이 없고 넘침 메뉴에 이름이 보인다. 이름이 없으면 넣지 않는다.
TEST(ToolElements_ToolBarIconComboShowsNameInOverflow) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Normal);
    const auto fill = []() noexcept {
        return MenuFill::CreateLambda(
            [](MenuBuilder&) noexcept { return Result<void>::Success(); });
    };
    builder.AddIconComboButton(Text(), icons::Plus, fill(), Invariant("Nameless"));
    for (uint32 index = 0; index < 4; ++index) {
        builder.AddIconComboButton(Invariant("Show"), icons::Ellipsis, fill(), Invariant("Tip"));
    }

    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(fixture.toolbar->BlockCount() == 4);
    CHECK(fixture.toolbar->BlockAt(0)->label.IsEmpty());
    CHECK(fixture.toolbar->BlockAt(0)->OverflowLabel().SourcePattern() == "Show");
    REQUIRE(fixture.toolbar->IsOverflowing());
    ToolBarComboButton* overflow = fixture.toolbar->OverflowButton();
    REQUIRE(overflow && fixture.Click(*overflow));
    REQUIRE(fixture.bench.Frame());
    auto* panel = StaticElementCast<MenuPanel>(overflow->MenuContent());
    REQUIRE(panel && panel->ChildCount() > 0);
    const TextLabel* label = FindToolBarLabel(*panel->ChildAt(0));
    REQUIRE(label != nullptr);
    CHECK(label->GetText() == "Show");
}

// 넘침 메뉴의 항목도 열 때의 상태 글이다. 빌더에 명령 목록이 없는 툴바(메뉴 등록부가 짓는 창
// 툴바)도 같다.
TEST(ToolElements_ToolBarOverflowLabelFollowsState) {
    constexpr bool OwnedLists[] = {true, false};
    for (const bool owned : OwnedLists) {
        ToolBarFixture fixture;
        REQUIRE(fixture.MakeCommands());
        StringView shown = "Activate";
        REQUIRE(fixture.commands->Unmap(SaveId));
        REQUIRE(fixture.commands->Map(SaveId,
                                      {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                                       .label = Delegate<Text()>::CreateLambda([&shown]() noexcept {
                                           return Text::FromValue(shown);
                                       })}));
        ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper,
                               owned ? fixture.commands : SharedPtr<CommandList>(),
                               ToolBarKind::Normal);
        for (uint32 index = 0; index < 4; ++index) {
            builder.AddCommand(SaveId, *fixture.commands, MenuCheckKind::None, icons::Plus);
        }

        auto made = builder.MakeToolBar();
        REQUIRE(made);
        fixture.toolbar = made.Value();
        REQUIRE(fixture.bench.Make(fixture.toolbar));
        REQUIRE(fixture.bench.Frame());
        REQUIRE(fixture.toolbar->IsOverflowing());
        shown = "Deactivate";
        ToolBarComboButton* overflow = fixture.toolbar->OverflowButton();
        REQUIRE(overflow && fixture.Click(*overflow));
        REQUIRE(fixture.bench.Frame());
        auto* panel = StaticElementCast<MenuPanel>(overflow->MenuContent());
        REQUIRE(panel && panel->ChildCount() > 0);
        const TextLabel* label = FindToolBarLabel(*panel->ChildAt(0));
        REQUIRE(label != nullptr);
        CHECK(label->GetText() == "Deactivate");
    }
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
            Invariant("Find"),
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
        Invariant("Play"), icons::Search,
        Delegate<bool()>::CreateLambda([&playing]() noexcept { return playing; }),
        Delegate<void(bool)>::CreateLambda([&playing](bool value) noexcept { playing = value; }));
    builder.AddComboButton(Invariant("Options"), icons::Ellipsis,
                           MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
                               menu.AddEntry(Text::FromValue("Inner"), {});
                               return Result<void>::Success();
                           }));
    // 이름 없는 콤보는 빈 글자 하위 메뉴가 된다(메뉴 전체가 실패하지 않는다).
    builder.AddComboButton({}, icons::Plus, MenuFill::CreateLambda([](MenuBuilder&) noexcept {
                               return Result<void>::Success();
                           }));
    builder.AddWidget(Invariant("Search"),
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
    REQUIRE(panel->ChildCount() == 5);
    auto* save = panel->FindRow(panel->ChildAt(0));
    auto* play = panel->FindRow(panel->ChildAt(1));
    auto* options = panel->FindRow(panel->ChildAt(2));
    auto* nameless = panel->FindRow(panel->ChildAt(3));
    REQUIRE(save && play && options && nameless);
    CHECK(save->LabelText() == "Save" && !save->HasSubMenu());
    CHECK(save->GetAccessibleRole() == AccessibleRole::MenuItem);
    CHECK(play->LabelText() == "Play" && play->GetAccessibleState().checked);
    CHECK(options->HasSubMenu());
    CHECK(nameless->HasSubMenu() && nameless->LabelText().IsEmpty());
    CHECK(panel->FindRow(panel->ChildAt(4)) == nullptr);
    CHECK(widgets == 2);
}

TEST(ToolElements_ToolBarSettingsComboAttachesToButton) {
    // 선택지 콤보(Docs/Design/RocksStrata 42.8절 9): 앞 단추에 맞닿은 세로 말줄임이고 글자는 보이지
    // 않는다. 누르면 메뉴가 열리고 넘침 메뉴에서는 label 하위 메뉴다. label 없는 것은 빠진다.
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    const auto fill = []() noexcept {
        return MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
            menu.AddEntry(Text::FromValue("Inner"), {});
            return Result<void>::Success();
        });
    };
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.AddIconCommand(SaveId, *fixture.commands, MenuCheckKind::None, icons::Plus,
                           Invariant("Now saving"));
    bool enabled = true;
    builder.AddSettingsComboButton(
        Invariant("Choices"), fill(), {},
        Delegate<bool()>::CreateLambda([&enabled]() noexcept { return enabled; }));
    builder.AddSettingsComboButton({}, fill());
    auto made = builder.MakeToolBar();
    auto box = SharedPtr<SizeBox>::TryMake(fixture.bench.allocator, fixture.bench.allocator);
    REQUIRE(made && box);
    fixture.toolbar = made.Value();
    REQUIRE(box.Value()->SetWidthOverride(100.0f));
    REQUIRE(box.Value()->SetSlotPlacement({.horizontal = StackAlignment::Start}));
    REQUIRE(box.Value()->TryAddChild(fixture.toolbar));
    REQUIRE(fixture.bench.Make(box.Value()));
    REQUIRE(fixture.bench.Frame());
    ToolBar& toolbar = *fixture.toolbar;
    REQUIRE(toolbar.BlockCount() == 2 && !toolbar.IsOverflowing());
    CHECK(toolbar.BlockAt(0)->toolTip.IsIdentical(Invariant("Now saving")));
    CHECK(toolbar.BlockAt(1)->settings);
    auto* combo = ElementCast<ToolBarComboButton>(toolbar.BlockElement(1));
    REQUIRE(combo && toolbar.BlockElement(0));
    CHECK(combo->DefaultAccessibleText().IsIdentical(Invariant("Choices")));
    // 그려지는 폭은 말줄임과 여백뿐이고, 높이는 단추와 같다.
    const ComboButtonStyle& look = toolbar.Style().settingsComboButton;
    CHECK(combo->GetDesiredSize().x == look.downArrow.imageSize.x + look.downArrowPadding.x +
                                           look.downArrowPadding.z + look.button.normalPadding.x +
                                           look.button.normalPadding.z);
    CHECK(combo->GetDesiredSize().y == toolbar.BlockElement(0)->GetDesiredSize().y);
    // 둘은 맞닿는다.
    const Element& button = *toolbar.BlockElement(0);
    const float buttonRight =
        button.GetGeometry().render.Apply({button.GetGeometry().size.x, 0.0f}).x;
    CHECK(combo->GetGeometry().render.Apply({}).x == buttonRight);
    REQUIRE(fixture.Click(*combo));
    REQUIRE(fixture.bench.Frame());
    CHECK(combo->IsOpen());
    combo->Close();

    // canExecute가 켜짐이다.
    enabled = false;
    REQUIRE(fixture.bench.Frame());
    CHECK(!combo->IsEnabled());
    enabled = true;
    REQUIRE(fixture.bench.Frame());
    CHECK(combo->IsEnabled());

    REQUIRE(box.Value()->SetWidthOverride(40.0f));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(toolbar.IsBlockClipped(1));
    REQUIRE(fixture.bench.Frame());
    ToolBarComboButton* overflow = toolbar.OverflowButton();
    REQUIRE(overflow && fixture.Click(*overflow));
    REQUIRE(fixture.bench.Frame());
    auto* panel = StaticElementCast<MenuPanel>(overflow->MenuContent());
    REQUIRE(panel && panel->ChildCount() > 0);
    auto* row = panel->FindRow(panel->ChildAt(panel->ChildCount() - 1));
    REQUIRE(row);
    CHECK(row->HasSubMenu() && row->LabelText() == "Choices");
}

TEST(ToolElements_ToolBarClosesClippedMenus) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    // 100픽셀 시험대에 두 칸이 다 들어가게 아이콘을 줄인다.
    ToolBarStyle style = DefaultSlimToolBarStyle();
    style.iconSize = 8;
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim, style);
    builder.SetLabelVisibility(false);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddComboButton(Invariant("Options"), icons::Ellipsis,
                           MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
                               menu.AddEntry(Text::FromValue("Inner"), {});
                               return Result<void>::Success();
                           }),
                           Invariant("Toolbar options"));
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
    plain.AddButton(Invariant("Plain"), icons::Plus,
                    {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
    auto plainMade = plain.MakeToolBar();
    REQUIRE(plainMade);
    CHECK(!plainMade.Value()->BlockElement(0)->HasToolTip());

    // 동작의 툴팁 문구는 블록 툴팁이 된다(블록이 같은 Text를 복제해 쥔다).
    ToolBarBuilder described(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                             ToolBarKind::Slim);
    const Text runToolTip = Text::FromValue("Runs the preview");
    described.AddButton(Invariant("Run"), icons::Plus,
                        {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                         .toolTip = runToolTip.Clone()});
    auto describedMade = described.MakeToolBar();
    REQUIRE(describedMade);
    REQUIRE(fixture.bench.Make(describedMade.Value()));
    auto* run = ElementCast<ToolBarButton>(describedMade.Value()->BlockElement(0));
    REQUIRE(run);
    String tip(fixture.bench.allocator);
    REQUIRE(ShownToolBarToolTip(*run, tip));
    CHECK(tip.View() == "Runs the preview");
    REQUIRE(describedMade.Value()->BlockAt(0));
    CHECK(describedMade.Value()->BlockAt(0)->toolTip.IsIdentical(runToolTip));
}

// 툴바 칸 글자와 툴팁(설명 + 단축키)은 명령의 Text를 묶는다(Docs/Design/Localization 9.2c절
// LZ2c1a): 언어가 바뀌면 툴바를 다시 짓지 않아도 새 언어로 풀린다.
TEST(ToolElements_ToolBarTextFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    ToolBarFixture fixture;
    fixture.bench.app.SetTextContextProvider(&provider);
    REQUIRE(fixture.MakeCommands());
    REQUIRE(fixture.set.Add(
        BuildId, MakeTestLocalizedText(BuildLabelId, BuildTextRevision, BuildLabelSource),
        MakeTestLocalizedText(BuildToolTipId, BuildTextRevision, BuildToolTipSource),
        {{.key = input::Key::B, .control = true}, {}}));
    // 묶지 않은 명령의 칸은 접힌다(접힌 칸은 측정되지 않아 다시 보일 때 푼다) — 실행을 묶는다.
    REQUIRE(fixture.commands->Map(BuildId,
                                  {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}));
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    // Slim 기본은 글자를 접으므로 전환을 바로 보려고 글자를 켠다.
    builder.SetLabelVisibility(true);
    builder.AddCommand(BuildId, MenuCheckKind::None, icons::Plus);
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    // 첫 배치가 활성 스타일로 블록을 다시 지을 수 있으니 한 프레임 뒤의 칸을 잡는다.
    REQUIRE(fixture.bench.Frame());
    ToolBarButton* build = fixture.Button(0);
    REQUIRE(build);
    CHECK(build->GetVisibility() == Visibility::Visible);
    TextLabel* label = FindToolBarLabel(*build);
    REQUIRE(label && label->IsTextBound());
    CHECK(label->GetText() == StringView(BuildLabelSource));
    String tip(fixture.bench.allocator);
    REQUIRE(ShownToolBarToolTip(*build, tip));
    CHECK(tip.View() == "Build the lighting (Ctrl+B)");

    const CatalogEntry entries[] = {{BuildLabelId, BuildTextRevision, BuildLabelGerman},
                                    {BuildToolTipId, BuildTextRevision, BuildToolTipGerman}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(fixture.bench.Frame());
    // 툴바를 다시 짓지 않고 같은 칸이 새 언어로 풀린다.
    REQUIRE(fixture.Button(0) == build);
    CHECK(label->GetText() == StringView(BuildLabelGerman));
    REQUIRE(ShownToolBarToolTip(*build, tip));
    CHECK(tip.View() == "Beleuchtung erstellen (Ctrl+B)");
}

// 툴바는 명시 스타일이 없으면 활성 "ToolBar"·"SlimToolBar"를 따른다(Docs/Design/UiToolkit 42.7절
// UWS3c3b): 항목이 바뀌면 버튼·콤보 블록을 새 여백으로 다시 짓고, 위젯 칸은 factory를 다시 부르지
// 않고 그 자리에서 칸 여백·라벨 여백·글자 크기를 고친다. 명시 스타일을 준 툴바와 다른 종류의
// 툴바는 바뀌지 않는다.
TEST(ToolElements_ToolBarFollowsRegisteredStyle) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    Allocator& allocator = fixture.bench.allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<ToolBarStyle>(ToolBarStyleName) &&
            core->Find<ToolBarStyle>(SlimToolBarStyleName));
    fixture.bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(fixture.bench.app.SetAppStyle(CoreStyleName));
    int widgets = 0;
    // 블록이 잘리지 않게 넓은 화면(600)으로 그린다(시험대 기본 폭은 100).
    const auto frame = [&fixture]() noexcept {
        fixture.bench.app.BeginFrame();
        return static_cast<bool>(
            fixture.bench.app.UpdatePaintCache(Geometry::Root({600.0f, 200.0f}, {}), 1));
    };
    ToolBarBuilder builder(allocator, fixture.bench.shaper, fixture.commands, ToolBarKind::Normal);
    builder.AddComboButton(Invariant("Options"), icons::Ellipsis,
                           MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
                               menu.AddEntry(Text::FromValue("Inner"), {});
                               return Result<void>::Success();
                           }));
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddSeparator();
    builder.AddWidget(Invariant("Search"),
                      ToolBarWidgetFactory::CreateLambda(
                          [&widgets](Allocator& owner) noexcept -> Result<SharedPtr<Element>> {
                              ++widgets;
                              auto box = SharedPtr<Frame>::TryMake(owner, owner);
                              if (!box) {
                                  return Result<SharedPtr<Element>>::Failure(box.Error());
                              }

                              box.Value()->SetDesiredSize({60.0f, 20.0f});
                              return Result<SharedPtr<Element>>::Success(box.Value());
                          }));
    ToolBarBuilder fixed(allocator, fixture.bench.shaper, fixture.commands, ToolBarKind::Normal,
                         DefaultToolBarStyle());
    fixed.AddCommand(UndoId, MenuCheckKind::None, icons::Recent);
    ToolBarBuilder slim(allocator, fixture.bench.shaper, fixture.commands, ToolBarKind::Slim);
    slim.AddCommand(UndoId, MenuCheckKind::None, icons::Recent);
    auto made = builder.MakeToolBar();
    auto pinned = fixed.MakeToolBar();
    auto slimBar = slim.MakeToolBar();
    auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    REQUIRE(made && pinned && slimBar && column);
    fixture.toolbar = made.Value();
    REQUIRE(column.Value()->TryAddChild(made.Value()));
    REQUIRE(column.Value()->TryAddChild(pinned.Value()));
    REQUIRE(column.Value()->TryAddChild(slimBar.Value()));
    Element* const initialCombo = fixture.toolbar->BlockElement(0);
    REQUIRE(fixture.bench.Make(column.Value()));
    REQUIRE(frame());
    REQUIRE(frame());
    ToolBar& toolbar = *fixture.toolbar;
    REQUIRE(toolbar.BlockCount() == 4);
    // 기본 단계 항목은 처음 지은 기본값과 같아 다시 짓지 않는다.
    CHECK(toolbar.BlockElement(0) == initialCombo);
    CHECK(toolbar.Style() == *core->Find<ToolBarStyle>(ToolBarStyleName));
    CHECK(slimBar.Value()->Style() == *core->Find<ToolBarStyle>(SlimToolBarStyleName));
    Element* const cell = toolbar.BlockElement(3);
    REQUIRE(cell && cell->ChildCount() == 2);
    auto* labelFrame = ElementCast<Frame>(cell->ChildAt(0));
    REQUIRE(labelFrame && labelFrame->ChildCount() == 1);
    auto* label = ElementCast<TextLabel>(labelFrame->ChildAt(0));
    REQUIRE(label);
    const float labelHeight = label->GetDesiredSize().y;
    CHECK(widgets == 1);
    REQUIRE(toolbar.BlockElement(2) && toolbar.OverflowButton());
    const float separatorWidth = toolbar.BlockElement(2)->GetDesiredSize().x;
    const float overflowWidth = toolbar.OverflowButton()->GetDesiredSize().x;
    // 콤보 메뉴를 연 채 항목이 바뀌어도 배치 중에는 메뉴를 닫지 않고, 다음 프레임에 닫은 뒤 초점을
    // 새 콤보로 옮긴다.
    auto* combo = ElementCast<ToolBarComboButton>(toolbar.BlockElement(0));
    REQUIRE(combo);
    REQUIRE(!toolbar.IsBlockClipped(0));
    REQUIRE(fixture.Click(*combo));
    REQUIRE(frame());
    REQUIRE(combo->IsOpen());

    ToolBarStyle changed = toolbar.Style();
    changed.buttonPadding = {7, 1, 7, 1};
    changed.comboButtonPadding = {3, 4, 3, 4};
    changed.indentedBlockPadding = {11, 1, 2, 3};
    changed.widgetLabelPadding = {5, 0, 9, 0};
    changed.label.font.size += 6;
    changed.separatorThickness += 3;
    const Vec2 expand = changed.wrapButton.expandBrush.imageSize;
    changed.wrapButton.expandBrush.imageSize = {expand.x + 4, expand.y + 4};
    REQUIRE(core->Set<ToolBarStyle>(ToolBarStyleName, changed));
    REQUIRE(frame());
    // 배치 중에는 값만 적는다(블록·메뉴는 그대로).
    CHECK(!(toolbar.Style() == changed));
    CHECK(combo->IsOpen() && toolbar.BlockElement(0) == combo);
    REQUIRE(frame());
    REQUIRE(frame());

    CHECK(toolbar.Style() == changed);
    REQUIRE(toolbar.BlockCount() == 4 && toolbar.BlockElement(0) && toolbar.BlockElement(1));
    REQUIRE(toolbar.BlockElement(0)->GetSlotPlacement() &&
            toolbar.BlockElement(1)->GetSlotPlacement());
    // 버튼 칸은 좌우만 쓴다(UE ToHorizontalMargin), 콤보 칸은 네 변이다.
    CHECK(toolbar.BlockElement(1)->GetSlotPlacement()->padding == Vec4(7, 0, 7, 0));
    CHECK(toolbar.BlockElement(0)->GetSlotPlacement()->padding == Vec4(3, 4, 3, 4));
    CHECK(ElementCast<ToolBarButton>(toolbar.BlockElement(1)) != nullptr);
    REQUIRE(toolbar.OverflowButton() && toolbar.BlockElement(2));
    CHECK(toolbar.BlockElement(2)->GetDesiredSize().x == separatorWidth + 3);
    CHECK(toolbar.OverflowButton()->GetDesiredSize().x > overflowWidth);
    auto* newCombo = ElementCast<ToolBarComboButton>(toolbar.BlockElement(0));
    REQUIRE(newCombo);
    CHECK(!newCombo->IsOpen());
    CHECK(fixture.bench.app.GetFocus(0).Get() == newCombo);
    // 위젯 칸은 같은 요소다(factory를 다시 부르지 않는다).
    CHECK(toolbar.BlockElement(3) == cell && widgets == 1);
    REQUIRE(cell->GetSlotPlacement());
    CHECK(cell->GetSlotPlacement()->padding == Vec4(11, 1, 2, 3));
    CHECK(labelFrame->GetPadding() == Vec4(5, 0, 9, 0));
    CHECK(label->GetDesiredSize().y > labelHeight);
    CHECK(label->GetText() == "Search");
    // 명시 스타일·다른 종류는 그대로다.
    CHECK(pinned.Value()->Style() == DefaultToolBarStyle());
    REQUIRE(pinned.Value()->BlockElement(0) && pinned.Value()->BlockElement(0)->GetSlotPlacement());
    CHECK(pinned.Value()->BlockElement(0)->GetSlotPlacement()->padding ==
          Vec4(DefaultToolBarStyle().buttonPadding.x, 0, DefaultToolBarStyle().buttonPadding.z, 0));
    CHECK(slimBar.Value()->Style() == *core->Find<ToolBarStyle>(SlimToolBarStyleName));
}

// 넘침 메뉴를 연 채 종류 항목이 바뀌어도 배치 중에는 메뉴·자식을 바꾸지 않고(조상 Overlay가 자식을
// 순회 중이다 — 42.7절 UWS3c3b 리뷰 반영), 다음 프레임에 메뉴를 닫고 넘침 버튼을 다시 짓는다.
TEST(ToolElements_ToolBarRestyleClosesOverflowMenuNextFrame) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    Allocator& allocator = fixture.bench.allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<ToolBarStyle>(SlimToolBarStyleName));
    fixture.bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(fixture.bench.app.SetAppStyle(CoreStyleName));
    ToolBarBuilder builder(allocator, fixture.bench.shaper, fixture.commands, ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Recent);
    builder.AddCommand(GridId, MenuCheckKind::None, icons::Search);
    auto made = builder.MakeToolBar();
    auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
    REQUIRE(made && box);
    fixture.toolbar = made.Value();
    REQUIRE(box.Value()->SetWidthOverride(40.0f));
    REQUIRE(box.Value()->SetSlotPlacement({.horizontal = StackAlignment::Start}));
    REQUIRE(box.Value()->TryAddChild(fixture.toolbar));
    REQUIRE(fixture.bench.Make(box.Value()));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(fixture.bench.Frame());
    ToolBar& toolbar = *fixture.toolbar;
    REQUIRE(toolbar.IsOverflowing());
    ToolBarComboButton* overflow = toolbar.OverflowButton();
    REQUIRE(overflow && fixture.Click(*overflow));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(overflow->IsOpen());

    ToolBarStyle changed = *core->Find<ToolBarStyle>(SlimToolBarStyleName);
    changed.buttonPadding.x += 1;
    changed.buttonPadding.z += 1;
    REQUIRE(core->Set<ToolBarStyle>(SlimToolBarStyleName, changed));
    REQUIRE(fixture.bench.Frame());
    CHECK(overflow->IsOpen() && toolbar.OverflowButton() == overflow);
    REQUIRE(fixture.bench.Frame());
    REQUIRE(fixture.bench.Frame());
    CHECK(toolbar.Style() == changed);
    REQUIRE(toolbar.OverflowButton());
    CHECK(!toolbar.OverflowButton()->IsOpen());
    CHECK(toolbar.IsOverflowing());
}

// 스타일 이름을 준 툴바는 종류 항목 대신 그 항목을 따르고, 항목이 바뀌면 다시 짓고, 활성 집합에
// 없는 이름은 종류 항목으로 짓는다(Docs/Design/RocksStrata 44.4.3 1).
TEST(ToolElements_ToolBarFollowsNamedStyle) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    Allocator& allocator = fixture.bench.allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<ToolBarStyle>(StatusBarToolBarStyleName));
    fixture.bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(fixture.bench.app.SetAppStyle(CoreStyleName));
    const auto frame = [&fixture]() noexcept {
        fixture.bench.app.BeginFrame();
        return static_cast<bool>(
            fixture.bench.app.UpdatePaintCache(Geometry::Root({600.0f, 200.0f}, {}), 1));
    };
    const auto make = [&](StringView name) noexcept {
        ToolBarBuilder builder(allocator, fixture.bench.shaper, fixture.commands,
                               ToolBarKind::Slim);
        builder.SetLabelVisibility(false);
        builder.SetStyleName(name);
        builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
        return builder.MakeToolBar();
    };
    auto named = make(StatusBarToolBarStyleName);
    auto missing = make("Missing.ToolBarStyle");
    auto column = SharedPtr<VerticalStack>::TryMake(allocator, allocator);
    REQUIRE(named && missing && column);
    REQUIRE(column.Value()->TryAddChild(named.Value()));
    REQUIRE(column.Value()->TryAddChild(missing.Value()));
    REQUIRE(fixture.bench.Make(column.Value()));
    REQUIRE(frame());
    REQUIRE(frame());
    REQUIRE(frame());
    CHECK(named.Value()->Style() == DefaultStatusBarToolBarStyle());
    // 상태 표시줄 높이 32에 들어간다(아이콘 16 + 단추 여백 4 + 바탕 여백 8).
    CHECK(named.Value()->GetDesiredSize().y == 28.0f);
    CHECK(missing.Value()->Style() == *core->Find<ToolBarStyle>(SlimToolBarStyleName));

    ToolBarStyle changed = DefaultStatusBarToolBarStyle();
    changed.backgroundPadding.x += 3;
    REQUIRE(core->Set<ToolBarStyle>(StatusBarToolBarStyleName, changed));
    REQUIRE(frame());
    REQUIRE(frame());
    CHECK(named.Value()->Style() == changed);
    CHECK(missing.Value()->Style() == *core->Find<ToolBarStyle>(SlimToolBarStyleName));
}

// 상태에 묶인 배지는 단추를 다시 짓지 않고 바뀌고, 빈 그림이면 사라진다. 이미 있던 고정 겹침은
// 그대로다.
TEST(ToolElements_ToolBarBadgeFollowsItsState) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    Allocator& allocator = fixture.bench.allocator;
    ToolBarOverlay badge;
    ToolBarBuilder builder(allocator, fixture.bench.shaper, fixture.commands, ToolBarKind::Slim);
    const auto action = []() noexcept {
        return MenuAction{.execute = Delegate<void()>::CreateLambda([]() noexcept {})};
    };
    builder.SetNextBlockLiveOverlay(
        Delegate<ToolBarOverlay()>::CreateLambda([&badge]() noexcept { return badge; }));
    builder.AddButton(Invariant("Jobs"), icons::Recent, action());
    builder.AddButton(Invariant("Plain"), icons::Plus, action());
    auto toolbar = builder.MakeToolBar();
    REQUIRE(toolbar && fixture.bench.Make(toolbar.Value()));
    const auto frame = [&fixture]() noexcept {
        fixture.bench.app.BeginFrame();
        return static_cast<bool>(
            fixture.bench.app.UpdatePaintCache(Geometry::Root({600.0f, 200.0f}, {}), 1));
    };
    Element* const button = toolbar.Value()->BlockElement(0);
    const Frame* const icon = FindToolBarIcon(*button);
    REQUIRE(icon != nullptr && icon->ChildCount() == 1);
    const Element* const overlay = icon->ChildAt(0);
    REQUIRE(frame());
    CHECK(overlay->GetVisibility() == Visibility::Collapsed);

    badge = {.icon = icons::Plus, .color = ColorRef::FromTheme(ThemeSlot::Warning)};
    REQUIRE(frame());
    CHECK(overlay->GetVisibility() == Visibility::HitTestInvisible);
    const auto* const shown = ElementCast<Frame>(overlay);
    REQUIRE(shown != nullptr);
    CHECK(ShownToolBarIcon(*shown) == icons::Plus);
    REQUIRE(shown->GetStyleBrush().HasValue());
    CHECK(shown->GetStyleBrush()->fill == ColorRef::FromTheme(ThemeSlot::Warning));
    CHECK(toolbar.Value()->BlockAt(0)->ShownOverlay() == badge);

    badge = {};
    REQUIRE(frame());
    CHECK(overlay->GetVisibility() == Visibility::Collapsed);
    CHECK(toolbar.Value()->BlockElement(0) == button);
    const Frame* const plain = FindToolBarIcon(*toolbar.Value()->BlockElement(1));
    REQUIRE(plain != nullptr);
    CHECK(plain->ChildCount() == 0);
}

// 약하게 묶은 대상이 사라지면 겹침을 감추고, 없는 대상을 부르지 않는다.
TEST(ToolElements_ToolBarBadgeHidesWhenItsOwnerIsGone) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    Allocator& allocator = fixture.bench.allocator;
    auto made = SharedPtr<ToolBarOverlay>::TryMake(
        allocator,
        ToolBarOverlay{.icon = icons::Plus, .color = ColorRef::FromTheme(ThemeSlot::Warning)});
    REQUIRE(made);
    SharedPtr<ToolBarOverlay> state = Move(made.Value());
    ToolBarBuilder builder(allocator, fixture.bench.shaper, fixture.commands, ToolBarKind::Slim);
    builder.SetNextBlockLiveOverlay(Delegate<ToolBarOverlay()>::CreateWeakLambda(
        state, [shown = state.Get()]() noexcept { return *shown; }));
    builder.AddButton(Invariant("Jobs"), icons::Recent,
                      MenuAction{.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
    auto toolbar = builder.MakeToolBar();
    REQUIRE(toolbar && fixture.bench.Make(toolbar.Value()));
    const auto frame = [&fixture]() noexcept {
        fixture.bench.app.BeginFrame();
        return static_cast<bool>(
            fixture.bench.app.UpdatePaintCache(Geometry::Root({600.0f, 200.0f}, {}), 1));
    };
    const Frame* const icon = FindToolBarIcon(*toolbar.Value()->BlockElement(0));
    REQUIRE(icon != nullptr && icon->ChildCount() == 1);
    const Element* const overlay = icon->ChildAt(0);
    REQUIRE(frame());
    CHECK(overlay->GetVisibility() == Visibility::HitTestInvisible);

    state.Reset();
    REQUIRE(frame());
    CHECK(overlay->GetVisibility() == Visibility::Collapsed);
    CHECK(toolbar.Value()->BlockAt(0)->ShownOverlay() == ToolBarOverlay{});
}

// 앱에 붙는 순간 이름 스타일과 칸 스타일을 받는다. 첫 프레임에 기본 모양이 보이지 않는다.
TEST(ToolElements_ToolBarTakesItsStyleBeforeTheFirstFrame) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    Allocator& allocator = fixture.bench.allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    fixture.bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(fixture.bench.app.SetAppStyle(CoreStyleName));
    ToolBarBuilder builder(allocator, fixture.bench.shaper, fixture.commands, ToolBarKind::Slim);
    builder.SetStyleName(StatusBarToolBarStyleName);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.SetNextBlockStyle(ToolBarStyleName);
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Recent);
    auto toolbar = builder.MakeToolBar();
    REQUIRE(toolbar);
    CHECK(!(toolbar.Value()->Style() == DefaultStatusBarToolBarStyle()));
    REQUIRE(fixture.bench.Make(toolbar.Value()));
    CHECK(toolbar.Value()->Style() == DefaultStatusBarToolBarStyle());
    CHECK(toolbar.Value()->BlockStyle(0) == DefaultStatusBarToolBarStyle());
    CHECK(toolbar.Value()->BlockStyle(1) == DefaultToolBarStyle());

    const Element* const first = toolbar.Value()->BlockElement(0);
    fixture.bench.app.BeginFrame();
    REQUIRE(fixture.bench.app.UpdatePaintCache(Geometry::Root({600.0f, 200.0f}, {}), 1));
    fixture.bench.app.BeginFrame();
    REQUIRE(fixture.bench.app.UpdatePaintCache(Geometry::Root({600.0f, 200.0f}, {}), 1));
    CHECK(toolbar.Value()->BlockElement(0) == first);
}

// 글자가 있는 상태 표시줄 단추는 정해진 막대 높이에 다 들어가고, 글자와 아이콘이 막대의 세로
// 가운데에 온다. 위아래 여백이 넘치면 글자가 아래로 처진다.
TEST(ToolElements_StatusToolBarCentersItsLabels) {
    constexpr float BarHeight = 32.0f;
    constexpr float Tolerance = 1.0f;
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    Allocator& allocator = fixture.bench.allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    fixture.bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(fixture.bench.app.SetAppStyle(CoreStyleName));
    for (const MenuCheckKind check : {MenuCheckKind::None, MenuCheckKind::Check}) {
        ToolBarBuilder builder(allocator, fixture.bench.shaper, fixture.commands,
                               ToolBarKind::Slim);
        builder.SetStyleName(StatusBarToolBarStyleName);
        builder.AddCommand(check == MenuCheckKind::None ? SaveId : GridId, check, icons::Plus);
        auto toolbar = builder.MakeToolBar();
        auto box = SharedPtr<SizeBox>::TryMake(allocator, allocator);
        REQUIRE(toolbar && box);
        REQUIRE(box.Value()->SetHeightOverride(BarHeight));
        REQUIRE(box.Value()->TryAddChild(toolbar.Value()));
        REQUIRE(fixture.bench.Make(box.Value()));
        for (uint32 frame = 0; frame < 3; ++frame) {
            fixture.bench.app.BeginFrame();
            REQUIRE(fixture.bench.app.UpdatePaintCache(Geometry::Root({400.0f, BarHeight}, {}), 1));
        }

        CHECK(toolbar.Value()->GetDesiredSize().y <= BarHeight);
        const TextLabel* const label = FindToolBarLabel(*toolbar.Value());
        const Frame* const icon = FindToolBarIcon(*toolbar.Value());
        REQUIRE(label != nullptr && icon != nullptr);
        CHECK(label->GetDesiredSize().y <= label->GetGeometry().size.y + Tolerance);
        for (const Element* const part :
             {static_cast<const Element*>(label), static_cast<const Element*>(icon)}) {
            const auto bounds = part->GetGeometry().WindowBounds();
            REQUIRE(bounds);
            const float middle = (bounds.Value().min.y + bounds.Value().max.y) / 2.0f;
            CHECK(math::Abs(middle - BarHeight / 2.0f) <= Tolerance);
        }
    }
}

// 칸 스타일 이름은 그 블록 칸만 바꾸고(구분선은 툴바 스타일), 못 찾은 이름은 툴바 스타일로 짓고,
// 스타일 집합의 그 이름이 바뀌면 다음 프레임에 칸을 다시 짓는다(Docs/Design/RocksStrata 44.4.1 1).
TEST(ToolElements_ToolBarBlockStyleAppliesToItsCell) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    Allocator& allocator = fixture.bench.allocator;
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(registry);
    StyleSet* core = registry.Value()->FindSet(CoreStyleName).Get();
    REQUIRE(core && core->Find<ToolBarStyle>(SlimToolBarStyleName));
    constexpr StringView blockStyleName = "Test.BlockStyle";
    ToolBarStyle blockStyle = *core->Find<ToolBarStyle>(SlimToolBarStyleName);
    blockStyle.buttonPadding = {9, 0, 9, 0};
    REQUIRE(core->Set<ToolBarStyle>(blockStyleName, blockStyle));
    fixture.bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(fixture.bench.app.SetAppStyle(CoreStyleName));
    const auto frame = [&fixture]() noexcept {
        fixture.bench.app.BeginFrame();
        return static_cast<bool>(
            fixture.bench.app.UpdatePaintCache(Geometry::Root({600.0f, 200.0f}, {}), 1));
    };
    ToolBarBuilder builder(allocator, fixture.bench.shaper, fixture.commands, ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    builder.SetNextBlockStyle(blockStyleName);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    // 구분선은 이름을 받지 않고 다음 블록으로 넘긴다.
    builder.SetNextBlockStyle("Missing.BlockStyle");
    builder.AddSeparator();
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Recent);
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Search);
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    REQUIRE(frame());
    REQUIRE(frame());
    REQUIRE(frame());
    ToolBar& toolbar = *fixture.toolbar;
    REQUIRE(toolbar.BlockCount() == 4);
    CHECK(toolbar.BlockStyleName(0) == blockStyleName);
    CHECK(toolbar.BlockStyleName(1).IsEmpty());
    CHECK(toolbar.BlockStyleName(2) == "Missing.BlockStyle");
    CHECK(toolbar.BlockStyleName(3).IsEmpty());
    CHECK(toolbar.BlockStyleName(9).IsEmpty());
    CHECK(toolbar.BlockStyle(0) == blockStyle);
    CHECK(toolbar.BlockStyle(1) == toolbar.Style());
    CHECK(toolbar.BlockStyle(2) == toolbar.Style());
    CHECK(toolbar.BlockStyle(3) == toolbar.Style());
    REQUIRE(toolbar.BlockElement(0) && toolbar.BlockElement(0)->GetSlotPlacement());
    REQUIRE(toolbar.BlockElement(3) && toolbar.BlockElement(3)->GetSlotPlacement());
    CHECK(toolbar.BlockElement(0)->GetSlotPlacement()->padding == Vec4(9, 0, 9, 0));
    const Vec4 toolbarPadding = toolbar.BlockElement(3)->GetSlotPlacement()->padding;
    CHECK(toolbarPadding ==
          Vec4(toolbar.Style().buttonPadding.x, 0, toolbar.Style().buttonPadding.z, 0));
    REQUIRE(toolbar.BlockElement(2) && toolbar.BlockElement(2)->GetSlotPlacement());
    CHECK(toolbar.BlockElement(2)->GetSlotPlacement()->padding == toolbarPadding);

    // 이름의 스타일이 바뀌면 그 칸만 다시 짓는다.
    blockStyle.buttonPadding = {4, 0, 4, 0};
    REQUIRE(core->Set<ToolBarStyle>(blockStyleName, blockStyle));
    REQUIRE(frame());
    REQUIRE(frame());
    REQUIRE(frame());
    CHECK(toolbar.BlockStyle(0) == blockStyle);
    REQUIRE(toolbar.BlockElement(0) && toolbar.BlockElement(0)->GetSlotPlacement());
    CHECK(toolbar.BlockElement(0)->GetSlotPlacement()->padding == Vec4(4, 0, 4, 0));
    REQUIRE(toolbar.BlockElement(3) && toolbar.BlockElement(3)->GetSlotPlacement());
    CHECK(toolbar.BlockElement(3)->GetSlotPlacement()->padding == toolbarPadding);
}

// 글자 보이기는 다음 블록 하나에만 가고 툴바의 값보다 먼저다. 구분선은 넘기고, 빠진 블록은
// 버린다(Docs/Design/RocksStrata 51.6절).
TEST(ToolElements_ToolBarNextBlockLabelVisibility) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.SetNextBlockLabelVisibility(true);
    builder.AddSeparator();
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Recent);
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Search);
    // 라벨도 아이콘도 없는 버튼은 빠진다. 그 값은 다음 블록에 넘어가지 않는다.
    builder.SetNextBlockLabelVisibility(true);
    builder.AddButton({}, {}, {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
    builder.AddCommand(UndoId, MenuCheckKind::None, icons::Search);
    auto made = builder.MakeToolBar();
    REQUIRE(made);
    fixture.toolbar = made.Value();
    REQUIRE(fixture.bench.Make(fixture.toolbar));
    const ToolBar& toolbar = *fixture.toolbar;
    REQUIRE(toolbar.BlockCount() == 5);
    CHECK(!toolbar.BlockAt(0)->labelVisibility);
    CHECK(!toolbar.BlockAt(1)->labelVisibility);
    REQUIRE(toolbar.BlockAt(2)->labelVisibility);
    CHECK(toolbar.BlockAt(2)->labelVisibility.Value());
    CHECK(!toolbar.BlockAt(3)->labelVisibility);
    CHECK(!toolbar.BlockAt(4)->labelVisibility);
    // 보이지 않는 글자도 레이블은 만들고 접어 둔다.
    const auto label = [&toolbar](usize index) noexcept -> TextLabel* {
        Element* element = toolbar.BlockElement(index);
        TextLabel* found = element != nullptr ? FindToolBarLabel(*element) : nullptr;
        return found != nullptr && found->GetVisibility() != Visibility::Collapsed ? found
                                                                                   : nullptr;
    };
    CHECK(label(0) == nullptr);
    REQUIRE(label(2) != nullptr);
    CHECK(label(2)->GetText() == "Undo");
    CHECK(label(3) == nullptr);
    CHECK(label(4) == nullptr);
}

// 겹침 아이콘은 블록과 넘침 메뉴 항목에 실리고, 콤보 canExecute가 거짓이면 콤보와 넘침 하위 메뉴가
// 꺼진다(44.4.1 1·5).
TEST(ToolElements_ToolBarOverlayAndComboEnabled) {
    ToolBarFixture fixture;
    REQUIRE(fixture.MakeCommands());
    bool comboEnabled = false;
    const ColorRef green = ColorRef::FromTheme(ThemeSlot::AccentGreen);
    const auto comboFill = []() noexcept {
        return MenuFill::CreateLambda([](MenuBuilder& menu) noexcept {
            menu.AddEntry(Text::FromValue("Inner"), {});
            return Result<void>::Success();
        });
    };
    const auto comboCanExecute = [&comboEnabled]() noexcept {
        return Delegate<bool()>::CreateLambda([&comboEnabled]() noexcept { return comboEnabled; });
    };
    // 넘침 툴바는 블록이 모두 잘리게 좁히고(넘침 메뉴 확인), 콤보 하나짜리 툴바는 넘치지 않게
    // 둔다(보이는 콤보의 켜짐 확인).
    ToolBarBuilder builder(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                           ToolBarKind::Slim);
    builder.SetLabelVisibility(false);
    builder.AddComboButton(Invariant("Options"), icons::Ellipsis, comboFill(),
                           Invariant("Options tip"), comboCanExecute());
    builder.SetNextBlockOverlay(icons::Plus, green);
    builder.AddButton(Invariant("Add"), icons::Copy,
                      {.execute = Delegate<void()>::CreateLambda([]() noexcept {})});
    // 액션의 겹침도 블록으로 옮겨진다.
    builder.AddButton(Invariant("Badge"), icons::Copy,
                      {.execute = Delegate<void()>::CreateLambda([]() noexcept {}),
                       .icon = icons::Copy,
                       .overlayIcon = icons::Check,
                       .overlayColor = green});
    builder.AddCommand(SaveId, MenuCheckKind::None, icons::Plus);
    builder.SetNextBlockDownArrow(false);
    builder.AddComboButton(Invariant("More"), icons::Ellipsis, comboFill(), Invariant("More tip"),
                           comboCanExecute());
    ToolBarBuilder solo(fixture.bench.allocator, fixture.bench.shaper, fixture.commands,
                        ToolBarKind::Slim);
    solo.SetLabelVisibility(false);
    solo.AddComboButton(Invariant("Solo"), icons::Ellipsis, comboFill(), Invariant("Solo tip"),
                        comboCanExecute());
    auto made = builder.MakeToolBar();
    auto soloBar = solo.MakeToolBar();
    auto box = SharedPtr<SizeBox>::TryMake(fixture.bench.allocator, fixture.bench.allocator);
    auto column =
        SharedPtr<VerticalStack>::TryMake(fixture.bench.allocator, fixture.bench.allocator);
    REQUIRE(made && soloBar && box && column);
    fixture.toolbar = made.Value();
    // 열이 폭 상자를 늘리지 않게 왼쪽에 둔다.
    REQUIRE(box.Value()->SetSlotPlacement({.horizontal = StackAlignment::Start}));
    REQUIRE(box.Value()->TryAddChild(fixture.toolbar));
    REQUIRE(column.Value()->TryAddChild(box.Value()));
    REQUIRE(column.Value()->TryAddChild(soloBar.Value()));
    REQUIRE(fixture.bench.Make(column.Value()));
    ToolBar& toolbar = *fixture.toolbar;
    REQUIRE(toolbar.BlockCount() == 5);
    REQUIRE(toolbar.BlockElement(0) && toolbar.OverflowButton());
    // 넘침 버튼과 첫 블록 절반만 들어가는 폭이라 첫 블록부터 모두 잘린다(블록 폭은 테마에 따라
    // 달라 재서 정한다).
    const float clippedWidth = toolbar.OverflowButton()->SlotDesiredSize().x +
                               toolbar.BlockElement(0)->SlotDesiredSize().x * 0.5f;
    REQUIRE(box.Value()->SetWidthOverride(clippedWidth));
    REQUIRE(fixture.bench.Frame());
    REQUIRE(toolbar.IsBlockClipped(0) && toolbar.IsBlockClipped(4));
    CHECK(toolbar.BlockAt(0)->overlayIcon == VectorImageKey{});
    CHECK(toolbar.BlockAt(1)->overlayIcon == icons::Plus &&
          toolbar.BlockAt(1)->overlayColor == green);
    // 겹침은 그 블록 하나만이다.
    CHECK(toolbar.BlockAt(2)->overlayIcon == icons::Check);
    CHECK(toolbar.BlockAt(3)->overlayIcon == VectorImageKey{});
    // SetNextBlockDownArrow(false)도 다음 블록 하나만이다.
    CHECK(toolbar.BlockAt(0)->downArrow && !toolbar.BlockAt(4)->downArrow);
    CHECK(toolbar.BlockAt(4)->overlayIcon == VectorImageKey{});
    REQUIRE(soloBar.Value()->BlockCount() == 1 && !soloBar.Value()->IsOverflowing());
    auto* combo = ElementCast<ToolBarComboButton>(soloBar.Value()->BlockElement(0));
    REQUIRE(combo);
    CHECK(!combo->IsEnabled());
    comboEnabled = true;
    REQUIRE(fixture.bench.Frame());
    CHECK(combo->IsEnabled());
    comboEnabled = false;
    REQUIRE(fixture.bench.Frame());
    CHECK(!combo->IsEnabled());

    ToolBarComboButton* overflow = toolbar.OverflowButton();
    REQUIRE(overflow && fixture.Click(*overflow));
    REQUIRE(fixture.bench.Frame());
    auto* panel = StaticElementCast<MenuPanel>(overflow->MenuContent());
    REQUIRE(panel && panel->ChildCount() == 5);
    auto* options = panel->FindRow(panel->ChildAt(0));
    auto* add = panel->FindRow(panel->ChildAt(1));
    auto* more = panel->FindRow(panel->ChildAt(4));
    REQUIRE(options && add && more);
    CHECK(options->LabelText() == "Options" && options->HasSubMenu() && !options->IsEnabled());
    CHECK(add->LabelText() == "Add");
    CHECK(add->OverlayIcon() == icons::Plus && add->OverlayColor() == green);
    CHECK(more->LabelText() == "More" && more->HasSubMenu() && !more->IsEnabled());
}

} // namespace rocks::ui
