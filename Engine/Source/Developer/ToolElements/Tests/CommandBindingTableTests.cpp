#include <Core/Memory/SystemAllocator.h>
#include <Localization/CodeTextId.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/CommandBindingTable.h>
#include <ToolElements/Controls/CommandBindingRow.h>
#include <ToolElements/PropertyGrid/PropertyGridRowIndent.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiCore/StyleRegistry.h>
#include <UiCore/StyleSet.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/Styles/MetricStyles.h>
#include <UiCore/ManualClock.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Tests/BasicsBench.h>
#include <UiFramework/Tests/TextContextTestSupport.h>
#include <UiFramework/Text/TextLabel.h>

// 단축키 칸·표 시험이다(Docs/Design/UiToolkit 34.6·34.7절 — UE SChordEditBox·단축키 편집기): 누르는
// 동안 보조 키 표시와 즉시 확정, Escape 지정, 지우기 버튼, 충돌 팝업(Override는 다른 명령의 그 칸만
// 비움, 닫힘은 바꾸지 않음), 표 검색 토큰·범주 접기·묶음 접기·디테일 모양 들여쓰기·되돌리기·Reset
// All.

namespace rocks::ui {

namespace {

constexpr float ChordTestFontSize = 10.0f;
constexpr Vec2 ChordTestView{1200, 600};
constexpr Guid SaveCommand{0x4342, 1};
constexpr Guid OpenCommand{0x4342, 2};
constexpr Guid FindCommand{0x4342, 3};
// 번역되는 명령 둘(원문 Alpha·Beta, 독일어 Zulu·Anton — 언어가 바뀌면 순서가 뒤집힌다)과 범주
// (Tools, 독일어 Werkzeuge)다.
constexpr Guid AlphaCommand{0x4342, 6};
constexpr Guid BetaCommand{0x4342, 7};
constexpr uint64 LocalizedTableTextHigh = 0x4C5A32433142424EULL;
constexpr TextId AlphaLabelId{LocalizedTableTextHigh, 1};
constexpr TextId BetaLabelId{LocalizedTableTextHigh, 2};
constexpr TextId ToolsCategoryId{LocalizedTableTextHigh, 3};
constexpr TextId AlphaDescriptionId{LocalizedTableTextHigh, 4};
constexpr TextId GroupBundleId{LocalizedTableTextHigh, 5};
// 범주 묶기 시험의 명령이다(글자만 같은 다른 범주 Gamma, 빈 범주 두 형태 Delta·Epsilon).
constexpr Guid GammaCommand{0x4342, 8};
constexpr Guid DeltaCommand{0x4342, 9};
constexpr Guid EpsilonCommand{0x4342, 10};
constexpr uint64 LocalizedTableRevision = 1;

struct ChordBench {
    explicit ChordBench(Allocator& allocator) noexcept
        : set(allocator), bindings(allocator), app(allocator) {
    }

    // content를 시험 창에 놓는다. 칸 시험은 왼쪽 위 제 크기로 놓는다(창 전체로 늘리면 아래 팝업이
    // 창 밖에 놓인다) — 표 시험은 창을 채운다.
    bool Make(Allocator& allocator, const SharedPtr<Element>& content,
              StackAlignment align = StackAlignment::Fill) noexcept {
        const KeyChord ctrlS{.key = input::Key::S, .control = true};
        const KeyChord ctrlO{.key = input::Key::O, .control = true};
        if (!set.Add(SaveCommand, Invariant("Save"), Invariant("Save the level"),
                     {ctrlS, {.key = input::Key::F2}}, Invariant("Level"), Invariant("File")) ||
            !set.Add(OpenCommand, Invariant("Open"), Invariant("Open a level"), {ctrlO, {}},
                     Invariant("Level"), Invariant("File")) ||
            !set.Add(FindCommand, Invariant("Find"), Invariant("Find anything"), {},
                     Invariant("Editor")) ||
            !bindings.Register(set)) {
            return false;
        }

        app.SetClock(clock.Function());
        auto host = SharedPtr<Overlay>::TryMake(allocator, allocator);
        if (!content->SetSlotPlacement({.horizontal = align, .vertical = align}) || !host ||
            !host.Value()->TryAddChild(content)) {
            return false;
        }

        app.SetRoot(host.Value());
        return Frame();
    }

    bool Frame() noexcept {
        clock.Advance(0);
        app.BeginFrame();
        return static_cast<bool>(app.UpdatePaintCache(Geometry::Root(ChordTestView, {}), 1));
    }

    bool Click(const Element& element) noexcept {
        const Vec2 at = element.GetGeometry().render.Apply(element.GetGeometry().size * 0.5f);
        return app.RoutePointer({PointerEventType::Down, at}).IsOk() &&
               app.RoutePointer({PointerEventType::Up, at}).IsOk();
    }

    void Press(input::Key key) noexcept {
        (void)app.RouteKey(0, input::InputEvent::KeyDown(key));
    }

    void Release(input::Key key) noexcept {
        (void)app.RouteKey(0, input::InputEvent::KeyUp(key));
    }

    CommandChords Chords(Guid id) const noexcept {
        return bindings.Chords(*set.Find(id));
    }

    ManualClock clock;
    CommandSet set;
    BindingManager bindings;
    Application app;
};

// element 아래(자신 포함)에서 text를 보이는 첫 레이블이다(없으면 null).
TextLabel* FindLabelShowing(Element& element, StringView text) noexcept {
    if (TextLabel* label = ElementCast<TextLabel>(&element); label && label->GetText() == text) {
        return label;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (TextLabel* found = FindLabelShowing(*element.ChildAt(i), text)) {
            return found;
        }
    }

    return nullptr;
}

// element 아래(자신 포함) 첫 레이블이다(없으면 null).
TextLabel* FindFirstLabel(Element& element) noexcept {
    if (TextLabel* label = ElementCast<TextLabel>(&element)) {
        return label;
    }

    for (usize i = 0; i < element.ChildCount(); ++i) {
        if (TextLabel* found = FindFirstLabel(*element.ChildAt(i))) {
            return found;
        }
    }

    return nullptr;
}

// 벤치 셋의 묶음 "File"(범주 Level — Save·Open)을 펴고 한 프레임 돈다(묶음은 처음에 접혀 있다).
bool ExpandFileGroup(CommandBindingTable& table, ChordBench& bench) noexcept {
    return table.SetBundleExpanded(Invariant("Level"), Invariant("File"), true).IsOk() &&
           bench.Frame();
}

// 행 요소다(명령 행 line·목록 자식 — 표의 행은 모두 CommandBindingRow다).
const CommandBindingRow* AsRow(const Element* element) noexcept {
    return element ? ElementCast<CommandBindingRow>(const_cast<Element*>(element)) : nullptr;
}

// 요소 왼쪽 위의 창 x다.
float LeftOf(const Element& element) noexcept {
    return element.GetGeometry().render.Apply(Vec2{}).x;
}

// 보이는 행에서 command의 자리다(없으면 IndexNone).
usize RowIndex(const CommandBindingTable& table, Guid command) noexcept {
    const auto rows = table.VisibleRows();
    for (usize i = 0; i < rows.Size(); ++i) {
        if (rows[i].command == command) {
            return i;
        }
    }

    return IndexNone;
}

// text를 원문 문맥으로 푼 글자가 expected인지다(단축키 글자는 Format 이력이라 원문 패턴으로 보지
// 않는다 — Docs/Design/Localization 8.5절 LZ3k3b).
bool ChordTestSourceIs(const Text& text, StringView expected) noexcept {
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

} // namespace

TEST(ToolElements_ChordEditBoxCapturesShowsHeldKeysAndClears) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto chord = SharedPtr<ChordEditBox>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && chord);
    ChordBench bench(allocator);
    REQUIRE(chord.Value()->Initialize(ChordTestFontSize));
    REQUIRE(bench.Make(allocator, chord.Value(), StackAlignment::Start));
    REQUIRE(chord.Value()->Bind(bench.bindings, bench.set, FindCommand, CommandPrimarySlot));
    REQUIRE(bench.Frame());
    CHECK(chord.Value()->DefaultAccessibleText().SourcePattern() == ChordUnboundText.Source());
    CHECK(chord.Value()->ClearButton()->GetVisibility() == Visibility::Hidden);

