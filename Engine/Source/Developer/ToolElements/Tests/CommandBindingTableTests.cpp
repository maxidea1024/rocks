#include <Core/Memory/SystemAllocator.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/CommandBindingTable.h>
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

// 단축키 칸·표 시험이다(Docs/Design/UiToolkit 34.6·34.7절 — UE SChordEditBox·단축키 편집기): 누르는
// 동안 보조 키 표시와 즉시 확정, Escape 지정, 지우기 버튼, 충돌 팝업(Override는 다른 명령의 그 칸만
// 비움, 닫힘은 바꾸지 않음), 표 검색 토큰·범주 접기·되돌리기·Reset All.

namespace rocks::ui {

namespace {

constexpr float ChordTestFontSize = 10.0f;
constexpr Vec2 ChordTestView{1200, 600};
constexpr Guid SaveCommand{0x4342, 1};
constexpr Guid OpenCommand{0x4342, 2};
constexpr Guid FindCommand{0x4342, 3};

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
    CHECK(chord.Value()->DefaultAccessibleText().SourcePattern() == ChordUnboundText);
    CHECK(chord.Value()->ClearButton()->GetVisibility() == Visibility::Hidden);

    // 누르면 편집, 보조 키는 누르는 동안 보이고 일반 키에서 즉시 확정한다(충돌 없음).
    REQUIRE(bench.Click(*chord.Value()));
    REQUIRE(chord.Value()->IsEditing());
    bench.Press(input::Key::LeftControl);
    CHECK(chord.Value()->DefaultAccessibleText().SourcePattern() == "Ctrl+");
    bench.Press(input::Key::K);
    bench.Release(input::Key::LeftControl);
    CHECK(!chord.Value()->IsEditing());
    CHECK((bench.Chords(FindCommand).primary == KeyChord{.key = input::Key::K, .control = true}));
    CHECK(chord.Value()->DefaultAccessibleText().SourcePattern() == "Ctrl+K");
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
    CHECK(view.VisibleRows().Size() == 3);
    CHECK(view.GetAccessibleRole() == AccessibleRole::List);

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
    REQUIRE(view.SetCategoryExpanded("Level", false));
    REQUIRE(bench.Frame());
    CHECK(view.VisibleRows().Size() == 1);
    REQUIRE(view.SetCategoryExpanded("Level", true));
    REQUIRE(bench.Frame());
    REQUIRE(view.VisibleRows().Size() == 3);