    // 누르면 편집, 보조 키는 누르는 동안 보이고 일반 키에서 즉시 확정한다(충돌 없음).
    REQUIRE(bench.Click(*chord.Value()));
    REQUIRE(chord.Value()->IsEditing());
    bench.Press(input::Key::LeftControl);
    CHECK(ChordTestSourceIs(chord.Value()->DefaultAccessibleText(), "Ctrl+"));
    bench.Press(input::Key::K);
    bench.Release(input::Key::LeftControl);
    CHECK(!chord.Value()->IsEditing());
    CHECK((bench.Chords(FindCommand).primary == KeyChord{.key = input::Key::K, .control = true}));
    CHECK(ChordTestSourceIs(chord.Value()->DefaultAccessibleText(), "Ctrl+K"));
    REQUIRE(bench.Frame());
    CHECK(chord.Value()->ClearButton()->GetVisibility() == Visibility::Visible);

    // Escape도 단축키로 받는다(UE와 같다).
    REQUIRE(bench.Click(*chord.Value()));
    bench.Press(input::Key::Escape);
    CHECK((bench.Chords(FindCommand).primary == KeyChord{.key = input::Key::Escape}));

    // 지우기 버튼은 칸을 비운다.
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(*chord.Value()->ClearButton()));
    CHECK(bench.Chords(FindCommand).primary == KeyChord{});
    bench.app.Shutdown();
}

TEST(ToolElements_ChordEditBoxConflictOverridesOnlyTheMatchingSlot) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto chord = SharedPtr<ChordEditBox>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && chord);
    ChordBench bench(allocator);
    REQUIRE(chord.Value()->Initialize(ChordTestFontSize));
    REQUIRE(bench.Make(allocator, chord.Value(), StackAlignment::Start));
    REQUIRE(chord.Value()->Bind(bench.bindings, bench.set, OpenCommand, CommandPrimarySlot));
    REQUIRE(bench.Frame());
    const KeyChord ctrlO{.key = input::Key::O, .control = true};
    const KeyChord ctrlS{.key = input::Key::S, .control = true};

    // 충돌이면 확정하지 않고 팝업을 연다. 팝업이 그냥 닫히면 바뀌지 않는다.
    REQUIRE(bench.Click(*chord.Value()));
    bench.Press(input::Key::LeftControl);
    bench.Press(input::Key::S);
    bench.Release(input::Key::LeftControl);
    REQUIRE(bench.Frame());
    CHECK(chord.Value()->IsOpen() && chord.Value()->PendingChord());
    CHECK(bench.Chords(OpenCommand).primary == ctrlO);
    // 팝업은 초점과 함께 열리고, Escape는 단축키가 아니라 팝업 닫기다(바뀌지 않음).
    CHECK(bench.app.GetFocus(0).Get() != chord.Value().Get());
    bench.Press(input::Key::Escape);
    REQUIRE(bench.Frame());
    CHECK(!chord.Value()->IsOpen() && !chord.Value()->IsEditing());
    CHECK(bench.Chords(OpenCommand).primary == ctrlO);
    CHECK(bench.Chords(SaveCommand).primary == ctrlS);

    // Override: Save의 주 칸만 비우고(보조 F2는 그대로) Open에 지정한다.
    REQUIRE(bench.Click(*chord.Value()));
    bench.Press(input::Key::LeftControl);
    bench.Press(input::Key::S);
    bench.Release(input::Key::LeftControl);
    REQUIRE(bench.Frame());
    REQUIRE(chord.Value()->IsOpen());
    REQUIRE(bench.Frame());
    Button* overrideButton = chord.Value()->OverrideButton();
    REQUIRE(overrideButton);
    int changes = 0;
    auto counted = bench.bindings.AddOnChanged(
        BindingManager::ChangedHandler::CreateLambda([&changes]() noexcept { ++changes; }));
    REQUIRE(counted);
    REQUIRE(bench.Click(*overrideButton));
    CHECK(changes == 1);
    bench.bindings.RemoveOnChanged(counted.Value());
    CHECK(bench.Chords(OpenCommand).primary == ctrlS);
    CHECK(bench.Chords(SaveCommand).primary == KeyChord{});
    CHECK((bench.Chords(SaveCommand).secondary == KeyChord{.key = input::Key::F2}));
    CHECK(!chord.Value()->IsEditing());
    bench.app.Shutdown();
}

TEST(ToolElements_CommandBindingTableFiltersCollapsesAndResets) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto table = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, Platform{});
    REQUIRE(shaper && table);
    ChordBench bench(allocator);
    const CommandSet* sets[] = {&bench.set};
    REQUIRE(bench.Make(allocator, table.Value()));
    REQUIRE(table.Value()->Initialize(ChordTestFontSize, bench.bindings, sets));
    REQUIRE(bench.Frame());
    CommandBindingTable& view = *table.Value();
    // 묶음 "File"은 접힌 채 시작한다(UE AddGroup) — 펴면 Save·Open이 보인다.
    CHECK(view.VisibleRows().Size() == 1);
    REQUIRE(ExpandFileGroup(view, bench));
    CHECK(view.VisibleRows().Size() == 3);
    // 목록 역할은 안쪽 목록이 갖는다(틀은 이름이 없으면 접근성 트리에서 빠진다).
    CHECK(view.GetAccessibleRole() == AccessibleRole::Group);

    // 낱말(이름·설명), keybind:"…" 정확 일치, unbound, context:.
    REQUIRE(view.SetSearchText("level"));
    CHECK(view.VisibleRows().Size() == 2);
    REQUIRE(view.SetSearchText("keybind:\"Ctrl+S\""));
    REQUIRE(view.VisibleRows().Size() == 1);
    CHECK(view.VisibleRows()[0].command == SaveCommand);
    REQUIRE(view.SetSearchText("unbound"));
    REQUIRE(view.VisibleRows().Size() == 1);
    CHECK(view.VisibleRows()[0].command == FindCommand);
    REQUIRE(view.SetSearchText("context:Editor"));
    CHECK(view.VisibleRows().Size() == 1);
    REQUIRE(view.SetSearchText({}));

    // 범주 접기는 다음 프레임에 반영된다(누른 머리 행을 그 콜백에서 지우지 않는다).
    REQUIRE(view.SetCategoryExpanded(Invariant("Level"), false));
    REQUIRE(bench.Frame());
    CHECK(view.VisibleRows().Size() == 1);
    REQUIRE(view.SetCategoryExpanded(Invariant("Level"), true));
    REQUIRE(bench.Frame());
    REQUIRE(view.VisibleRows().Size() == 3);

    // 바인딩이 바뀌면 되돌리기가 보이고, 누르면 기본값이다. Reset All은 모두 지운다.
    REQUIRE(bench.bindings.SetChord(*bench.set.Find(FindCommand), CommandPrimarySlot,
                                    {.key = input::Key::F9}));
    const CommandBindingTable::CommandRow* find = view.FindRow(FindCommand);
    REQUIRE(find && find->reset->Differs());
    CHECK(ChordTestSourceIs(find->primary->DefaultAccessibleText(), "F9"));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(*find->reset));
    CHECK(bench.Chords(FindCommand).primary == KeyChord{} && !find->reset->Differs());
    REQUIRE(bench.bindings.SetChord(*bench.set.Find(SaveCommand), CommandPrimarySlot, {}));
    view.ResetAll();
    CHECK(!bench.bindings.DiffersFromDefault(*bench.set.Find(SaveCommand)));
    bench.app.Shutdown();
}

// keybind: 검색은 보이는 단축키 글자(KeyChordText)와 견준다 — 설정 파일 식별자(InputName)는 맞지
// 않는다(Docs/Design/Localization 8.5절 LZ3k3b).
TEST(ToolElements_CommandBindingTableSearchesShownChordText) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto table = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, Platform{});
    REQUIRE(shaper && table);
    ChordBench bench(allocator);
    const CommandSet* sets[] = {&bench.set};
    REQUIRE(bench.Make(allocator, table.Value()));
    REQUIRE(table.Value()->Initialize(ChordTestFontSize, bench.bindings, sets));
    REQUIRE(bench.Frame());
    CommandBindingTable& view = *table.Value();
    REQUIRE(bench.bindings.SetChord(*bench.set.Find(FindCommand), CommandPrimarySlot,
                                    {.key = input::Key::NumpadEnter}));
    REQUIRE(bench.Frame());

    REQUIRE(view.SetSearchText("keybind:\"Num Enter\""));
    REQUIRE(view.VisibleRows().Size() == 1);
    CHECK(view.VisibleRows()[0].command == FindCommand);
    REQUIRE(view.SetSearchText("keybind:NumpadEnter"));
    CHECK(view.VisibleRows().Size() == 0);
    bench.app.Shutdown();
}

// 이름의 글자가 그대로여도 순서는 그 창의 언어를 따른다(Localization 5.11절): 스웨덴어의 Ö는 Z
// 뒤다.
TEST(ToolElements_CommandBindingTableSortsInTheHostLanguage) {
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto table = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, Platform{});
    REQUIRE(shaper && table);
    ChordBench bench(allocator);
    bench.app.SetTextContextProvider(&provider);
    const Text tools = MakeTestLocalizedText(ToolsCategoryId, LocalizedTableRevision, "Tools");
    REQUIRE(bench.set.Add(AlphaCommand,
                          MakeTestLocalizedText(AlphaLabelId, LocalizedTableRevision, "Zoom"), {},
                          {}, tools));
    REQUIRE(bench.set.Add(BetaCommand,
                          MakeTestLocalizedText(BetaLabelId, LocalizedTableRevision, "\u00D6ppna"),
                          {}, {}, tools));
    const CommandSet* sets[] = {&bench.set};
    REQUIRE(bench.Make(allocator, table.Value()));
    REQUIRE(table.Value()->Initialize(ChordTestFontSize, bench.bindings, sets));
    REQUIRE(bench.Frame());
    CommandBindingTable& view = *table.Value();
    CHECK(RowIndex(view, BetaCommand) + 1 == RowIndex(view, AlphaCommand));

    provider.Set(MakeTestTextContext("sv", {}));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(RowIndex(view, AlphaCommand) + 1 == RowIndex(view, BetaCommand));
    bench.app.Shutdown();
}