    // 바인딩이 바뀌면 되돌리기가 보이고, 누르면 기본값이다. Reset All은 모두 지운다.
    REQUIRE(bench.bindings.SetChord(*bench.set.Find(FindCommand), CommandPrimarySlot,
                                    {.key = input::Key::F9}));
    const CommandBindingTable::CommandRow* find = view.FindRow(FindCommand);
    REQUIRE(find && find->reset->Differs());
    CHECK(find->primary->DefaultAccessibleText().SourcePattern() == "F9");
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(*find->reset));
    CHECK(bench.Chords(FindCommand).primary == KeyChord{} && !find->reset->Differs());
    REQUIRE(bench.bindings.SetChord(*bench.set.Find(SaveCommand), CommandPrimarySlot, {}));
    view.ResetAll();
    CHECK(!bench.bindings.DiffersFromDefault(*bench.set.Find(SaveCommand)));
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
    CHECK(shaper->last.View() == ChordTypeHint);
    CHECK(chord.Value()->DefaultAccessibleText().SourcePattern() == ChordUnboundText);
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
    // 이름 칸: 행 → 가로 줄 → 이름 상자 → 이름 글자.
    Element* line = save->line->ChildAt(0);
    Element* nameBox = line ? line->ChildAt(0) : nullptr;
    Element* name = nameBox ? nameBox->ChildAt(0) : nullptr;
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
    const CommandBindingTable::CommandRow* save = table.Value()->FindRow(SaveCommand);
    REQUIRE(save && save->line && save->primary);
    CHECK(save->line->GetSlotPlacement()->padding ==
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
        return static_cast<StackPanel*>(resetAll.Parent())->FindSlotLayout(resetAll)->before;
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
    REQUIRE(save && save->line && save->primary);
    CHECK(save->line->GetSlotPlacement()->padding == Vec4(5, 2, 5, 2));
    CHECK(save->primary->GetSlotPlacement()->padding == Vec4(2, 0, 10, 0));
    CHECK(save->primary->ClearButton()->GetSlotPlacement()->padding == Vec4(3, 0, 3, 0));
    // 칸 바탕 위·아래 여백 +1씩은 칸 높이 +2다.
    CHECK(save->primary->GetDesiredSize().y == chordHeight + 2);
    // 첫 목록 행은 범주 머리, 묶음 행은 들여쓰기와 행 위·아래 여백을 받는다(묶음 "File" 하나).
    const Element& list = *save->line->Parent();
    REQUIRE(list.ChildCount() > 0);
    CHECK(list.ChildAt(0)->GetSlotPlacement()->padding == Vec4(6, 5, 6, 3));
    usize bundles = 0;
    for (usize i = 0; i < list.ChildCount(); ++i) {
        const SlotPlacement* placement = list.ChildAt(i)->GetSlotPlacement();
        bundles += placement && placement->padding == Vec4(15, 2, 0, 2) ? 1 : 0;
    }

    CHECK(bundles == 1);

    // 확인 팝업 판·줄 간격은 열 때 읽는다.
    REQUIRE(editor->Set<Vec4>(CommandBindingTableConfirmPaddingMetric.name, Vec4(9, 7, 9, 7)));
    REQUIRE(editor->Set<float>(CommandBindingTableConfirmGapMetric.name, 10.0f));
    REQUIRE(bench.Frame());
    REQUIRE(bench.Click(resetAll));
    REQUIRE(bench.Frame());
    auto* confirm = static_cast<Frame*>(resetAll.MenuContent());
    REQUIRE(confirm && confirm->ChildCount() == 1);
    CHECK(confirm->GetPadding() == Vec4(9, 7, 9, 7));
    // 간격은 자식 사이에만 키 값 그대로다(칸 여백은 없다).
    const auto* confirmColumn = static_cast<const StackPanel*>(confirm->ChildAt(0));
    REQUIRE(confirmColumn->ChildCount() == 2);
    CHECK(confirmColumn->GetSpacing() == 10.0f);
    CHECK(confirmColumn->FindSlotLayout(*confirmColumn->ChildAt(1))->before == 0.0f);
    const auto* confirmButtons = static_cast<const StackPanel*>(confirmColumn->ChildAt(1));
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
    auto* panel = static_cast<Frame*>(chord.Value()->MenuContent());
    REQUIRE(panel && panel->ChildCount() == 1);
    CHECK(panel->GetPadding() == Vec4(9, 7, 9, 7));
    const auto* column = static_cast<const StackPanel*>(panel->ChildAt(0));
    REQUIRE(column->ChildCount() == 2);
    CHECK(column->GetSpacing() == 10.0f);
    CHECK(column->FindSlotLayout(*column->ChildAt(1))->before == 0.0f);
    // Override 단추 안 가로 줄(체크·글자)도 자식 사이에만 키 값이다.
    const Element* overrideRow = column->ChildAt(1);
    while (overrideRow && overrideRow->ChildCount() == 1) {
        overrideRow = overrideRow->ChildAt(0);
    }

    REQUIRE(overrideRow && overrideRow->ChildCount() == 2);
    CHECK(static_cast<const StackPanel*>(overrideRow)->GetSpacing() == 10.0f);
    bench.Press(input::Key::Escape);
    REQUIRE(bench.Frame());
    bench.app.Shutdown();
}

} // namespace rocks::ui