// 단축키 표는 그 창의 언어를 따른다(Docs/Design/Localization 9.2c절 LZ2c1b): 언어가 바뀌면
// 이름·범주 머리·이름 툴팁이 새 언어로 보이고 정렬·검색이 번역 글자를 따른다. 접은 범주는 Text
// 같음이라 접힌 채이고, 푼 글자가 같으면 행을 다시 짓지 않는다. chord 충돌 문구는 명령 이름을 그
// 창의 언어로 보인다.
TEST(ToolElements_CommandBindingTableFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto table = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, Platform{});
    REQUIRE(shaper && table);
    ChordBench bench(allocator);
    bench.app.SetTextContextProvider(&provider);
    const Text tools = MakeTestLocalizedText(ToolsCategoryId, LocalizedTableRevision, "Tools");
    const KeyChord ctrlK{.key = input::Key::K, .control = true};
    REQUIRE(bench.set.Add(
        AlphaCommand, MakeTestLocalizedText(AlphaLabelId, LocalizedTableRevision, "Alpha"),
        MakeTestLocalizedText(AlphaDescriptionId, LocalizedTableRevision, "Runs alpha"),
        {ctrlK, {}}, tools));
    const Text group = MakeTestLocalizedText(GroupBundleId, LocalizedTableRevision, "Group");
    REQUIRE(bench.set.Add(BetaCommand,
                          MakeTestLocalizedText(BetaLabelId, LocalizedTableRevision, "Beta"), {},
                          {}, tools, group));
    const CommandSet* sets[] = {&bench.set};
    REQUIRE(bench.Make(allocator, table.Value()));
    REQUIRE(table.Value()->Initialize(ChordTestFontSize, bench.bindings, sets));
    REQUIRE(bench.Frame());
    CommandBindingTable& view = *table.Value();
    REQUIRE(view.SetBundleExpanded(tools, group, true));
    REQUIRE(bench.Frame());
    CHECK(RowIndex(view, AlphaCommand) + 1 == RowIndex(view, BetaCommand));
    // 처음 붙을 때 같은 문맥으로 다시 풀어도 행을 다시 짓지 않는다.
    REQUIRE(view.FindRow(AlphaCommand));
    const Element* firstLine = view.FindRow(AlphaCommand)->line.Get();
    REQUIRE(bench.Frame());
    REQUIRE(view.FindRow(AlphaCommand));
    CHECK(view.FindRow(AlphaCommand)->line.Get() == firstLine);

    // 접은 범주는 언어가 바뀌어도 접힌 채다(머리는 새 언어).
    REQUIRE(view.SetCategoryExpanded(tools, false));
    REQUIRE(bench.Frame());
    CHECK(!view.FindRow(AlphaCommand) && !view.FindRow(BetaCommand));
    CHECK(FindLabelShowing(view, BindingResetAllLabel.Source()) != nullptr);
    const CatalogEntry entries[] = {
        {AlphaLabelId, LocalizedTableRevision, "Zulu"},
        {BetaLabelId, LocalizedTableRevision, "Anton"},
        {ToolsCategoryId, LocalizedTableRevision, "Werkzeuge"},
        {AlphaDescriptionId, LocalizedTableRevision, "Startet alpha"},
        {GroupBundleId, LocalizedTableRevision, "Gruppe"},
        {CodeKeyTextId(BindingResetAllLabel.Key()),
         CodeTextSourceRevision(BindingResetAllLabel.Source()), "Alles zuruecksetzen"},
        {CodeKeyTextId(ChordTypeHint.Key()), CodeTextSourceRevision(ChordTypeHint.Source()),
         "Neue Belegung tippen"},
        {CodeKeyTextId(ChordUnboundText.Key()), CodeTextSourceRevision(ChordUnboundText.Source()),
         "Nicht belegt"}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    // 언어 전환은 측정 중에 알고 행은 다음 프레임에 다시 짓는다.
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(!view.FindRow(AlphaCommand) && !view.FindRow(BetaCommand));
    CHECK(FindLabelShowing(view, "Werkzeuge") != nullptr);
    CHECK(FindLabelShowing(view, "Tools") == nullptr);
    // 부품 문구(Reset All)도 같은 레이블이 새 언어다(LZ2c3a).
    CHECK(FindLabelShowing(view, "Alles zuruecksetzen") != nullptr);
    CHECK(FindLabelShowing(view, BindingResetAllLabel.Source()) == nullptr);

    // 펴면 번역 글자 순서(묶음 Gruppe → Zulu)이고 이름·묶음 머리·툴팁이 새 언어다.
    REQUIRE(view.SetCategoryExpanded(tools, true));
    REQUIRE(bench.Frame());
    CHECK(FindLabelShowing(view, "Gruppe") != nullptr);
    CHECK(RowIndex(view, BetaCommand) + 1 == RowIndex(view, AlphaCommand));
    const CommandBindingTable::CommandRow* alpha = view.FindRow(AlphaCommand);
    REQUIRE(alpha && alpha->line);
    // 행의 첫 레이블이 이름이다(앞은 깊이 띠·빈 펼침 칸).
    TextLabel* name = FindFirstLabel(*alpha->line);
    REQUIRE(name);
    CHECK(name->GetText() == "Zulu");
    String shown(allocator);
    REQUIRE(alpha->line->ResolveDisplayText(alpha->line->DefaultAccessibleText(), shown));
    CHECK(shown.View() == "Zulu");
    auto tip = name->MakeToolTip();
    REQUIRE(tip);
    TextLabel* tipLabel = FindFirstLabel(*tip.Value());
    REQUIRE(tipLabel);
    REQUIRE(name->ResolveDisplayText(tipLabel->DefaultAccessibleText(), shown));
    CHECK(shown.View() == "Startet alpha\n\nDefault Primary: \"Ctrl+K\"\nDefault Secondary: \"\"");
    // 바인딩 없는 칸: 안내 글자와 접근 글자("Unbound")가 새 언어다.
    const CommandBindingTable::CommandRow* unbound = view.FindRow(BetaCommand);
    REQUIRE(unbound && unbound->secondary);
    CHECK(FindLabelShowing(*unbound->secondary, "Neue Belegung tippen") != nullptr);
    REQUIRE(
        unbound->secondary->ResolveDisplayText(unbound->secondary->DefaultAccessibleText(), shown));
    CHECK(shown.View() == "Nicht belegt");

    // 검색은 번역 글자로 한다(원문 이름은 더 맞지 않는다).
    REQUIRE(view.SetSearchText("Zulu"));
    REQUIRE(view.VisibleRows().Size() == 1);
    CHECK(view.VisibleRows()[0].command == AlphaCommand);
    REQUIRE(view.SetSearchText("Startet"));
    REQUIRE(view.VisibleRows().Size() == 1);
    CHECK(view.VisibleRows()[0].command == AlphaCommand);
    REQUIRE(view.SetSearchText("context:Werkzeuge"));
    CHECK(view.VisibleRows().Size() == 2);
    REQUIRE(view.SetSearchText("Beta"));
    CHECK(view.VisibleRows().Size() == 0);
    REQUIRE(view.SetSearchText({}));
    REQUIRE(bench.Frame());

    // 같은 글자의 새 문맥이면 행을 다시 짓지 않는다.
    REQUIRE(view.FindRow(AlphaCommand));
    const Element* germanLine = view.FindRow(AlphaCommand)->line.Get();
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    REQUIRE(view.FindRow(AlphaCommand));
    CHECK(view.FindRow(AlphaCommand)->line.Get() == germanLine);

    // 충돌 문구: Beta 주 칸에 Alpha의 Ctrl+K를 치면 번역된 이름으로 알린다.
    const CommandBindingTable::CommandRow* beta = view.FindRow(BetaCommand);
    REQUIRE(beta && beta->primary);
    REQUIRE(bench.Click(*beta->primary));
    bench.Press(input::Key::LeftControl);
    bench.Press(input::Key::K);
    bench.Release(input::Key::LeftControl);
    REQUIRE(bench.Frame());
    REQUIRE(beta->primary->IsOpen());
    REQUIRE(bench.Frame());
    REQUIRE(bench.app.GetRoot());
    CHECK(FindLabelShowing(*bench.app.GetRoot(), "Ctrl+K is already bound to Zulu") != nullptr);
    bench.Press(input::Key::Escape);
    REQUIRE(bench.Frame());
    bench.app.Shutdown();
}

// 단축키 칸 안내 글자는 묶인 레이블이라 칸을 다시 짓지 않아도 언어를 따르고, 기본값이 있는 빈 칸을
// 편집하면 "Default: {Chord}" 서식을 보인다(Docs/Design/Localization 9.2c절 LZ2c3a).
TEST(ToolElements_ChordEditBoxTextFollowsTheHostLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto chord = SharedPtr<ChordEditBox>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && chord);
    ChordBench bench(allocator);
    bench.app.SetTextContextProvider(&provider);
    REQUIRE(chord.Value()->Initialize(ChordTestFontSize));
    REQUIRE(bench.Make(allocator, chord.Value(), StackAlignment::Start));
    REQUIRE(chord.Value()->Bind(bench.bindings, bench.set, FindCommand, CommandPrimarySlot));
    REQUIRE(bench.Frame());
    TextLabel* hint = FindLabelShowing(*chord.Value(), ChordTypeHint.Source());
    REQUIRE(hint);

    const CatalogEntry entries[] = {{CodeKeyTextId(ChordTypeHint.Key()),
                                     CodeTextSourceRevision(ChordTypeHint.Source()),
                                     "Neue Belegung tippen"}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(bench.Frame());
    CHECK(hint->GetText() == "Neue Belegung tippen");

    // 기본값(Ctrl+S)이 있는 주 칸을 비우고 편집하면 기본값 안내이고 접근 글자는 "Unbound"다.
    REQUIRE(chord.Value()->Bind(bench.bindings, bench.set, SaveCommand, CommandPrimarySlot));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(*chord.Value()->ClearButton()));
    REQUIRE(bench.Frame());
    CHECK(bench.Chords(SaveCommand).primary == KeyChord{});
    REQUIRE(bench.Click(*chord.Value()));
    REQUIRE(chord.Value()->IsEditing());
    CHECK(hint->GetText() == "Default: Ctrl+S");
    CHECK(chord.Value()->DefaultAccessibleText().SourcePattern() == ChordUnboundText.Source());
    bench.app.Shutdown();
}

// 범주는 Text로 묶인다(Docs/Design/Localization 9.2c절 LZ2c1b): 글자만 같은 다른 범주는 머리가 따로
// 이어지고, 빈 범주 두 형태는 한 "General"이다. 떼어 둔 채 만든 표는 붙은 창의 언어로 다시
// 정렬되고, 같은 문맥이면 붙어도 행을 다시 짓지 않는다.
TEST(ToolElements_CommandBindingTableGroupsCategoriesAndFollowsTheAttachLanguage) {
    // 공급자는 Application보다 오래 산다(먼저 선언).
    SystemAllocator providerAllocator;
    SwitchingTextContextProvider provider(providerAllocator);
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto source = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, Platform{});
    auto german = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, Platform{});
    auto holder = SharedPtr<Overlay>::TryMake(allocator, allocator);
    REQUIRE(shaper && source && german && holder);
    ChordBench bench(allocator);
    bench.app.SetTextContextProvider(&provider);
    const Text tools = MakeTestLocalizedText(ToolsCategoryId, LocalizedTableRevision, "Tools");
    REQUIRE(bench.set.Add(AlphaCommand,
                          MakeTestLocalizedText(AlphaLabelId, LocalizedTableRevision, "Alpha"), {},
                          {}, tools));
    REQUIRE(bench.set.Add(GammaCommand, Invariant("Gamma"), {}, {}, Invariant("Tools")));
    REQUIRE(bench.set.Add(BetaCommand,
                          MakeTestLocalizedText(BetaLabelId, LocalizedTableRevision, "Beta"), {},
                          {}, tools));
    REQUIRE(bench.set.Add(DeltaCommand, Invariant("Delta"), {}));
    REQUIRE(bench.set.Add(EpsilonCommand, Invariant("Epsilon"), {}, {}, Text::FromValue("")));
    REQUIRE(bench.Make(allocator, holder.Value()));
    const CommandSet* sets[] = {&bench.set};

    // 원문 문맥: 떼어 둔 채 만든 표를 붙여도 행을 다시 짓지 않는다.
    REQUIRE(source.Value()->Initialize(ChordTestFontSize, bench.bindings, sets));
    CommandBindingTable& view = *source.Value();
    REQUIRE(view.FindRow(AlphaCommand));
    const Element* detachedLine = view.FindRow(AlphaCommand)->line.Get();
    REQUIRE(holder.Value()->TryAddChild(source.Value()));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    REQUIRE(view.FindRow(AlphaCommand));
    CHECK(view.FindRow(AlphaCommand)->line.Get() == detachedLine);
    // 글자만 같은 범주 Tools 둘은 따로 이어진다(등록 순서로 Alpha·Beta → Gamma).
    CHECK(RowIndex(view, AlphaCommand) + 1 == RowIndex(view, BetaCommand));
    CHECK(RowIndex(view, BetaCommand) + 1 == RowIndex(view, GammaCommand));
    // 빈 범주 두 형태는 한 "General"이고 그 이름으로 찾는다.
    CHECK(RowIndex(view, DeltaCommand) + 1 == RowIndex(view, EpsilonCommand));
    REQUIRE(view.SetSearchText("context:\"General\""));
    CHECK(view.VisibleRows().Size() == 2);
    REQUIRE(view.SetSearchText({}));
    REQUIRE(view.SetCategoryExpanded(Text(), false));
    REQUIRE(bench.Frame());
    CHECK(!view.FindRow(DeltaCommand) && !view.FindRow(EpsilonCommand));
    REQUIRE(view.SetCategoryExpanded(Text::FromValue(""), true));
    REQUIRE(bench.Frame());
    CHECK(view.FindRow(DeltaCommand) && view.FindRow(EpsilonCommand));

    // 독일어 창에 붙이면 그 언어 순서다(Anton → Zulu).
    const CatalogEntry entries[] = {{AlphaLabelId, LocalizedTableRevision, "Zulu"},
                                    {BetaLabelId, LocalizedTableRevision, "Anton"},
                                    {ToolsCategoryId, LocalizedTableRevision, "Werkzeuge"}};
    provider.Set(MakeTestTextContext("de", Span<const CatalogEntry>(entries)));
    REQUIRE(german.Value()->Initialize(ChordTestFontSize, bench.bindings, sets));
    CHECK(RowIndex(*german.Value(), AlphaCommand) + 1 == RowIndex(*german.Value(), BetaCommand));
    REQUIRE(holder.Value()->TryAddChild(german.Value()));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(RowIndex(*german.Value(), BetaCommand) + 1 == RowIndex(*german.Value(), AlphaCommand));
    CHECK(RowIndex(view, BetaCommand) + 1 == RowIndex(view, AlphaCommand));
    bench.app.Shutdown();
}

// 같은 명령의 다른 칸 chord는 팝업 없이 옮기고(34.6절), 초점을 잃으면 바꾸지 않고 끝낸다. 바인딩
// 없는 칸은 힌트를 보이되 접근 글자는 "Unbound"다.
TEST(ToolElements_ChordEditBoxMovesWithinCommandAndCancelsOnFocusLoss) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto chord = SharedPtr<ChordEditBox>::TryMake(allocator, allocator, shaper);
    REQUIRE(shaper && chord);
    ChordBench bench(allocator);
    REQUIRE(chord.Value()->Initialize(ChordTestFontSize));
    REQUIRE(bench.Make(allocator, chord.Value(), StackAlignment::Start));
    REQUIRE(chord.Value()->Bind(bench.bindings, bench.set, SaveCommand, CommandPrimarySlot));
    REQUIRE(bench.Frame());

    // 보조 F2를 주 칸에 치면 옮긴다(충돌 팝업 없음).
    REQUIRE(bench.Click(*chord.Value()));
    bench.Press(input::Key::F2);
    REQUIRE(bench.Frame());
    CHECK(!chord.Value()->IsOpen() && !chord.Value()->IsEditing());
    CHECK((bench.Chords(SaveCommand).primary == KeyChord{.key = input::Key::F2}));
    CHECK(bench.Chords(SaveCommand).secondary == KeyChord{});

    // 초점을 잃으면 편집을 바꾸지 않고 끝낸다.
    REQUIRE(bench.Click(*chord.Value()));
    REQUIRE(chord.Value()->IsEditing());
    (void)bench.app.SetFocus(0, SharedPtr<Element>{});
    CHECK(!chord.Value()->IsEditing());
    CHECK((bench.Chords(SaveCommand).primary == KeyChord{.key = input::Key::F2}));

    // 바인딩 없는 칸: 화면은 힌트, 접근 글자는 "Unbound".
    REQUIRE(chord.Value()->Bind(bench.bindings, bench.set, FindCommand, CommandPrimarySlot));
    CHECK(shaper->last.View() == ChordTypeHint.Source());
    CHECK(chord.Value()->DefaultAccessibleText().SourcePattern() == ChordUnboundText.Source());
    bench.app.Shutdown();
}

// 표: 이름 툴팁 UE 형식, 행 접근성(ListItem·명령 이름), 대소문자 무시 검색·context 정확 일치,
// FChordSort 정렬, Reset All 버튼 → 확인 OK(34.7절).
TEST(ToolElements_CommandBindingTableSortsSearchesAndResetsThroughButtons) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto table = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, Platform{});
    REQUIRE(shaper && table);
    ChordBench bench(allocator);
    // 묶음 없는 "Build"는 묶음 "File" 앞, "Zoom"은 뒤에 섞인다(UE FChordSort).
    constexpr Guid buildCommand{0x4342, 4};
    constexpr Guid zoomCommand{0x4342, 5};
    REQUIRE(bench.set.Add(buildCommand, Invariant("build"), Invariant("Build lighting"), {},
                          Invariant("Level")));
    REQUIRE(bench.set.Add(zoomCommand, Invariant("Zoom"), Invariant("Zoom the view"), {},
                          Invariant("Level")));
    const CommandSet* sets[] = {&bench.set};
    REQUIRE(bench.Make(allocator, table.Value()));
    REQUIRE(table.Value()->Initialize(ChordTestFontSize, bench.bindings, sets));
    REQUIRE(bench.Frame());
    CommandBindingTable& view = *table.Value();
    REQUIRE(ExpandFileGroup(view, bench));
    REQUIRE(view.VisibleRows().Size() == 5);
    // 범주 Editor(Find) → Level(build, Open, Save, Zoom — File 묶음 안은 이름 순).
    CHECK(view.VisibleRows()[0].command == FindCommand);
    CHECK(view.VisibleRows()[1].command == buildCommand);
    CHECK(view.VisibleRows()[2].command == OpenCommand);
    CHECK(view.VisibleRows()[3].command == SaveCommand);
    CHECK(view.VisibleRows()[4].command == zoomCommand);

    const CommandBindingTable::CommandRow* save = view.FindRow(SaveCommand);
    REQUIRE(save && save->line);
    CHECK(save->line->GetAccessibleRole() == AccessibleRole::ListItem);
    CHECK(save->line->DefaultAccessibleText().SourcePattern() == "Save");
    // 이름 칸: 행의 첫 레이블(앞은 깊이 띠·빈 펼침 칸).
    TextLabel* name = FindFirstLabel(*save->line);
    REQUIRE(name);
    REQUIRE(name->MakeToolTip());
    CHECK(shaper->last.View() ==
          "Save the level\n\nDefault Primary: \"Ctrl+S\"\nDefault Secondary: \"F2\"");

    REQUIRE(view.SetSearchText("LEVEL"));
    CHECK(view.VisibleRows().Size() == 2);
    REQUIRE(view.SetSearchText("KEYBIND:\"ctrl+s\""));
    CHECK(view.VisibleRows().Size() == 1);
    REQUIRE(view.SetSearchText("context:\"Lev\""));
    CHECK(view.VisibleRows().Size() == 0);
    REQUIRE(view.SetSearchText("context:lev"));
    CHECK(view.VisibleRows().Size() == 4);
    REQUIRE(view.SetSearchText({}));

    // Reset All: 버튼 → 확인 팝업 OK.
    REQUIRE(bench.bindings.SetChord(*bench.set.Find(FindCommand), CommandPrimarySlot,
                                    {.key = input::Key::F9}));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(*view.ResetAllButton()));
    REQUIRE(bench.Frame());
    Button* ok = view.ResetAllConfirmButton();
    REQUIRE(ok);
    REQUIRE(bench.Click(*ok));
    CHECK(!bench.bindings.DiffersFromDefault(*bench.set.Find(FindCommand)));
    bench.app.Shutdown();
}

// 표는 UE Details 범주·그룹 모양이다(34.7절 "행 모양" — UE InputBindingEditorModule 277–326행):
// 범주 띠 → 명령 행(이름이 범주 이름 아래로 들여 쓰임)·묶음 머리 → 묶음 안 명령(깊이 띠 한 단계
// 더). 묶음은 접힌 채 시작하고 머리를 누르면 펴진다. chord 열은 깊이와 상관없이 같은 x다. 검색
// 중에는 맞는 묶음을 펴 보이고, 검색 안에서 접은 것은 검색 글자가 바뀌면 잊는다.
TEST(ToolElements_CommandBindingTableGroupsRowsLikeDetails) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto table = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, Platform{});
    REQUIRE(shaper && table);
    ChordBench bench(allocator);
    const CommandSet* sets[] = {&bench.set};
    REQUIRE(bench.Make(allocator, table.Value()));
    REQUIRE(table.Value()->Initialize(ChordTestFontSize, bench.bindings, sets));
    REQUIRE(bench.Frame());
    CommandBindingTable& view = *table.Value();

    // 접힌 묶음: [Editor 띠][Find][Level 띠][File 머리].
    const CommandBindingTable::CommandRow* find = view.FindRow(FindCommand);
    REQUIRE(find && find->line && find->line->Parent());
    const Element& list = *find->line->Parent();
    REQUIRE(list.ChildCount() == 4);
    const CommandBindingRowKind collapsed[] = {
        CommandBindingRowKind::Category, CommandBindingRowKind::Command,
        CommandBindingRowKind::Category, CommandBindingRowKind::Bundle};
    for (usize i = 0; i < list.ChildCount(); ++i) {
        REQUIRE(AsRow(list.ChildAt(i)));
        CHECK(AsRow(list.ChildAt(i))->Kind() == collapsed[i]);
        CHECK(list.ChildAt(i)->GetGeometry().size.y >= PropertyGridRowMinHeight);
    }

    CHECK(list.ChildAt(0)->GetAccessibleRole() == AccessibleRole::Group);
    CHECK(find->line->GetAccessibleRole() == AccessibleRole::ListItem);
    CHECK(view.VisibleRows().Size() == 1);

    // 묶음 머리를 누르면 다음 프레임에 펴진다.
    REQUIRE(bench.Click(*list.ChildAt(3)));
    REQUIRE(bench.Frame());
    REQUIRE(view.VisibleRows().Size() == 3);
    REQUIRE(bench.Frame());
    find = view.FindRow(FindCommand);
    const CommandBindingTable::CommandRow* save = view.FindRow(SaveCommand);
    REQUIRE(find && save);

    // 깊이: Find는 범주 바로 아래(띠 폭 0), Save는 묶음 안(띠 한 단계).
    const auto bandOf = [](const CommandBindingTable::CommandRow& row) noexcept {
        const Element* line = row.line->ChildAt(0);
        return line && line->ChildCount() > 0
                   ? ElementCast<PropertyGridRowIndent>(const_cast<Element*>(line->ChildAt(0)))
                   : nullptr;
    };
    REQUIRE(bandOf(*find) && bandOf(*save));
    CHECK(bandOf(*find)->Depth() == 1);
    CHECK(bandOf(*find)->GetGeometry().size.x == 0.0f);
    CHECK(bandOf(*save)->Depth() == 2);
    const float level = DefaultMetricValue(CommandBindingTableBundleIndentMetric);
    CHECK(bandOf(*save)->GetGeometry().size.x == level);

    // 이름은 펼침 칸 뒤로 들여 쓰이고(범주 띠 화살표 아래가 아님), 묶음 안 이름은 한 단계 더
    // 들어간다. chord 열은 같은 x다.
    TextLabel* findName = FindFirstLabel(*find->line);
    TextLabel* saveName = FindFirstLabel(*save->line);
    REQUIRE(findName && saveName);
    CHECK(LeftOf(*findName) - LeftOf(*find->line) >= PropertyGridExpanderWidth);
    CHECK(LeftOf(*saveName) - LeftOf(*findName) == level);
    CHECK(LeftOf(*save->primary) == LeftOf(*find->primary));
    CHECK(LeftOf(*save->secondary) == LeftOf(*find->secondary));

    // 검색 중에는 맞는 묶음을 펴 보인다(접어 둔 묶음도).
    REQUIRE(view.SetBundleExpanded(Invariant("Level"), Invariant("File"), false));
    REQUIRE(bench.Frame());
    CHECK(view.VisibleRows().Size() == 1);
    REQUIRE(view.SetSearchText("Save"));
    REQUIRE(view.VisibleRows().Size() == 1);
    CHECK(view.VisibleRows()[0].command == SaveCommand);
    // 검색 안에서 접으면 접히고, 검색 글자가 바뀌면 다시 펴 보인다.
    REQUIRE(view.SetBundleExpanded(Invariant("Level"), Invariant("File"), false));
    REQUIRE(bench.Frame());
    CHECK(view.VisibleRows().Size() == 0);
    REQUIRE(view.SetSearchText("Sav"));
    CHECK(view.VisibleRows().Size() == 1);
    // 검색을 지우면 검색 밖 상태(접힘)다.
    REQUIRE(view.SetSearchText({}));
    CHECK(view.VisibleRows().Size() == 1);
    bench.app.Shutdown();
}

// 단축키 칸·표 여백은 테마 키를 따른다(Docs/Design/UiToolkit 42.7절 UWS3a2) — 표는 값이 바뀌면
// 다음 프레임에 행을 다시 짓는다.
TEST(ToolElements_ChordAndBindingSpacingFollowTheme) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto table = SharedPtr<CommandBindingTable>::TryMake(allocator, allocator, shaper, Platform{});
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(shaper && table && registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    ChordBench bench(allocator);
    bench.app.SetStyleRegistry(registry.Value());
    // ToolElements 앱처럼 EditorStyle을 활성 집합으로 쓴다(키는 EditorStyle 몫).
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));
    const CommandSet* sets[] = {&bench.set};
    REQUIRE(bench.Make(allocator, table.Value()));
    REQUIRE(table.Value()->Initialize(ChordTestFontSize, bench.bindings, sets));
    REQUIRE(bench.Frame());
    REQUIRE(ExpandFileGroup(*table.Value(), bench));
    const CommandBindingTable::CommandRow* save = table.Value()->FindRow(SaveCommand);
    REQUIRE(save && AsRow(save->line.Get()) && save->primary);
    CHECK(AsRow(save->line.Get())->Padding() ==
          DefaultMetricValue(CommandBindingTableRowPaddingMetric));
    CHECK(save->primary->GetSlotPlacement()->padding ==
          DefaultMetricValue(CommandBindingTableChordGapMetric));
    CHECK(save->primary->ClearButton()->GetSlotPlacement()->padding ==
          DefaultMetricValue(ChordEditBoxClearPaddingMetric));
    const float chordHeight = save->primary->GetDesiredSize().y;
    const Vec4 box = DefaultMetricValue(ChordEditBoxPaddingMetric);
    // 위 줄 간격만 바뀌면 행은 그대로(다시 짓지 않음)이고 두 칸 간격만 바뀐다.
    MenuAnchor& resetAll = *table.Value()->ResetAllButton();
    const auto topGap = [&resetAll]() noexcept {
        return StaticElementCast<StackPanel>(resetAll.Parent())->FindSlotLayout(resetAll)->before;
    };
    CHECK(topGap() == DefaultMetricValue(CommandBindingTableTopGapMetric));
    // 소유 참조를 쥐어 다시 지어져도 옛 칸 주소가 새 칸에 다시 쓰이지 않게 한다.
    const SharedPtr<ChordEditBox> firstPrimary = save->primary;
    REQUIRE(editor->Set<float>(CommandBindingTableTopGapMetric.name, 7.0f));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    CHECK(topGap() == 7.0f);
    save = table.Value()->FindRow(SaveCommand);
    REQUIRE(save);
    CHECK(save->primary.Get() == firstPrimary.Get());
    REQUIRE(editor->Set<Vec4>(CommandBindingTableHeaderPaddingMetric.name, Vec4(6, 5, 6, 3)));
    REQUIRE(editor->Set<float>(CommandBindingTableBundleIndentMetric.name, 15.0f));
    REQUIRE(editor->Set<Vec4>(CommandBindingTableRowPaddingMetric.name, Vec4(5, 2, 5, 2)));
    REQUIRE(editor->Set<Vec4>(CommandBindingTableChordGapMetric.name, Vec4(2, 0, 10, 0)));
    REQUIRE(editor->Set<Vec4>(ChordEditBoxClearPaddingMetric.name, Vec4(3, 0, 3, 0)));
    REQUIRE(editor->Set<Vec4>(ChordEditBoxPaddingMetric.name,
                              Vec4(box.x, box.y + 1, box.z, box.w + 1)));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Frame());
    save = table.Value()->FindRow(SaveCommand);
    REQUIRE(save && AsRow(save->line.Get()) && save->primary);
    CHECK(AsRow(save->line.Get())->Padding() == Vec4(5, 2, 5, 2));
    CHECK(save->primary->GetSlotPlacement()->padding == Vec4(2, 0, 10, 0));
    CHECK(save->primary->ClearButton()->GetSlotPlacement()->padding == Vec4(3, 0, 3, 0));
    // 칸 바탕 위·아래 여백 +1씩은 칸 높이 +2다.
    CHECK(save->primary->GetDesiredSize().y == chordHeight + 2);
    // 첫 목록 행은 범주 띠(머리 여백), 묶음 머리는 행 여백을 받는다(묶음 "File" 하나). 묶음 안
    // Save의 깊이 띠는 한 단계 폭이 키 값이다.
    const Element& list = *save->line->Parent();
    REQUIRE(list.ChildCount() > 0);
    REQUIRE(AsRow(list.ChildAt(0)));
    CHECK(AsRow(list.ChildAt(0))->Kind() == CommandBindingRowKind::Category);
    CHECK(AsRow(list.ChildAt(0))->Padding() == Vec4(6, 5, 6, 3));
    usize bundles = 0;
    for (usize i = 0; i < list.ChildCount(); ++i) {
        const CommandBindingRow* row = AsRow(list.ChildAt(i));
        bundles += row && row->Kind() == CommandBindingRowKind::Bundle &&
                           row->Padding() == Vec4(5, 2, 5, 2)
                       ? 1
                       : 0;
    }

    CHECK(bundles == 1);
    const Element* saveLine = save->line->ChildAt(0);
    REQUIRE(saveLine && saveLine->ChildCount() > 0);
    const auto* band = ElementCast<PropertyGridRowIndent>(saveLine->ChildAt(0));
    REQUIRE(band);
    CHECK(band->Depth() == 2);
    CHECK(band->LevelWidth() == 15.0f);
    CHECK(band->GetDesiredSize().x == 15.0f);

    // 확인 팝업 판·줄 간격은 열 때 읽는다.
    REQUIRE(editor->Set<Vec4>(CommandBindingTableConfirmPaddingMetric.name, Vec4(9, 7, 9, 7)));
    REQUIRE(editor->Set<float>(CommandBindingTableConfirmGapMetric.name, 10.0f));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(resetAll));
    REQUIRE(bench.Frame());
    auto* confirm = StaticElementCast<Frame>(resetAll.MenuContent());
    REQUIRE(confirm && confirm->ChildCount() == 1);
    CHECK(confirm->GetPadding() == Vec4(9, 7, 9, 7));
    // 간격은 자식 사이에만 키 값 그대로다(칸 여백은 없다).
    const auto* confirmColumn = StaticElementCast<StackPanel>(confirm->ChildAt(0));
    REQUIRE(confirmColumn->ChildCount() == 2);
    CHECK(confirmColumn->GetSpacing() == 10.0f);
    CHECK(confirmColumn->FindSlotLayout(*confirmColumn->ChildAt(1))->before == 0.0f);
    const auto* confirmButtons = StaticElementCast<StackPanel>(confirmColumn->ChildAt(1));
    CHECK(confirmButtons->GetSpacing() == 10.0f);
    const StackSlot* cancelSlot = confirmButtons->FindSlotLayout(*confirmButtons->ChildAt(1));
    CHECK(cancelSlot->before == 0.0f && cancelSlot->after == 0.0f &&
          cancelSlot->crossBefore == 0.0f && cancelSlot->crossAfter == 0.0f);
    bench.app.Shutdown();
}

// 혼자 쓰는 단축키 칸은 살아 있는 칸에 테마 값을 다시 넣는다(Docs/Design/UiToolkit 42.7절 UWS3a2 —
// 표 안 칸은 다시 지어지므로 이 재적용 경로를 따로 본다). 충돌 팝업 판·줄 간격은 열 때 읽는다.
TEST(ToolElements_ChordEditBoxSpacingFollowsTheme) {
    SystemAllocator allocator;
    auto shaper = MakeShaper(allocator);
    auto chord = SharedPtr<ChordEditBox>::TryMake(allocator, allocator, shaper);
    auto registry = CreateStandardStyleRegistry(allocator);
    REQUIRE(shaper && chord && registry);
    StyleSet* editor = registry.Value()->FindSet(EditorStyleName).Get();
    REQUIRE(editor);
    ChordBench bench(allocator);
    bench.app.SetStyleRegistry(registry.Value());
    REQUIRE(bench.app.SetAppStyle(EditorStyleName));
    REQUIRE(chord.Value()->Initialize(ChordTestFontSize));
    REQUIRE(bench.Make(allocator, chord.Value(), StackAlignment::Start));
    REQUIRE(chord.Value()->Bind(bench.bindings, bench.set, OpenCommand, CommandPrimarySlot));
    REQUIRE(bench.Frame());
    Frame& box = *chord.Value()->BoxFrame();
    const Vec4 padding = DefaultMetricValue(ChordEditBoxPaddingMetric);
    const float radius = DefaultMetricValue(ChordEditBoxCornerRadiusMetric);
    CHECK(box.GetPadding() == padding);
    REQUIRE(box.GetStyleBrush());
    CHECK(box.GetStyleBrush()->cornerRadii == Vec4(radius, radius, radius, radius));
    CHECK(chord.Value()->ClearButton()->GetSlotPlacement()->padding ==
          DefaultMetricValue(ChordEditBoxClearPaddingMetric));
    const float height = chord.Value()->GetDesiredSize().y;
    REQUIRE(editor->Set<Vec4>(ChordEditBoxPaddingMetric.name,
                              Vec4(padding.x, padding.y + 1, padding.z, padding.w + 1)));
    REQUIRE(editor->Set<float>(ChordEditBoxCornerRadiusMetric.name, radius + 2));
    REQUIRE(editor->Set<Vec4>(ChordEditBoxClearPaddingMetric.name, Vec4(3, 0, 3, 0)));
    REQUIRE(editor->Set<Vec4>(ChordEditBoxConflictPaddingMetric.name, Vec4(9, 7, 9, 7)));
    REQUIRE(editor->Set<float>(ChordEditBoxConflictGapMetric.name, 10.0f));
    REQUIRE(bench.Frame());
    // 같은 칸(다시 만들지 않음)에 새 값이 들어간다.
    CHECK(chord.Value()->BoxFrame() == &box);
    CHECK(box.GetPadding() == Vec4(padding.x, padding.y + 1, padding.z, padding.w + 1));
    CHECK(box.GetStyleBrush()->cornerRadii == Vec4(radius + 2, radius + 2, radius + 2, radius + 2));
    CHECK(chord.Value()->ClearButton()->GetSlotPlacement()->padding == Vec4(3, 0, 3, 0));
    CHECK(chord.Value()->GetDesiredSize().y == height + 2);

    // 충돌(Ctrl+S는 Save 몫)이면 팝업을 연다 — 판 여백·줄 간격이 새 값이다.
    REQUIRE(bench.Click(*chord.Value()));
    bench.Press(input::Key::LeftControl);
    bench.Press(input::Key::S);
    bench.Release(input::Key::LeftControl);
    REQUIRE(bench.Frame());
    REQUIRE(chord.Value()->IsOpen());
    auto* panel = StaticElementCast<Frame>(chord.Value()->MenuContent());
    REQUIRE(panel && panel->ChildCount() == 1);
    CHECK(panel->GetPadding() == Vec4(9, 7, 9, 7));
    const auto* column = StaticElementCast<StackPanel>(panel->ChildAt(0));
    REQUIRE(column->ChildCount() == 2);
    CHECK(column->GetSpacing() == 10.0f);
    CHECK(column->FindSlotLayout(*column->ChildAt(1))->before == 0.0f);
    // Override 단추 안 가로 줄(체크·글자)도 자식 사이에만 키 값이다.
    const Element* overrideRow = column->ChildAt(1);
    while (overrideRow && overrideRow->ChildCount() == 1) {
        overrideRow = overrideRow->ChildAt(0);
    }

    REQUIRE(overrideRow && overrideRow->ChildCount() == 2);
    CHECK(StaticElementCast<StackPanel>(overrideRow)->GetSpacing() == 10.0f);
    bench.Press(input::Key::Escape);
    REQUIRE(bench.Frame());
    bench.app.Shutdown();
}

} // namespace rocks::ui
